#include "CastSession.h"
#include "CastPipeline.h"

#include <QFileInfo>
#include <QMimeDatabase>

CastSession::CastSession(QObject *parent) : QObject(parent)
{
    connect(&m_devices, &CastDevices::changed, this, &CastSession::devicesChanged);
    connect(&m_client, &CastV2Client::stateChanged, this, [this] {
        const auto s = m_client.state();
        s == CastV2Client::State::Playing ? m_tick.start() : m_tick.stop();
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

void CastSession::send(double start)
{
    m_server.clear(); // the last stream's links stop working
    const QHostAddress tv(m_device.value("host").toString()), local = m_client.localAddress();
    QString url, type = QStringLiteral("video/mp4");
    if (m_plan.mode == CastFormats::Plan::Direct) {
        type = QMimeDatabase().mimeTypeForFile(m_path).name();
        url = m_server.share(m_path, type, tv, local);
        m_offset = 0; // the TV seeks in the file itself
    } else {
        const QString path = m_path;
        const CastFormats::Plan plan = m_plan;
        url = m_server.shareStream([path, plan, start] { return new CastStream(path, plan, start); },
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
    const bool direct = m_plan.mode == CastFormats::Plan::Direct;
    m_client.load({url, type, m_title, {}, vtt, false, direct ? start : 0, direct ? 0 : qMax(0.0, m_duration - m_offset)});
}

void CastSession::seek(double seconds)
{
    if (m_path.isEmpty() || m_plan.mode == CastFormats::Plan::Direct) {
        m_client.seek(seconds);
        return;
    }
    send(qMax(0.0, seconds)); // a stream can't seek: a new one from there
    emit positionChanged();
}
