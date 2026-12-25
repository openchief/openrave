#include "CastSession.h"
#include "CastPipeline.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <QMimeDatabase>
#include <QPointer>
#include <QUrl>
#include <thread>

CastSession::CastSession(QObject *parent) : QObject(parent)
{
    connect(&m_devices, &CastDevices::changed, this, &CastSession::devicesChanged);
    connect(&m_client, &CastV2Client::stateChanged, this, [this] {
        const auto s = m_client.state();
        s == CastV2Client::State::Playing ? m_tick.start() : m_tick.stop();
        // A link the TV refused to fetch itself: once more, through OpenRave (converted as needed), not given up on.
        if (s == CastV2Client::State::Failed && m_stream && !m_relayed && m_client.state() == CastV2Client::State::Failed) {
            m_relayed = true;
            relay(m_last);
            emit stateChanged();
            return;
        }
        if ((s == CastV2Client::State::Lost || s == CastV2Client::State::Failed) && !m_path.isEmpty()) {
            m_path.clear(); // nothing on it any more; the TV stays picked only if it's still there
            emit lost(m_client.error());
        }
        emit stateChanged();
        emit positionChanged();
    });
    connect(&m_client, &CastV2Client::statusChanged, this, [this] {
        if (m_client.state() == CastV2Client::State::Playing || m_client.state() == CastV2Client::State::Paused)
            m_last = position();
        emit positionChanged();
        emit volumeChanged();
    });
    m_tick.setInterval(250);
    connect(&m_tick, &QTimer::timeout, this, &CastSession::positionChanged);
}

CastSession::~CastSession()
{
    m_client.close(); // the TV stops with the app
}

void CastSession::setSearching(bool on)
{
    if (on == searching())
        return;
    m_devices.setSearching(on);
    emit searchingChanged();
}

QString CastSession::state() const
{
    if (!active())
        return {};
    switch (m_client.state()) {
    case CastV2Client::State::Idle:
    case CastV2Client::State::Connecting:
    case CastV2Client::State::Launching: return QStringLiteral("connecting");
    case CastV2Client::State::Ready: return QStringLiteral("ready");
    case CastV2Client::State::Loading: return QStringLiteral("loading");
    case CastV2Client::State::Buffering: return QStringLiteral("buffering");
    case CastV2Client::State::Playing: return QStringLiteral("playing");
    case CastV2Client::State::Paused: return QStringLiteral("paused");
    case CastV2Client::State::Ended: return QStringLiteral("ended");
    case CastV2Client::State::Lost: return QStringLiteral("lost");
    case CastV2Client::State::Failed: return QStringLiteral("failed");
    }
    return {};
}

bool CastSession::start(const QString &deviceId)
{
    const QVariantMap device = m_devices.find(deviceId);
    if (device.isEmpty())
        return false;
    m_server.clear();
    m_device = device;
    m_client.connectTo(QHostAddress(device.value("host").toString()), quint16(device.value("port").toUInt()));
    emit stateChanged();
    return true;
}

void CastSession::stop()
{
    m_client.close();
    m_server.clear();
    m_device.clear();
    m_path.clear();
    m_offset = m_duration = m_last = 0;
    emit stateChanged();
}

bool CastSession::casting() const
{
    return active() && !m_path.isEmpty();
}

bool CastSession::playing() const
{
    const auto s = m_client.state();
    return casting() && (s == CastV2Client::State::Playing || s == CastV2Client::State::Buffering || s == CastV2Client::State::Loading);
}

QString CastSession::note() const
{
    if (!active() || m_path.isEmpty() || m_plan.mode != CastFormats::Plan::Convert)
        return {};
    return m_plan.convertVideo && m_plan.convertAudio ? tr("Converting the video and sound for %1").arg(deviceName())
           : m_plan.convertVideo                      ? tr("Converting the video for %1").arg(deviceName())
                                                      : tr("Converting the sound for %1").arg(deviceName());
}

QString CastSession::playFile(const QString &path, const QString &title, double start, int audio, const QString &subtitles,
                              int subtitleStream)
{
    if (!active())
        return tr("Pick a TV first.");
    if (!QFileInfo(path).isFile())
        return tr("That file isn't there any more.");
    const auto probe = CastPipeline::probe(path);
    if (!probe)
        return tr("This file can't be read.");
    m_path = path;
    m_stream = m_relayed = false;
    m_source = {path, {}, {}, {}, false};
    ++m_generation;
    m_title = title;
    m_subtitles = subtitles;
    m_subtitleStream = subtitleStream;
    m_plan = CastFormats::plan(*probe, audio);
    m_duration = probe->duration;
    m_last = start;
    m_error.clear();
    send(start);
    emit stateChanged();
    return {};
}

QString CastSession::playStream(const QVariantMap &source, const QString &title, double start)
{
    if (!active())
        return tr("Pick a TV first.");
    const QUrl link(source.value("video").toString());
    if (!link.isValid() || (link.scheme() != QLatin1String("http") && link.scheme() != QLatin1String("https")))
        return tr("This can't be played on a TV.");
    m_source = {source.value("video").toString(), source.value("audio").toString(), source.value("referrer").toByteArray(),
                source.value("userAgent").toByteArray(), source.value("live").toBool()};
    m_path = m_source.video;
    m_stream = true;
    m_title = title;
    m_subtitles.clear();
    m_subtitleStream = -1;
    m_duration = 0;
    m_last = m_source.live ? 0 : start;
    m_error.clear();
    ++m_generation;
    // Through OpenRave when the TV couldn't fetch it as it is: a web video's two links, or a host that wants headers.
    m_relayed = !m_source.audio.isEmpty() || !m_source.referrer.isEmpty() || !m_source.userAgent.isEmpty();
    if (m_relayed)
        relay(m_last);
    else
        send(m_last);
    emit stateChanged();
    return {};
}

void CastSession::relay(double start)
{
    // Probing reads from the network: on a thread, and back here when it's done (or dropped if something else is sent).
    const int generation = ++m_generation;
    const CastPipeline::Source source = m_source;
    QPointer<CastSession> self(this);
    std::thread([self, source, generation, start] {
        const auto probe = CastPipeline::probe(source);
        QMetaObject::invokeMethod(qApp, [self, probe, generation, start] {
            if (!self || generation != self->m_generation || !self->m_stream)
                return;
            if (!probe) {
                self->m_error = tr("Couldn't open the stream to send it to the TV.");
                const QString why = self->m_error;
                self->m_path.clear();
                emit self->lost(why);
                emit self->stateChanged();
                return;
            }
            self->m_plan = CastFormats::plan(*probe, -1);
            if (self->m_plan.mode == CastFormats::Plan::Direct)
                self->m_plan.mode = CastFormats::Plan::Repackage; // it goes through us either way: copied as it is
            self->m_duration = probe->duration;
            self->send(start);
            emit self->stateChanged();
        });
    }).detach();
}

void CastSession::send(double start)
{
    m_server.clear(); // the last stream's links stop working
    const QHostAddress tv(m_device.value("host").toString()), local = m_client.localAddress();
    QString url, type = QStringLiteral("video/mp4");
    if (m_stream && !m_relayed) { // the TV fetches the link itself
        const QString path = QUrl(m_source.video).path().toLower();
        type = path.endsWith(QLatin1String(".m3u8")) || path.endsWith(QLatin1String(".m3u")) ? QStringLiteral("application/x-mpegurl")
               : path.endsWith(QLatin1String(".mpd"))  ? QStringLiteral("application/dash+xml")
               : path.endsWith(QLatin1String(".webm")) ? QStringLiteral("video/webm")
               : path.endsWith(QLatin1String(".ts"))   ? QStringLiteral("video/mp2t")
                                                       : QStringLiteral("video/mp4");
        m_offset = 0; // the TV seeks in it itself
        m_client.load({m_source.video, type, m_title, {}, {}, m_source.live, m_source.live ? 0 : start, 0});
        return;
    }
    if (m_stream) { // through OpenRave: its links, copied or converted
        const CastPipeline::Source source = m_source;
        const CastFormats::Plan plan = m_plan;
        url = m_server.shareStream([source, plan, start] { return new CastStream(source, plan, start); },
                                   QStringLiteral("stream.mp4"), type, tv, local);
        m_offset = m_source.live ? 0 : start;
    } else if (m_plan.mode == CastFormats::Plan::Direct) {
        type = QMimeDatabase().mimeTypeForFile(m_path).name();
        url = m_server.share(m_path, type, tv, local);
        m_offset = 0; // the TV seeks in the file itself
    } else {
        const QString path = m_path;
        const CastFormats::Plan plan = m_plan;
        url = m_server.shareStream([path, plan, start] { return new CastStream({path, {}, {}, {}, false}, plan, start); },
                                   QFileInfo(m_path).completeBaseName() + QStringLiteral(".mp4"), type, tv, local);
        m_offset = start; // the stream starts there; the TV counts from 0
    }
    if (url.isEmpty()) {
        m_error = tr("Couldn't share the file with the TV.");
        emit stateChanged();
        return;
    }
    // Subtitles: WebVTT, timed to the stream (which may start later in the film).
    QString vtt;
    if (!m_subtitles.isEmpty() || m_subtitleStream >= 0) {
        const QByteArray text = CastPipeline::webvtt(m_subtitles.isEmpty() ? m_path : m_subtitles,
                                                     m_subtitles.isEmpty() ? m_subtitleStream : -1, m_offset);
        if (!text.isEmpty())
            vtt = m_server.shareData(text, QStringLiteral("subtitles.vtt"), QStringLiteral("text/vtt"), tv, local);
    }
    const bool direct = !m_stream && m_plan.mode == CastFormats::Plan::Direct;
    m_client.load({url, type, m_title, {}, vtt, m_source.live, direct ? start : 0,
                   direct || m_duration <= 0 ? 0 : qMax(0.0, m_duration - m_offset)});
}

void CastSession::seek(double seconds)
{
    if (m_source.live)
        return; // live TV: only play and pause
    if (m_path.isEmpty() || (m_stream && !m_relayed) || (!m_stream && m_plan.mode == CastFormats::Plan::Direct)) {
        m_client.seek(seconds);
        return;
    }
    send(qMax(0.0, seconds)); // a stream can't seek: a new one from there
    emit positionChanged();
}
