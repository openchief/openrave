#include "CastV2Client.h"

#include <QJsonArray>
#include <QJsonDocument>

namespace {

const QString Connection = QStringLiteral("urn:x-cast:com.google.cast.tp.connection");
const QString Heartbeat = QStringLiteral("urn:x-cast:com.google.cast.tp.heartbeat");
const QString Receiver = QStringLiteral("urn:x-cast:com.google.cast.receiver");
const QString MediaNs = QStringLiteral("urn:x-cast:com.google.cast.media");
const QString DefaultMediaReceiver = QStringLiteral("CC1AD845"); // Google's, free to use, no registration
const QString Sender = QStringLiteral("sender-0");
constexpr int HeartbeatMs = 5000, LostAfterMs = 15000, PollMs = 1000;

} // namespace

CastV2Client::CastV2Client(QObject *parent) : CastTarget(parent)
{
    m_heartbeat.setInterval(HeartbeatMs);
    m_poll.setInterval(PollMs);
    connect(&m_socket, &QSslSocket::encrypted, this, [this] {
        m_lastHeard.start();
        m_heartbeat.start();
        send(Connection, {{"type", "CONNECT"}});
        send(Receiver, {{"type", "GET_STATUS"}, {"requestId", ++m_request}});
    });
    connect(&m_socket, &QSslSocket::sslErrors, this, [this] { m_socket.ignoreSslErrors(); }); // self-signed, see the header
    connect(&m_socket, &QSslSocket::readyRead, this, &CastV2Client::onReadyRead);
    connect(&m_socket, &QSslSocket::errorOccurred, this, [this] {
        if (m_state != State::Idle)
            setState(State::Lost, m_socket.errorString());
    });
    connect(&m_socket, &QSslSocket::disconnected, this, [this] {
        if (m_state != State::Idle)
            setState(State::Lost, tr("The TV closed the connection."));
    });
    connect(&m_heartbeat, &QTimer::timeout, this, [this] {
        if (m_lastHeard.elapsed() > LostAfterMs) {
            m_socket.abort();
            setState(State::Lost, tr("The TV stopped answering."));
            return;
        }
        send(Heartbeat, {{"type", "PING"}});
    });
    connect(&m_poll, &QTimer::timeout, this, [this] { media({{"type", "GET_STATUS"}}); });
}

void CastV2Client::connectTo(const QVariantMap &device)
{
    close();
    setState(State::Connecting);
    m_socket.setPeerVerifyMode(QSslSocket::VerifyNone);
    m_socket.connectToHostEncrypted(device.value("host").toString(), quint16(device.value("port").toUInt()));
}

void CastV2Client::close()
{
    if (m_socket.state() == QAbstractSocket::ConnectedState && !m_session.isEmpty()) {
        send(Receiver, {{"type", "STOP"}, {"sessionId", m_session}, {"requestId", ++m_request}});
        m_socket.flush(); // out before the abort below, which drops what's unsent: else the TV's player stays up
        m_socket.waitForBytesWritten(300);
    }
    m_heartbeat.stop();
    m_poll.stop();
    m_state = State::Idle; // before disconnecting: a close of ours isn't a lost TV
    m_socket.disconnectFromHost();
    m_socket.abort();
    m_buffer.clear();
    m_transport.clear();
    m_session.clear();
    m_mediaSession = 0;
    m_pending.reset();
    m_time = m_duration = 0;
    emit stateChanged();
}

void CastV2Client::send(const QString &ns, const QJsonObject &payload, const QString &destination)
{
    if (m_socket.state() != QAbstractSocket::ConnectedState)
        return;
    m_socket.write(CastV2Data::frame({Sender, destination, ns, QJsonDocument(payload).toJson(QJsonDocument::Compact)}));
}

void CastV2Client::onReadyRead()
{
    m_buffer += m_socket.readAll();
    QList<CastV2Data::Message> messages;
    if (!CastV2Data::take(m_buffer, messages)) {
        m_socket.abort();
        setState(State::Lost, tr("The TV sent something unexpected."));
        return;
    }
    m_lastHeard.restart();
    for (const auto &m : messages)
        onMessage(m);
}

void CastV2Client::onMessage(const CastV2Data::Message &m)
{
    const QJsonObject p = QJsonDocument::fromJson(m.payload).object();
    const QString type = p.value("type").toString();
    if (m.ns == Heartbeat) {
        if (type == QLatin1String("PING"))
            send(Heartbeat, {{"type", "PONG"}}, m.source);
        return;
    }
    if (m.ns == Receiver && type == QLatin1String("RECEIVER_STATUS")) {
        const QJsonObject status = p.value("status").toObject();
        if (status.contains("volume")) {
            const QJsonObject v = status.value("volume").toObject();
            m_volume = qBound(0.0, v.value("level").toDouble(m_volume), 1.0);
            m_muted = v.value("muted").toBool(m_muted);
            emit statusChanged();
        }
        QJsonObject app;
        for (const QJsonValue &a : status.value("applications").toArray())
            if (a.toObject().value("appId").toString() == DefaultMediaReceiver)
                app = a.toObject();
        if (app.isEmpty()) {
            if (!m_session.isEmpty()) // ours was running and isn't now: someone else took the TV
                setState(State::Lost, tr("Something else is playing on the TV now."));
            else if (m_state == State::Connecting) {
                setState(State::Launching);
                send(Receiver, {{"type", "LAUNCH"}, {"appId", DefaultMediaReceiver}, {"requestId", ++m_request}});
            }
            return;
        }
        const QString transport = app.value("transportId").toString();
        if (transport != m_transport) { // the receiver is up (or came back): talk to it
            m_transport = transport;
            m_session = app.value("sessionId").toString();
            send(Connection, {{"type", "CONNECT"}}, m_transport);
            setState(State::Ready);
            if (m_pending) {
                const Media media = *m_pending;
                m_pending.reset();
                load(media);
            }
        }
        return;
    }
    if (m.ns == Receiver && (type == QLatin1String("LAUNCH_ERROR") || type == QLatin1String("INVALID_REQUEST"))) {
        setState(State::Failed, tr("The TV couldn't start its player."));
        return;
    }
    if (m.ns == MediaNs && (type == QLatin1String("LOAD_FAILED") || type == QLatin1String("LOAD_CANCELLED")
                            || type == QLatin1String("INVALID_REQUEST"))) {
        setState(State::Failed, tr("The TV couldn't play this."));
        return;
    }
    if (m.ns == MediaNs && type == QLatin1String("MEDIA_STATUS")) {
        const QJsonArray all = p.value("status").toArray();
        if (all.isEmpty())
            return;
        const QJsonObject s = all.first().toObject();
        m_mediaSession = s.value("mediaSessionId").toInt(m_mediaSession);
        if (s.contains("currentTime")) {
            m_time = s.value("currentTime").toDouble();
            m_sinceStatus.restart();
        }
        if (const double d = s.value("media").toObject().value("duration").toDouble(); d > 0)
            m_duration = d;
        const QString player = s.value("playerState").toString();
        if (player == QLatin1String("PLAYING")) setState(State::Playing);
        else if (player == QLatin1String("PAUSED")) setState(State::Paused);
        else if (player == QLatin1String("BUFFERING")) setState(State::Buffering);
        else if (player == QLatin1String("IDLE")) {
            const QString why = s.value("idleReason").toString();
            if (why == QLatin1String("ERROR")) setState(State::Failed, tr("The TV couldn't play this."));
            else if (why == QLatin1String("FINISHED")) setState(State::Ended);
        }
        emit statusChanged();
    }
}

void CastV2Client::load(const Media &media)
{
    if (m_transport.isEmpty()) { // the receiver isn't up yet: once it is
        m_pending = media;
        return;
    }
    QJsonObject metadata{{"metadataType", 0}, {"title", media.title.left(200)}};
    if (!media.image.isEmpty())
        metadata.insert("images", QJsonArray{QJsonObject{{"url", media.image}}});
    QJsonObject item{{"contentId", media.url}, {"contentType", media.contentType},
                     {"streamType", media.live ? "LIVE" : "BUFFERED"}, {"metadata", metadata}};
    if (media.duration > 0)
        item.insert("duration", media.duration);
    QJsonObject load{{"type", "LOAD"}, {"requestId", ++m_request}, {"autoplay", true}, {"currentTime", media.start}};
    if (!media.subtitles.isEmpty()) {
        item.insert("tracks", QJsonArray{QJsonObject{{"trackId", 1}, {"type", "TEXT"}, {"subtype", "SUBTITLES"},
                                                     {"trackContentId", media.subtitles}, {"trackContentType", "text/vtt"}}});
        load.insert("activeTrackIds", QJsonArray{1});
    }
    load.insert("media", item);
    m_mediaSession = 0;
    m_time = media.start;
    m_duration = 0;
    setState(State::Loading);
    send(MediaNs, load, m_transport);
    m_poll.start();
    if (!m_heartbeat.isActive() && m_socket.state() == QAbstractSocket::ConnectedState)
        m_heartbeat.start(); // a refused load stopped it: this one's a retry on the same connection
}

void CastV2Client::media(const QJsonObject &command)
{
    if (m_transport.isEmpty() || m_mediaSession == 0)
        return;
    QJsonObject c = command;
    c.insert("requestId", ++m_request);
    c.insert("mediaSessionId", m_mediaSession);
    send(MediaNs, c, m_transport);
}

void CastV2Client::play() { media({{"type", "PLAY"}}); }
void CastV2Client::pause() { media({{"type", "PAUSE"}}); }
void CastV2Client::seek(double seconds)
{
    media({{"type", "SEEK"}, {"currentTime", qMax(0.0, seconds)}});
    m_time = qMax(0.0, seconds); // shown at once; the TV's status confirms
    m_sinceStatus.restart();
    emit statusChanged();
}
void CastV2Client::setVolume(double level)
{
    send(Receiver, {{"type", "SET_VOLUME"}, {"volume", QJsonObject{{"level", qBound(0.0, level, 1.0)}}}, {"requestId", ++m_request}});
}
void CastV2Client::setMuted(bool muted)
{
    send(Receiver, {{"type", "SET_VOLUME"}, {"volume", QJsonObject{{"muted", muted}}}, {"requestId", ++m_request}});
}

double CastV2Client::position() const
{
    const double moved = m_state == State::Playing && m_sinceStatus.isValid() ? m_sinceStatus.elapsed() / 1000.0 : 0;
    return m_duration > 0 ? qMin(m_time + moved, m_duration) : m_time + moved;
}

void CastV2Client::setState(State s, const QString &error)
{
    if (s == State::Lost || s == State::Failed) {
        m_heartbeat.stop();
        m_poll.stop();
    }
    if (s == m_state && error == m_error)
        return;
    m_state = s;
    m_error = error;
    emit stateChanged();
}
