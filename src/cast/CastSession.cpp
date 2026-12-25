#include "CastSession.h"

#include <QFileInfo>
#include <QMimeDatabase>

CastSession::CastSession(QObject *parent) : QObject(parent)
{
    connect(&m_devices, &CastDevices::changed, this, &CastSession::devicesChanged);
    connect(&m_client, &CastV2Client::stateChanged, this, [this] {
        m_client.state() == CastV2Client::State::Playing ? m_tick.start() : m_tick.stop();
        emit stateChanged();
        emit positionChanged();
    });
    connect(&m_client, &CastV2Client::statusChanged, this, [this] {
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
    emit stateChanged();
}

QString CastSession::playFile(const QString &path, const QString &title, double start)
{
    if (!active())
        return tr("Pick a TV first.");
    if (!QFileInfo(path).isFile())
        return tr("That file isn't there any more.");
    // shortcut: sent as it is; repackaging and converting for what the TV can't play come next (CastPipeline).
    const QString type = QMimeDatabase().mimeTypeForFile(path).name();
    const QString url = m_server.share(path, type, QHostAddress(m_device.value("host").toString()), m_client.localAddress());
    if (url.isEmpty())
        return tr("Couldn't share the file with the TV.");
    m_client.load({url, type, title, {}, {}, false, start});
    return {};
}
