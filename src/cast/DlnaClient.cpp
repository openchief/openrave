#include "DlnaClient.h"
#include "DlnaData.h"

#include <QNetworkReply>
#include <QUdpSocket>

namespace {

constexpr int PollMs = 1000, TimeoutMs = 5000, LostAfter = 3;

} // namespace

DlnaClient::DlnaClient(QObject *parent) : CastTarget(parent)
{
    m_poll.setInterval(PollMs);
    connect(&m_poll, &QTimer::timeout, this, &DlnaClient::poll);
}

void DlnaClient::call(const QUrl &control, const QString &service, const QString &action, const QList<std::pair<QString, QString>> &args,
                      Reply done)
{
    if (!control.isValid())
        return done ? done(false, {}) : void();
    QNetworkRequest request(control);
    request.setHeader(QNetworkRequest::ContentTypeHeader, QByteArrayLiteral("text/xml; charset=\"utf-8\""));
    request.setRawHeader("SOAPACTION", '"' + (service + QLatin1Char('#') + action).toUtf8() + '"');
    request.setTransferTimeout(TimeoutMs);
    QNetworkReply *reply = m_net.post(request, DlnaData::soap(service, action, args));
    const int generation = m_generation;
    connect(reply, &QNetworkReply::finished, this, [this, reply, done, generation] {
        reply->deleteLater();
        if (generation != m_generation)
            return;
        const QByteArray body = reply->read(DlnaData::MaxDescription);
        const bool answered = reply->error() == QNetworkReply::NoError || reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).isValid();
        // No answer at all, a few times running: the TV has gone (a SOAP fault is an answer).
        m_failures = answered ? 0 : m_failures + 1;
        if (m_failures >= LostAfter && m_state != State::Idle && m_state != State::Lost) {
            setState(State::Lost, tr("The TV stopped answering."));
            return;
        }
        if (done)
            done(reply->error() == QNetworkReply::NoError, DlnaData::fields(body));
    });
}

void DlnaClient::connectTo(const QVariantMap &device)
{
    close();
    m_avTransport = device.value("avTransport").toUrl();
    m_rendering = device.value("renderingControl").toUrl();
    m_connection = device.value("connectionManager").toUrl();
    // Our address as the TV sees it: the one a route to it starts from (a UDP "connection" sends nothing).
    QUdpSocket route;
    route.connectToHost(QHostAddress(device.value("host").toString()), quint16(m_avTransport.port(80)));
    m_local = route.localAddress();
    setState(State::Connecting);
    // What it plays, then its volume; it's ready when its transport answers.
    call(m_connection, DlnaData::ConnectionManager, QStringLiteral("GetProtocolInfo"), {}, [this](bool ok, const auto &f) {
        if (ok)
            m_receiver = DlnaData::receiver(f.value(QStringLiteral("Sink")));
    });
    call(m_rendering, DlnaData::RenderingControl, QStringLiteral("GetVolume"), {{"InstanceID", "0"}, {"Channel", "Master"}},
         [this](bool ok, const auto &f) {
             if (ok) {
                 m_volume = qBound(0, f.value(QStringLiteral("CurrentVolume")).toInt(), 100) / 100.0;
                 emit statusChanged();
             }
         });
    call(m_avTransport, DlnaData::AVTransport, QStringLiteral("GetTransportInfo"), {{"InstanceID", "0"}}, [this](bool ok, const auto &) {
        ok ? setState(State::Ready) : setState(State::Lost, tr("The TV didn't answer."));
    });
}

void DlnaClient::close()
{
    // Sent, not waited for (a nested event loop here would let the next pick of a TV run in the middle of letting this
    // one go): CastSession keeps a client it lets go of a few seconds, so this has time to arrive.
    if (m_state != State::Idle && m_state != State::Lost)
        call(m_avTransport, DlnaData::AVTransport, QStringLiteral("Stop"), {{"InstanceID", "0"}});
    ++m_generation;
    m_poll.stop();
    m_state = State::Idle;
    m_time = m_duration = 0;
    m_played = false;
    m_failures = 0;
    emit stateChanged();
}

void DlnaClient::load(const Media &media)
{
    ++m_generation; // the last load's answers are stale now
    m_time = media.live ? 0 : media.start;
    m_duration = media.duration;
    m_seekTo = media.start > 0 && !media.live ? media.start : -1;
    m_played = false;
    m_sinceStatus.restart();
    setState(State::Loading);
    const QString metadata = DlnaData::didl(media.title, media.url, media.contentType, media.live, media.duration);
    call(m_avTransport, DlnaData::AVTransport, QStringLiteral("Stop"), {{"InstanceID", "0"}}, [this, media, metadata](bool, const auto &) {
        call(m_avTransport, DlnaData::AVTransport, QStringLiteral("SetAVTransportURI"),
             {{"InstanceID", "0"}, {"CurrentURI", media.url}, {"CurrentURIMetaData", metadata}}, [this](bool ok, const auto &) {
                 if (!ok) {
                     setState(State::Failed, tr("The TV couldn't play this."));
                     return;
                 }
                 play();
                 m_poll.start();
             });
    });
}

void DlnaClient::play()
{
    call(m_avTransport, DlnaData::AVTransport, QStringLiteral("Play"), {{"InstanceID", "0"}, {"Speed", "1"}});
}

void DlnaClient::pause()
{
    call(m_avTransport, DlnaData::AVTransport, QStringLiteral("Pause"), {{"InstanceID", "0"}});
}

void DlnaClient::seek(double seconds)
{
    call(m_avTransport, DlnaData::AVTransport, QStringLiteral("Seek"), {{"InstanceID", "0"}, {"Unit", "REL_TIME"}, {"Target", DlnaData::time(seconds)}});
    m_time = qMax(0.0, seconds); // shown at once; the next position confirms
    m_sinceStatus.restart();
    emit statusChanged();
}

void DlnaClient::setVolume(double level)
{
    m_volume = qBound(0.0, level, 1.0);
    call(m_rendering, DlnaData::RenderingControl, QStringLiteral("SetVolume"),
         {{"InstanceID", "0"}, {"Channel", "Master"}, {"DesiredVolume", QString::number(qRound(m_volume * 100))}});
    emit statusChanged();
}

void DlnaClient::setMuted(bool muted)
{
    m_muted = muted;
    call(m_rendering, DlnaData::RenderingControl, QStringLiteral("SetMute"),
         {{"InstanceID", "0"}, {"Channel", "Master"}, {"DesiredMute", muted ? "1" : "0"}});
    emit statusChanged();
}

void DlnaClient::poll()
{
    call(m_avTransport, DlnaData::AVTransport, QStringLiteral("GetTransportInfo"), {{"InstanceID", "0"}}, [this](bool ok, const auto &f) {
        if (!ok)
            return;
        const QString s = f.value(QStringLiteral("CurrentTransportState"));
        if (s == QLatin1String("PLAYING")) {
            m_played = true;
            setState(State::Playing);
            if (m_seekTo > 0) { // the start asked for: once it plays (renderers ignore a seek before)
                seek(m_seekTo);
                m_seekTo = -1;
            }
        } else if (s == QLatin1String("PAUSED_PLAYBACK")) {
            setState(State::Paused);
        } else if (s == QLatin1String("TRANSITIONING")) {
            setState(State::Buffering);
        } else if ((s == QLatin1String("STOPPED") || s == QLatin1String("NO_MEDIA_PRESENT")) && m_played) {
            m_poll.stop();
            setState(State::Ended); // it played, then stopped on its own: the end
        }
    });
    call(m_avTransport, DlnaData::AVTransport, QStringLiteral("GetPositionInfo"), {{"InstanceID", "0"}}, [this](bool ok, const auto &f) {
        if (!ok)
            return;
        if (const double t = DlnaData::seconds(f.value(QStringLiteral("RelTime"))); t >= 0) {
            m_time = t;
            m_sinceStatus.restart();
        }
        if (const double d = DlnaData::seconds(f.value(QStringLiteral("TrackDuration"))); d > 0)
            m_duration = d;
        emit statusChanged();
    });
}

double DlnaClient::position() const
{
    const double moved = m_state == State::Playing && m_sinceStatus.isValid() ? m_sinceStatus.elapsed() / 1000.0 : 0;
    return m_duration > 0 ? qMin(m_time + moved, m_duration) : m_time + moved;
}

void DlnaClient::setState(State s, const QString &error)
{
    if (s == State::Lost || s == State::Failed)
        m_poll.stop();
    if (s == m_state && error == m_error)
        return;
    m_state = s;
    m_error = error;
    emit stateChanged();
}
