#include "Downloads.h"

#include "AppHome.h"
#include "DownloadLog.h"
#include "DownloadsData.h"
#include "QbtClient.h"
#include "TorrentEngine.h"

#include <QDir>
#include <QFile>
#include <QSettings>
#include <QStandardPaths>

Downloads::Downloads(QObject *parent)
    : QObject(parent)
{
    QSettings s(AppHome::configFile(), QSettings::IniFormat);
    s.beginGroup(QStringLiteral("downloads"));
    m_client = s.value("client", "builtin").toString() == QLatin1String("qbittorrent") ? QStringLiteral("qbittorrent")
                                                                                      : QStringLiteral("builtin");
    m_folder = s.value("folder", QStandardPaths::writableLocation(QStandardPaths::DownloadLocation) + QStringLiteral("/OpenRave")).toString();
    QVariantMap saved;
    for (const QString &key : s.childKeys())
        saved.insert(key, s.value(key));
    m_options = DownloadsData::fromMap(saved);
    DownloadLog::enabled() = m_options.debugLog;
    m_qbtUrl = s.value("qbtUrl", "http://localhost:8080/").toString();
    m_qbtUser = s.value("qbtUser", "admin").toString();
    m_qbtPassword = s.value("qbtPassword").toString();
    start();
}

Downloads::~Downloads()
{
    delete m_backend; // first: the built-in client saves its torrents as it goes
}

void Downloads::start()
{
    delete m_backend;
    setProblem({});
    const QUrl qbt(m_qbtUrl);
    if (m_client == QLatin1String("qbittorrent") && QbtClient::validBase(qbt))
        m_backend = new QbtClient(qbt, m_qbtUser, m_qbtPassword, this);
    else
        m_backend = new TorrentEngine(m_folder, m_options, this);
    m_backend->apply(m_options);
    DownloadLog::write(QStringLiteral("client: %1").arg(m_client));
    connect(m_backend, &DownloadBackend::changed, this, &Downloads::changed);
    connect(m_backend, &DownloadBackend::problem, this, &Downloads::setProblem);
    connect(m_backend, &DownloadBackend::failed, this, &Downloads::failed);
    emit changed();
}

void Downloads::save()
{
    QSettings s(AppHome::configFile(), QSettings::IniFormat);
    s.beginGroup(QStringLiteral("downloads"));
    s.setValue("client", m_client);
    s.setValue("folder", m_folder);
    const QVariantMap options = DownloadsData::toMap(m_options);
    for (auto it = options.cbegin(); it != options.cend(); ++it)
        s.setValue(it.key(), it.value());
    s.setValue("qbtUrl", m_qbtUrl);
    s.setValue("qbtUser", m_qbtUser);
    s.setValue("qbtPassword", m_qbtPassword); // like the TMDB key: config.ini is owner-only (AppHome)
    emit settingsChanged();
}

void Downloads::setProblem(const QString &message)
{
    if (message == m_problem)
        return;
    m_problem = message;
    emit problemChanged();
}

QVariantList Downloads::items() const { return m_backend ? m_backend->items() : QVariantList(); }

QString Downloads::add(const QString &text)
{
    const QString t = text.trimmed();
    DownloadLog::write(QStringLiteral("add asked: %1").arg(t.left(80)));
    if (t.isEmpty())
        return tr("Paste a magnet link, or pick a .torrent file.");
    if (t.startsWith(QLatin1String("magnet:"), Qt::CaseInsensitive))
        return m_backend->addMagnet(t);
    const QString path = t.startsWith(QLatin1String("file:")) ? QUrl(t).toLocalFile() : t;
    QFile file(path);
    if (!path.endsWith(QLatin1String(".torrent"), Qt::CaseInsensitive) || !file.open(QIODevice::ReadOnly))
        return tr("That isn't a magnet link or a .torrent file.");
    if (file.size() > DownloadsData::MaxTorrentFile)
        return tr("That isn't a torrent file OpenRave can read.");
    return m_backend->addTorrentFile(file.readAll());
}

QString Downloads::addTorrentData(const QByteArray &torrent) { return m_backend->addTorrentFile(torrent); }

void Downloads::pause(const QString &id) { if (DownloadsData::isTorrentId(id)) m_backend->pause(id); }
void Downloads::resume(const QString &id) { if (DownloadsData::isTorrentId(id)) m_backend->resume(id); }
void Downloads::remove(const QString &id, bool deleteFiles) { if (DownloadsData::isTorrentId(id)) m_backend->remove(id, deleteFiles); }

void Downloads::useBuiltin()
{
    if (m_client == QLatin1String("builtin"))
        return;
    m_client = QStringLiteral("builtin");
    save();
    start();
}

void Downloads::setFolder(const QUrl &folder)
{
    const QString path = folder.isLocalFile() ? folder.toLocalFile() : folder.toString();
    if (path.isEmpty() || !QDir::isAbsolutePath(path))
        return;
    m_folder = QDir::cleanPath(path);
    save();
    if (auto *engine = qobject_cast<TorrentEngine *>(m_backend.data()))
        engine->setFolder(m_folder);
}

void Downloads::setOption(const QString &key, const QVariant &value)
{
    QVariantMap map = DownloadsData::toMap(m_options);
    if (!map.contains(key))
        return;
    map.insert(key, value);
    m_options = DownloadsData::fromMap(map);
    DownloadLog::enabled() = m_options.debugLog;
    DownloadLog::write(QStringLiteral("option %1 = %2").arg(key, DownloadsData::toMap(m_options).value(key).toString()));
    save();
    m_backend->apply(m_options);
}

QUrl Downloads::logFolder() const { return QUrl::fromLocalFile(AppHome::path() + QStringLiteral("/downloads")); }

QString Downloads::useQbittorrent(const QString &url, const QString &user, const QString &password)
{
    QUrl base = QUrl::fromUserInput(url.trimmed());
    if (!QbtClient::validBase(base))
        return tr("Enter qBittorrent's Web UI address, like http://localhost:8080.");
    if (!base.path().endsWith(QLatin1Char('/')))
        base.setPath(base.path() + QLatin1Char('/')); // so api/v2/... resolves under it
    m_client = QStringLiteral("qbittorrent");
    m_qbtUrl = base.toString();
    m_qbtUser = user.trimmed();
    if (!password.isEmpty())
        m_qbtPassword = password;
    save();
    start();
    return {};
}
