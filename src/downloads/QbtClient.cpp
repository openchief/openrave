#include "QbtClient.h"

#include "DownloadLog.h"
#include "DownloadsData.h"

#include <QDir>
#include <QHttpMultiPart>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QUrlQuery>
#include <QVersionNumber>

namespace {
constexpr int Timeout = 10000;
constexpr qint64 MaxList = 16 * 1024 * 1024;
const QString Category = QStringLiteral("openrave");
} // namespace

QbtClient::QbtClient(const QUrl &base, const QString &user, const QString &password, QObject *parent)
    : DownloadBackend(parent), m_base(base), m_user(user), m_password(password)
{
    connect(&m_poll, &QTimer::timeout, this, &QbtClient::poll);
    m_poll.start(2000);
    QMetaObject::invokeMethod(this, &QbtClient::login, Qt::QueuedConnection);
}

QNetworkReply *QbtClient::post(const QString &path, const QList<std::pair<QString, QString>> &fields)
{
    QUrlQuery body;
    for (const auto &[key, value] : fields)
        body.addQueryItem(key, QString::fromUtf8(QUrl::toPercentEncoding(value)));
    QNetworkRequest request(m_base.resolved(QUrl(path)));
    request.setTransferTimeout(Timeout);
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/x-www-form-urlencoded"));
    return m_net.post(request, body.toString(QUrl::FullyEncoded).toUtf8());
}

void QbtClient::login()
{
    if (m_loggingIn || m_refused)
        return;
    m_loggingIn = true;
    QNetworkReply *reply = post(QStringLiteral("api/v2/auth/login"), {{"username", m_user}, {"password", m_password}});
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        m_loggingIn = false;
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (reply->error() != QNetworkReply::NoError && status == 0) {
            emit problem(tr("Can't reach qBittorrent at %1: %2").arg(m_base.toDisplayString(), reply->errorString()));
            return;
        }
        // Refused: don't try again (qBittorrent bans an address after a few wrong passwords) until Settings change,
        // which makes a new client.
        DownloadLog::write(QStringLiteral("qBittorrent login: HTTP %1 %2").arg(status).arg(reply->errorString()));
        if (status == 403) {
            m_refused = true;
            emit problem(tr("qBittorrent turned this computer away after too many wrong passwords. Wait, or check its settings."));
            return;
        }
        // In: 200 "Ok." (qBittorrent 4) or 204 (5). Anything else: a wrong password, or an address it won't serve.
        if (!(status == 204 || (status == 200 && reply->readAll().trimmed() == "Ok."))) {
            m_refused = true;
            emit problem(tr("qBittorrent refused the login. Check the username and password, and the address."));
            return;
        }
        m_loggedIn = true;
        emit problem({});
        QNetworkRequest version(m_base.resolved(QUrl(QStringLiteral("api/v2/app/webapiVersion"))));
        version.setTransferTimeout(Timeout);
        QNetworkReply *v = m_net.get(version);
        connect(v, &QNetworkReply::finished, this, [this, v] {
            v->deleteLater();
            m_stopStart = QVersionNumber::fromString(QString::fromLatin1(v->read(32))) >= QVersionNumber(2, 11);
        });
        post(QStringLiteral("api/v2/torrents/createCategory"), {{"category", Category}})->deleteLater(); // 409 if there
        for (const auto &[magnet, file] : std::exchange(m_waiting, {}))
            addForm(magnet, file);
        poll();
    });
}

void QbtClient::poll()
{
    if (!m_loggedIn) {
        login();
        return;
    }
    if (m_polling)
        return;
    m_polling = true;
    QUrl url = m_base.resolved(QUrl(QStringLiteral("api/v2/torrents/info")));
    url.setQuery(QUrlQuery{{"category", Category}, {"sort", "added_on"}, {"reverse", "true"}});
    QNetworkRequest request(url);
    request.setTransferTimeout(Timeout);
    QNetworkReply *reply = m_net.get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply] { readList(reply); });
}

void QbtClient::readList(QNetworkReply *reply)
{
    reply->deleteLater();
    m_polling = false;
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (status == 403) { // the session ran out (or qBittorrent restarted)
        m_loggedIn = false;
        return;
    }
    if (reply->error() != QNetworkReply::NoError || reply->bytesAvailable() > MaxList) {
        emit problem(tr("Can't reach qBittorrent at %1: %2").arg(m_base.toDisplayString(), reply->errorString()));
        DownloadLog::write(QStringLiteral("qBittorrent list: %1").arg(reply->errorString()));
        m_loggedIn = false;
        return;
    }
    QVariantList items;
    for (const QJsonValue &v : QJsonDocument::fromJson(reply->readAll()).array()) {
        const QJsonObject t = v.toObject();
        const QString id = t.value("hash").toString();
        if (!DownloadsData::isTorrentId(id))
            continue;
        m_sequential.insert(id, t.value("seq_dl").toBool());
        const qint64 eta = t.value("eta").toInteger(-1);
        QString path = t.value("content_path").toString();
        if (path.isEmpty() && !t.value("save_path").toString().isEmpty())
            path = QDir(t.value("save_path").toString()).filePath(t.value("name").toString());
        items.append(QVariantMap{
            {"id", id}, {"name", t.value("name").toString()}, {"state", DownloadsData::qbtState(t.value("state").toString())},
            {"progress", t.value("progress").toDouble()}, {"size", t.value("size").toInteger()},
            {"done", t.value("completed").toInteger()}, {"down", t.value("dlspeed").toInteger()},
            {"up", t.value("upspeed").toInteger()}, {"eta", eta >= 8640000 ? -1 : eta}, // qBittorrent's "never"
            {"seeds", t.value("num_seeds").toInt()}, {"peers", t.value("num_leechs").toInt()},
            {"ratio", t.value("ratio").toDouble()}, {"path", path}, {"error", QString()}});
    }
    emit problem({});
    if (items != m_items) {
        m_items = items;
        emit changed();
    }
}

QString QbtClient::addMagnet(const QString &magnet)
{
    if (!DownloadsData::isMagnet(magnet))
        return tr("That isn't a magnet link: it should start with magnet:? and name a torrent.");
    return addForm(magnet, {});
}

QString QbtClient::addTorrentFile(const QByteArray &data)
{
    if (data.isEmpty() || data.size() > DownloadsData::MaxTorrentFile || !data.startsWith('d')) // bencoded: a dictionary
        return tr("That isn't a torrent file OpenRave can read.");
    return addForm({}, data);
}

QString QbtClient::addForm(const QString &magnet, const QByteArray &file)
{
    if (!m_loggedIn) { // sent once logged in; a login that fails says why (problem)
        m_waiting.append({magnet, file});
        login();
        return {};
    }
    auto *form = new QHttpMultiPart(QHttpMultiPart::FormDataType);
    auto field = [form](const QString &name, const QByteArray &value, const QString &fileName = {}) {
        QHttpPart part;
        QString disposition = QStringLiteral("form-data; name=\"%1\"").arg(name);
        if (!fileName.isEmpty())
            disposition += QStringLiteral("; filename=\"%1\"").arg(fileName);
        part.setHeader(QNetworkRequest::ContentDispositionHeader, disposition);
        part.setBody(value);
        form->append(part);
    };
    if (!magnet.isEmpty())
        field("urls", magnet.toUtf8());
    else
        field("torrents", file, QStringLiteral("download.torrent"));
    field("category", Category.toUtf8());
    // Our options, for this torrent only; -1 is no limit to qBittorrent, 0 stops it as soon as it's done.
    field("ratioLimit", QByteArray::number(!m_options.seeding ? 0 : m_options.ratioLimit > 0 ? m_options.ratioLimit : -1));
    field("seedingTimeLimit", QByteArray::number(!m_options.seeding ? 0 : m_options.seedDays > 0 ? m_options.seedDays * 24 * 60 : -1));
    field("dlLimit", QByteArray::number(qint64(m_options.downloadLimit) * 1024)); // bytes/s, 0 none
    field("upLimit", QByteArray::number(qint64(m_options.uploadLimit) * 1024));
    field("sequentialDownload", m_options.sequential ? "true" : "false");
    DownloadLog::write(QStringLiteral("qBittorrent add %1").arg(magnet.isEmpty() ? QStringLiteral("a .torrent file") : magnet.left(80)));
    QNetworkRequest request(m_base.resolved(QUrl(QStringLiteral("api/v2/torrents/add"))));
    request.setTransferTimeout(Timeout);
    QNetworkReply *reply = m_net.post(request, form);
    form->setParent(reply);
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        const QByteArray answer = reply->readAll().trimmed();
        DownloadLog::write(QStringLiteral("qBittorrent add: %1 %2").arg(QString::fromUtf8(answer.left(80)), reply->errorString()));
        if (reply->error() != QNetworkReply::NoError || answer == "Fails.")
            emit failed(tr("qBittorrent didn't add that torrent (it may be there already, or not a torrent)."));
        else
            poll();
    });
    return {};
}

void QbtClient::action(const QString &path, const QString &id, const QList<std::pair<QString, QString>> &more)
{
    // Only our own torrents: an ID on our list, never one of the user's other torrents.
    if (!m_loggedIn || !DownloadsData::isTorrentId(id)
        || std::none_of(m_items.cbegin(), m_items.cend(), [&](const QVariant &t) { return t.toMap().value("id") == id; }))
        return;
    QNetworkReply *reply = post(path, QList<std::pair<QString, QString>>{{"hashes", id}} + more);
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        poll();
    });
}

void QbtClient::pause(const QString &id)
{
    action(m_stopStart ? QStringLiteral("api/v2/torrents/stop") : QStringLiteral("api/v2/torrents/pause"), id);
}

void QbtClient::resume(const QString &id)
{
    action(m_stopStart ? QStringLiteral("api/v2/torrents/start") : QStringLiteral("api/v2/torrents/resume"), id);
}

void QbtClient::remove(const QString &id, bool deleteFiles)
{
    action(QStringLiteral("api/v2/torrents/delete"), id, {{"deleteFiles", deleteFiles ? "true" : "false"}});
}

void QbtClient::apply(const DownloadsData::Options &o)
{
    m_options = o;
    const QString ratio = QString::number(!o.seeding ? 0 : o.ratioLimit > 0 ? o.ratioLimit : -1);
    const QString minutes = QString::number(!o.seeding ? 0 : o.seedDays > 0 ? o.seedDays * 24 * 60 : -1);
    for (const QVariant &t : std::as_const(m_items)) { // ours only: qBittorrent's own preferences stay the user's
        const QString id = t.toMap().value("id").toString();
        action(QStringLiteral("api/v2/torrents/setShareLimits"), id,
               {{"ratioLimit", ratio}, {"seedingTimeLimit", minutes}, {"inactiveSeedingTimeLimit", "-2"}}); // -2: qBittorrent's
        action(QStringLiteral("api/v2/torrents/setDownloadLimit"), id, {{"limit", QString::number(qint64(o.downloadLimit) * 1024)}});
        action(QStringLiteral("api/v2/torrents/setUploadLimit"), id, {{"limit", QString::number(qint64(o.uploadLimit) * 1024)}});
        if (m_sequential.value(id) != o.sequential) // a toggle: only those that differ
            action(QStringLiteral("api/v2/torrents/toggleSequentialDownload"), id);
    }
    DownloadLog::write(QStringLiteral("qBittorrent options applied to %1 torrents").arg(m_items.size()));
}
