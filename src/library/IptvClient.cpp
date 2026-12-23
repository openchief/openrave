#include "IptvClient.h"
#include "AppHome.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QTimer>
#include <QNetworkReply>
#include <QQmlEngine>
#include <QSaveFile>
#include <QThread>

namespace {

const QStringList Files{QStringLiteral("channels"), QStringLiteral("streams"), QStringLiteral("logos"),
                        QStringLiteral("countries"), QStringLiteral("categories"), QStringLiteral("blocklist")};
constexpr qint64 FreshSecs = 24 * 60 * 60; // iptv-org rebuilds its data about once a day
constexpr qint64 CheckMs = 3 * 60 * 60 * 1000; // a stream's check holds this long
constexpr int MaxChecks = 4; // at once
constexpr int MaxQueued = 40; // channels waiting; older asks (rows long scrolled past) are dropped
constexpr int CheckTimeoutMs = 5000;
constexpr qint64 CheckBytes = 4096; // enough to see a playlist or video start; the rest is never read

QString dir() { return AppHome::path() + QStringLiteral("/iptv"); }
QString file(const QString &name) { return dir() + QLatin1Char('/') + name + QStringLiteral(".json"); }

QByteArray read(const QString &name)
{
    QFile f(file(name));
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

} // namespace

IptvClient::IptvClient(QObject *parent)
    : QAbstractListModel(parent)
{
}

IptvClient *IptvClient::instance()
{
    static IptvClient *one = new IptvClient; // lives as long as the app; QML is told not to delete it (create)
    return one;
}

IptvClient *IptvClient::create(QQmlEngine *, QJSEngine *)
{
    QQmlEngine::setObjectOwnership(instance(), QQmlEngine::CppOwnership);
    return instance();
}

void IptvClient::setStatus(const QString &status, const QString &error)
{
    m_status = status;
    m_error = error;
    emit statusChanged();
}

void IptvClient::load()
{
    if (m_status == QLatin1String("loading") || m_status == QLatin1String("ready"))
        return;
    setStatus(QStringLiteral("loading"));
    AppHome::ensure();
    QDir().mkpath(dir());
    m_pending = int(Files.size());
    for (const QString &name : Files) {
        const QFileInfo cached(file(name));
        if (cached.exists() && cached.lastModified().secsTo(QDateTime::currentDateTime()) < FreshSecs) {
            fetched();
            continue;
        }
        QNetworkRequest request(QUrl(QStringLiteral("https://iptv-org.github.io/api/%1.json").arg(name)));
        if (cached.exists()) // only send it again if it changed
            request.setRawHeader("If-Modified-Since", QLocale::c().toString(cached.lastModified().toUTC(),
                                 QStringLiteral("ddd, dd MMM yyyy hh:mm:ss 'GMT'")).toLatin1());
        request.setTransferTimeout(60000);
        QNetworkReply *reply = m_net.get(request);
        connect(reply, &QNetworkReply::finished, this, [this, reply, name] {
            reply->deleteLater();
            const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            if (reply->error() == QNetworkReply::NoError && code == 200) {
                QSaveFile out(file(name));
                if (!(out.open(QIODevice::WriteOnly) && out.write(reply->readAll()) >= 0 && out.commit()))
                    qWarning("iptv: couldn't save %s", qPrintable(name));
            } else if (code == 304) {
                QFile f(file(name)); // unchanged: fresh for another day
                if (f.open(QIODevice::ReadWrite))
                    f.setFileTime(QDateTime::currentDateTime(), QFileDevice::FileModificationTime);
            } else {
                qWarning("iptv: %s: %s", qPrintable(name), qPrintable(reply->errorString())); // the old copy will do
            }
            fetched();
        });
    }
}

void IptvClient::fetched()
{
    if (--m_pending > 0)
        return;
    if (!QFile::exists(file(QStringLiteral("channels"))) || !QFile::exists(file(QStringLiteral("streams")))) {
        setStatus(QStringLiteral("error"), tr("Couldn't download the channel list from iptv-org."));
        return;
    }
    // ~20 MB of JSON: parsed and joined off the main thread, so the window keeps drawing.
    QThread *worker = QThread::create([this] {
        auto catalog = std::make_shared<const IptvCatalog>(IptvCatalog::build(
            read(QStringLiteral("channels")), read(QStringLiteral("streams")), read(QStringLiteral("logos")),
            read(QStringLiteral("countries")), read(QStringLiteral("categories")), read(QStringLiteral("blocklist"))));
        QMetaObject::invokeMethod(this, [this, catalog] {
            m_catalog = catalog;
            // Checks from earlier runs that still hold.
            const qint64 now = QDateTime::currentMSecsSinceEpoch();
            for (const QJsonValue &v : QJsonDocument::fromJson(read(QStringLiteral("checks"))).array()) {
                const qint64 at = qint64(v[QLatin1String("at")].toDouble());
                if (now - at < CheckMs)
                    m_checks.insert(v[QLatin1String("url")].toString(), {v[QLatin1String("online")].toBool(), at});
            }
            m_byId.clear();
            for (int i = 0; i < catalog->channels.size(); ++i)
                m_byId.insert(catalog->channels[i].id, i);
            rebuild();
            setStatus(catalog->channels.isEmpty() ? QStringLiteral("error") : QStringLiteral("ready"),
                      catalog->channels.isEmpty() ? tr("The channel list from iptv-org couldn't be read.") : QString());
        }, Qt::QueuedConnection);
    });
    connect(worker, &QThread::finished, worker, &QObject::deleteLater);
    worker->start();
}

void IptvClient::rebuild()
{
    beginResetModel();
    m_rows.clear();
    m_rowOf.clear();
    m_matches = 0;
    if (m_catalog) {
        const QString search = m_search.trimmed();
        int header = -1;
        for (int i = 0; i < m_catalog->channels.size(); ++i) {
            const IptvChannel &c = m_catalog->channels[i];
            if (!m_category.isEmpty() && !c.categories.contains(m_category))
                continue;
            if (!search.isEmpty() && !c.name.contains(search, Qt::CaseInsensitive) && !c.altName.contains(search, Qt::CaseInsensitive)
                && !c.id.contains(search, Qt::CaseInsensitive) && !c.countryName.contains(search, Qt::CaseInsensitive))
                continue;
            if (header < 0 || m_rows[header].country != c.country) {
                header = int(m_rows.size());
                m_rows.append({-1, c.country, 0, i});
            }
            ++m_rows[header].count;
            ++m_matches;
            if (!m_collapsed.contains(c.country)) {
                m_rowOf.insert(i, int(m_rows.size()));
                m_rows.append({i, c.country, 0, i});
            }
        }
    }
    endResetModel();
    emit filterChanged();
}

void IptvClient::setSearch(const QString &text)
{
    if (text == m_search)
        return;
    m_search = text;
    rebuild();
}

void IptvClient::setCategory(const QString &id)
{
    if (id == m_category)
        return;
    m_category = id;
    rebuild();
}

void IptvClient::toggleCountry(const QString &country)
{
    if (!m_collapsed.remove(country))
        m_collapsed.insert(country);
    rebuild();
}

int IptvClient::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_rows.size());
}

QVariant IptvClient::data(const QModelIndex &index, int role) const
{
    if (!m_catalog || index.row() < 0 || index.row() >= m_rows.size())
        return {};
    const Row &row = m_rows[index.row()];
    if (row.channel < 0) { // a country's header: its name and flag come from its first matching channel
        const IptvChannel &first = m_catalog->channels[row.first];
        switch (role) {
        case Kind: return QStringLiteral("country");
        case Country: return row.country;
        case CountryName: return first.countryName;
        case Flag: return first.flag;
        case Collapsed: return m_collapsed.contains(row.country);
        case Count: return row.count;
        default: return {};
        }
    }
    const IptvChannel &c = m_catalog->channels[row.channel];
    switch (role) {
    case Kind: return QStringLiteral("channel");
    case Id: return c.id;
    case Name: return c.name;
    case AltName: return c.altName;
    case Country: return c.country;
    case CountryName: return c.countryName;
    case Flag: return c.flag;
    case Feeds: return c.feeds;
    case HasStreams: return !c.streams.isEmpty();
    case State: return IptvCatalog::channelState(c.streams, streamStates(c));
    default: return {};
    }
}

QHash<int, QByteArray> IptvClient::roleNames() const
{
    return {{Kind, "kind"}, {Id, "channelId"}, {Name, "name"}, {AltName, "altName"}, {Country, "country"},
            {CountryName, "countryName"}, {Flag, "flag"}, {Feeds, "feeds"}, {HasStreams, "hasStreams"},
            {Collapsed, "collapsed"}, {Count, "count"}, {State, "streamState"}};
}

QVariantList IptvClient::categories() const
{
    QVariantList out;
    if (m_catalog)
        for (const auto &[id, name] : m_catalog->categories)
            out << QVariantMap{{"id", id}, {"name", name}};
    return out;
}

QVariantList IptvClient::streams(const QString &channelId) const
{
    QVariantList out;
    if (!m_catalog || !m_byId.contains(channelId))
        return out;
    const IptvChannel &c = m_catalog->channels[m_byId.value(channelId)];
    const QStringList states = streamStates(c);
    for (int i = 0; i < c.streams.size(); ++i) {
        const IptvStream &s = c.streams[i];
        out << QVariantMap{{"title", s.title}, {"url", s.url}, {"referrer", s.referrer}, {"userAgent", s.userAgent},
                           {"quality", s.quality}, {"labels", s.labels}, {"state", states[i]}, {"index", i}};
    }
    std::stable_sort(out.begin(), out.end(), [](const QVariant &a, const QVariant &b) { // working first, dead last
        const auto rank = [](const QVariant &v) { const QString s = v.toMap().value("state").toString(); return s == "online" ? 0 : s.isEmpty() ? 1 : 2; };
        return rank(a) < rank(b);
    });
    return out;
}

bool IptvClient::stream(const QString &channelId, int index, IptvStream *out, QString *channelName) const
{
    if (!m_catalog || !m_byId.contains(channelId))
        return false;
    const IptvChannel &c = m_catalog->channels[m_byId.value(channelId)];
    if (c.streams.isEmpty())
        return false;
    *out = c.streams.value(index, c.streams.first());
    *channelName = c.name;
    return true;
}

QString IptvClient::logoUrl(const QString &channelId) const
{
    return m_catalog && m_byId.contains(channelId) ? m_catalog->channels[m_byId.value(channelId)].logo : QString();
}

QStringList IptvClient::streamStates(const IptvChannel &c) const
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    QStringList out;
    for (const IptvStream &s : c.streams) {
        const auto it = m_checks.constFind(s.url);
        out << (it == m_checks.cend() || now - it->at >= CheckMs ? QString()
                : it->online ? QStringLiteral("online") : QStringLiteral("offline"));
    }
    return out;
}

void IptvClient::check(const QString &channelId)
{
    if (!m_catalog || !m_byId.contains(channelId))
        return;
    const int index = m_byId.value(channelId);
    const QStringList states = streamStates(m_catalog->channels[index]);
    if (!states.contains(QString()))
        return; // none to check: all checked lately, or no streams
    m_queue.removeAll(index);
    m_queue.append(index);
    while (m_queue.size() > MaxQueued)
        m_queue.removeFirst();
    pump();
}

void IptvClient::pump()
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    while (m_running.size() < MaxChecks && !m_queue.isEmpty()) {
        const int index = m_queue.takeLast();
        const IptvChannel &c = m_catalog->channels[index];
        for (const IptvStream &s : c.streams) {
            const auto it = m_checks.constFind(s.url);
            if ((it != m_checks.cend() && now - it->at < CheckMs) || m_running.contains(s.url))
                continue;
            if (m_running.size() >= MaxChecks) { // the rest of this channel later
                m_queue.append(index);
                break;
            }
            m_running.insert(s.url);
            QNetworkRequest request{QUrl(s.url)};
            request.setTransferTimeout(CheckTimeoutMs);
            // HTTP/1.1, as mpv asks: some stream hosts get HTTP/2 wrong, and a check must see what the player will.
            request.setAttribute(QNetworkRequest::Http2AllowedAttribute, false);
            if (!s.referrer.isEmpty())
                request.setRawHeader("Referer", s.referrer.toUtf8().replace('\r', "").replace('\n', ""));
            if (!s.userAgent.isEmpty())
                request.setHeader(QNetworkRequest::UserAgentHeader, s.userAgent);
            QNetworkReply *reply = m_net.get(request);
            auto done = std::make_shared<bool>(false);
            const QString url = s.url;
            const auto judge = [this, reply, done, url] {
                if (*done)
                    return;
                *done = true;
                const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
                const bool online = reply->error() == QNetworkReply::NoError || reply->bytesAvailable() > 0
                    ? IptvCatalog::looksLive(status, reply->rawHeader("Content-Type"), reply->peek(CheckBytes))
                    : false;
                reply->abort(); // a live stream never ends on its own: stop reading here
                reply->deleteLater();
                checked(url, online);
            };
            connect(reply, &QNetworkReply::readyRead, this, [reply, judge] {
                if (reply->bytesAvailable() >= CheckBytes)
                    judge();
            });
            connect(reply, &QNetworkReply::finished, this, judge);
        }
    }
}

void IptvClient::checked(const QString &url, bool online)
{
    m_running.remove(url);
    m_checks.insert(url, {online, QDateTime::currentMSecsSinceEpoch()});
    for (int i = 0; m_catalog && i < m_catalog->channels.size(); ++i) { // the rows showing a channel with this stream
        if (!m_rowOf.contains(i))
            continue;
        for (const IptvStream &s : m_catalog->channels[i].streams) {
            if (s.url == url) {
                const QModelIndex row = index(m_rowOf.value(i));
                emit dataChanged(row, row, {State});
                break;
            }
        }
    }
    if (!m_saveQueued) { // one write for a burst of checks
        m_saveQueued = true;
        QTimer::singleShot(2000, this, &IptvClient::saveChecks);
    }
    pump();
}

void IptvClient::saveChecks()
{
    m_saveQueued = false;
    QJsonArray out;
    for (auto it = m_checks.cbegin(); it != m_checks.cend(); ++it)
        out.append(QJsonObject{{"url", it.key()}, {"online", it->online}, {"at", double(it->at)}});
    QSaveFile f(file(QStringLiteral("checks")));
    if (f.open(QIODevice::WriteOnly) && f.write(QJsonDocument(out).toJson(QJsonDocument::Compact)) >= 0)
        f.commit();
}
