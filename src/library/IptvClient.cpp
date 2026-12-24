#include "IptvClient.h"
#include "AppHome.h"
#include "PublicHost.h"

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
#include <QSettings>
#include <QThread>
#include <QThreadPool>
#include <QCoreApplication>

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
    : QObject(parent)
{
    // The last country picked, else the system's region (e.g. "IN" for India).
    m_country = QSettings(AppHome::configFile(), QSettings::IniFormat).value(QStringLiteral("iptv/country")).toString();
    connect(qApp, &QCoreApplication::aboutToQuit, this, [this] { saveChecks(true); }); // what the 30 s wait hadn't saved
    if (m_country.isEmpty())
        m_country = QLocale::territoryToCode(QLocale::system().territory());
}

void IptvClient::setCountry(const QString &code)
{
    if (code == m_country)
        return;
    m_country = code;
    QSettings(AppHome::configFile(), QSettings::IniFormat).setValue(QStringLiteral("iptv/country"), code);
    emit countryChanged();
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
                // Checked and written off the main thread: the two big files would make the window stutter.
                QThreadPool::globalInstance()->start([this, name, bytes = reply->readAll()] {
                    QSaveFile out(file(name));
                    if (!QJsonDocument::fromJson(bytes).isArray()) // a broken download would count as fresh for a day
                        qWarning("iptv: %s isn't a JSON list; keeping the old copy", qPrintable(name));
                    else if (!(out.open(QIODevice::WriteOnly) && out.write(bytes) >= 0 && out.commit()))
                        qWarning("iptv: couldn't save %s", qPrintable(name));
                    QMetaObject::invokeMethod(this, &IptvClient::fetched, Qt::QueuedConnection);
                });
                return;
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
    // ~20 MB of JSON: parsed and joined off the main thread, so the window keeps drawing. The result is kept in
    // index.bin, stamped with the files' times and sizes: the next launch with the same files just reads that.
    QThread *worker = QThread::create([this] {
        QByteArray stamp;
        for (const QString &name : Files) {
            const QFileInfo f(file(name));
            stamp += QByteArray::number(f.lastModified().toMSecsSinceEpoch()) + ':' + QByteArray::number(f.size()) + ';';
        }
        const QString indexFile = dir() + QStringLiteral("/index.bin");
        IptvCatalog built;
        QFile index(indexFile);
        const bool cached = index.open(QIODevice::ReadOnly) && index.readLine().trimmed() == stamp && IptvCatalog::fromBytes(index.readAll(), &built);
        index.close();
        if (!cached) {
            built = IptvCatalog::build([](const QString &name) { return read(name); });
            QSaveFile out(indexFile);
            if (!built.channels.isEmpty() && out.open(QIODevice::WriteOnly) && out.write(stamp + '\n') > 0 && out.write(built.toBytes()) > 0)
                out.commit();
        }
        auto catalog = std::make_shared<const IptvCatalog>(std::move(built));
        QMetaObject::invokeMethod(this, [this, catalog] {
            if (catalog->channels.isEmpty()) // unreadable: don't keep it as fresh, so Try again downloads it anew
                for (const QString &name : {QStringLiteral("channels"), QStringLiteral("streams")})
                    QFile::remove(file(name));
            {
                QMutexLocker guard(&m_catalogLock); // logoUrl reads it from Qt's image thread
                m_catalog = catalog;
            }
            // Checks from earlier runs that still hold.
            const qint64 now = QDateTime::currentMSecsSinceEpoch();
            for (const QJsonValue &v : QJsonDocument::fromJson(read(QStringLiteral("checks"))).array()) {
                const qint64 at = qint64(v[QLatin1String("at")].toDouble());
                if (now - at < CheckMs)
                    m_checks.insert(v[QLatin1String("url")].toString(), {v[QLatin1String("online")].toBool(), at});
            }
            setStatus(catalog->channels.isEmpty() ? QStringLiteral("error") : QStringLiteral("ready"),
                      catalog->channels.isEmpty() ? tr("The channel list from iptv-org couldn't be read.") : QString());
        }, Qt::QueuedConnection);
    });
    connect(worker, &QThread::finished, worker, &QObject::deleteLater);
    worker->start();
}

QVariantList IptvClient::categories() const
{
    QVariantList out;
    if (m_catalog)
        for (const auto &[id, name] : m_catalog->categories)
            out << QVariantMap{{"id", id}, {"name", name}};
    return out;
}

QVariantMap IptvClient::channel(const QString &channelId) const
{
    if (!m_catalog || !m_catalog->byId.contains(channelId))
        return {};
    return tile(m_catalog->channels[m_catalog->byId.value(channelId)]);
}

QVariantList IptvClient::streams(const QString &channelId) const
{
    QVariantList out;
    if (!m_catalog || !m_catalog->byId.contains(channelId))
        return out;
    const IptvChannel &c = m_catalog->channels[m_catalog->byId.value(channelId)];
    const QStringList states = streamStates(c);
    for (int i = 0; i < c.streams.size(); ++i) {
        const IptvStream &s = c.streams[i];
        out << QVariantMap{{"title", s.title}, {"url", s.url}, {"referrer", s.referrer}, {"userAgent", s.userAgent},
                           {"quality", s.quality}, {"labels", s.labels}, {"state", states[i]}, {"index", i}};
    }
    std::stable_sort(out.begin(), out.end(), [](const QVariant &a, const QVariant &b) { // working first, dead last; then by quality
        const auto rank = [](const QVariant &v) { const QString s = v.toMap().value("state").toString(); return s == "online" ? 0 : s.isEmpty() ? 1 : 2; };
        const auto height = [](const QVariant &v) { const QString q = v.toMap().value("quality").toString(); return q.left(q.indexOf(QLatin1Char('p'))).toInt(); };
        return rank(a) != rank(b) ? rank(a) < rank(b) : height(a) > height(b);
    });
    return out;
}

bool IptvClient::stream(const QString &channelId, int index, IptvStream *out, QString *channelName) const
{
    if (!m_catalog || !m_catalog->byId.contains(channelId))
        return false;
    const IptvChannel &c = m_catalog->channels[m_catalog->byId.value(channelId)];
    if (c.streams.isEmpty())
        return false;
    *out = c.streams.value(index, c.streams.first());
    *channelName = c.name;
    return true;
}

bool IptvClient::shown(const IptvChannel &c, bool all) const
{
    if (c.streams.isEmpty()) // nothing to play: not even "Show all channels" lists it (iptv-org keeps such entries)
        return false;
    if (all) // also those whose streams failed their check: they may come back
        return true;
    const QString state = IptvCatalog::channelState(c.streams, streamStates(c));
    return state != QLatin1String("none") && state != QLatin1String("offline");
}

QVariantMap IptvClient::tile(const IptvChannel &c) const
{
    return {{"id", c.id}, {"name", c.name}, {"altName", c.altName}, {"flag", c.flag},
            {"countryName", c.countryName}};
}

QVariantList IptvClient::countries() const
{
    QVariantList out;
    if (!m_catalog)
        return out;
    QHash<QString, int> streams; // country -> channels with a stream
    QList<const IptvChannel *> firsts; // one channel per country, in the catalogue's order (by country name)
    for (const IptvChannel &c : m_catalog->channels) {
        if (!streams.contains(c.country))
            firsts << &c;
        streams[c.country] += c.streams.isEmpty() ? 0 : 1;
    }
    for (const IptvChannel *c : firsts)
        out << QVariantMap{{"code", c->country}, {"name", c->countryName}, {"flag", c->flag}, {"count", streams.value(c->country)}};
    return out;
}

// A country's channels by category, as positions in the catalogue: biggest category first, "Other" last.
QList<IptvClient::Row> IptvClient::rowIndices(const QString &country, bool all) const
{
    QList<Row> out;
    if (!m_catalog)
        return out;
    QHash<QString, QList<int>> byCategory;
    for (int i = 0; i < m_catalog->channels.size(); ++i) {
        const IptvChannel &c = m_catalog->channels[i];
        if (c.country != country || !shown(c, all))
            continue;
        if (c.categories.isEmpty())
            byCategory[QString()] << i;
        for (const QString &cat : c.categories) // in each of its categories, as a TV guide would
            byCategory[cat] << i;
    }
    QHash<QString, QString> names;
    for (const auto &[id, name] : m_catalog->categories)
        names.insert(id, name);
    QStringList ids = byCategory.keys();
    std::sort(ids.begin(), ids.end(), [&](const QString &a, const QString &b) {
        if (a.isEmpty() != b.isEmpty())
            return b.isEmpty();
        return byCategory[a].size() != byCategory[b].size() ? byCategory[a].size() > byCategory[b].size()
                                                            : names.value(a) < names.value(b);
    });
    for (const QString &id : ids)
        out.append({id, id.isEmpty() ? tr("Other") : names.value(id, id), byCategory[id]});
    return out;
}

QVariantList IptvClient::rows(const QString &country, bool all) const
{
    QVariantList out;
    for (const Row &r : rowIndices(country, all)) {
        QVariantList channels;
        for (int i : r.channels)
            channels << tile(m_catalog->channels[i]);
        out << QVariantMap{{"id", r.id}, {"name", r.name}, {"channels", channels}};
    }
    return out;
}

IptvChannels::IptvChannels(const IptvClient *client, std::shared_ptr<const IptvCatalog> catalog, QList<int> indices, QObject *parent)
    : QAbstractListModel(parent), m_client(client), m_catalog(std::move(catalog)), m_indices(std::move(indices))
{
    for (int row = 0; row < m_indices.size(); ++row)
        m_rowsOf[m_indices[row]].append(row);
}

QHash<int, QByteArray> IptvChannels::roleNames() const
{
    return {{ChannelId, "channelId"}, {Name, "name"}, {AltName, "altName"}, {Flag, "flag"}, {CountryName, "countryName"},
            {ChannelState, "channelState"}, {TileColor, "tileColor"}};
}

QVariant IptvChannels::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= m_indices.size())
        return {};
    const IptvChannel &c = m_catalog->channels[m_indices[index.row()]];
    switch (role) {
    case ChannelId: return c.id;
    case Name: return c.name;
    case AltName: return c.altName;
    case Flag: return c.flag;
    case CountryName: return c.countryName;
    case ChannelState: return m_client->stateOf(c.id);
    case TileColor: return m_client->logoColor(c.id);
    default: return {};
    }
}

QVariantMap IptvChannels::get(int row) const
{
    if (row < 0 || row >= m_indices.size())
        return {};
    const IptvChannel &c = m_catalog->channels[m_indices[row]];
    return {{"id", c.id}, {"name", c.name}, {"altName", c.altName}, {"flag", c.flag}, {"countryName", c.countryName}};
}

void IptvChannels::channelChanged(int catalogIndex)
{
    for (int row : m_rowsOf.value(catalogIndex))
        emit dataChanged(index(row), index(row), {ChannelState, TileColor});
}

IptvChannels *IptvClient::model(QList<int> indices)
{
    auto *m = new IptvChannels(this, m_catalog, std::move(indices), this);
    m_models.removeIf([](const QPointer<IptvChannels> &p) { return p.isNull(); });
    m_models.append(m);
    return m;
}

QVariantList IptvClient::rowModels(const QString &country, bool all)
{
    for (const auto &m : std::exchange(m_rowModels, {}))
        if (m) m->deleteLater(); // after the views let go of them
    QVariantList out;
    if (!m_catalog)
        return out;
    for (const Row &r : rowIndices(country, all)) {
        IptvChannels *m = model(r.channels);
        m_rowModels.append(m);
        out << QVariantMap{{"id", r.id}, {"name", r.name}, {"channels", QVariant::fromValue<QObject *>(m)}};
    }
    return out;
}

QObject *IptvClient::findModel(const QString &text, bool all, int limit)
{
    for (const auto &m : std::exchange(m_findModels, {}))
        if (m) m->deleteLater();
    QList<int> indices;
    if (m_catalog)
        for (const QVariant &c : find(text, all, limit))
            indices.append(m_catalog->byId.value(c.toMap().value("id").toString()));
    IptvChannels *m = model(indices);
    m_findModels.append(m);
    QQmlEngine::setObjectOwnership(m, QQmlEngine::CppOwnership); // ours (deleted on the next call), not QML's to collect
    return m;
}

void IptvClient::channelChanged(int catalogIndex)
{
    for (const auto &m : std::as_const(m_models))
        if (m) m->channelChanged(catalogIndex);
}

QVariantList IptvClient::find(const QString &text, bool all, int limit) const
{
    QVariantList out;
    const QString t = text.trimmed();
    if (!m_catalog || t.isEmpty())
        return out;
    for (const IptvChannel &c : m_catalog->channels) {
        if (out.size() >= limit)
            break;
        if ((c.name.contains(t, Qt::CaseInsensitive) || c.altName.contains(t, Qt::CaseInsensitive) || c.id.contains(t, Qt::CaseInsensitive))
            && shown(c, all))
            out << tile(c);
    }
    return out;
}

QString IptvClient::stateOf(const QString &channelId) const
{
    if (!m_catalog || !m_catalog->byId.contains(channelId))
        return {};
    const IptvChannel &c = m_catalog->channels[m_catalog->byId.value(channelId)];
    return IptvCatalog::channelState(c.streams, streamStates(c));
}

int IptvClient::bestStream(const QString &channelId) const
{
    if (!m_catalog || !m_catalog->byId.contains(channelId))
        return 0;
    const IptvChannel &c = m_catalog->channels[m_catalog->byId.value(channelId)];
    return IptvCatalog::bestStream(c.streams, streamStates(c));
}

QString IptvClient::logoColor(const QString &channelId) const
{
    return m_colors.value(channelId);
}

void IptvClient::setLogoColor(const QString &channelId, const QColor &color)
{
    const QString name = color.name();
    if (m_colors.value(channelId) == name)
        return;
    m_colors.insert(channelId, name);
    if (m_catalog && m_catalog->byId.contains(channelId))
        channelChanged(m_catalog->byId.value(channelId));
    bump();
}

void IptvClient::bump()
{
    if (m_bumpQueued)
        return;
    m_bumpQueued = true;
    // At most every 200 ms: results trickle in one per event loop pass while scrolling, and every tile re-reads its
    // state on each bump.
    QTimer::singleShot(200, this, [this] {
        m_bumpQueued = false;
        ++m_revision;
        emit revisionChanged();
    });
}

QString IptvClient::logoUrl(const QString &channelId) const
{
    std::shared_ptr<const IptvCatalog> catalog;
    {
        QMutexLocker guard(&m_catalogLock); // called from Qt's image thread (ArtworkProvider)
        catalog = m_catalog;
    }
    return catalog && catalog->byId.contains(channelId) ? catalog->channels[catalog->byId.value(channelId)].logo : QString();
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
    if (!m_catalog || !m_catalog->byId.contains(channelId))
        return;
    const int index = m_catalog->byId.value(channelId);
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
            // Only to a public host: nobody clicked this (PublicHost.h). A local one is never checked: it counts as dead.
            PublicHost::check(QUrl(s.url), this, [this, s](bool ok) { ok ? startCheck(s) : checked(s.url, false); });
        }
    }
}

void IptvClient::startCheck(const IptvStream &s)
{
    QNetworkRequest request{QUrl(s.url)};
    request.setTransferTimeout(CheckTimeoutMs);
    // HTTP/1.1, as mpv asks: some stream hosts get HTTP/2 wrong, and a check must see what the player will.
    request.setAttribute(QNetworkRequest::Http2AllowedAttribute, false);
    PublicHost::guardRedirects(request);
    if (!s.referrer.isEmpty())
        request.setRawHeader("Referer", s.referrer.toUtf8().replace('\r', "").replace('\n', ""));
    if (!s.userAgent.isEmpty())
        request.setHeader(QNetworkRequest::UserAgentHeader, QString(s.userAgent).remove(QLatin1Char('\r')).remove(QLatin1Char('\n')));
    QNetworkReply *reply = m_net.get(request);
    PublicHost::guardRedirects(reply);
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

void IptvClient::checked(const QString &url, bool online)
{
    m_running.remove(url);
    m_checks.insert(url, {online, QDateTime::currentMSecsSinceEpoch()});
    if (m_channelsOfUrl.isEmpty() && m_catalog) // made once, the first time a check comes back
        for (int i = 0; i < m_catalog->channels.size(); ++i)
            for (const IptvStream &s : m_catalog->channels[i].streams)
                m_channelsOfUrl[s.url].append(i);
    for (int i : m_channelsOfUrl.value(url))
        channelChanged(i); // the tiles showing this channel, alone
    bump(); // others reading stateOf through revision (the stream menu, Favourites)
    if (!m_saveQueued) { // one write for many checks, and one at exit (constructor)
        m_saveQueued = true;
        QTimer::singleShot(30000, this, [this] { saveChecks(); });
    }
    pump();
}

void IptvClient::saveChecks(bool now)
{
    if (!m_saveQueued)
        return;
    m_saveQueued = false;
    QJsonArray out;
    const qint64 at = QDateTime::currentMSecsSinceEpoch();
    for (auto it = m_checks.cbegin(); it != m_checks.cend(); ++it)
        if (at - it->at < CheckMs) // expired ones are never read back: the file stays as small as what's current
            out.append(QJsonObject{{"url", it.key()}, {"online", it->online}, {"at", double(it->at)}});
    const auto write = [out, path = file(QStringLiteral("checks"))] {
        QSaveFile f(path);
        if (f.open(QIODevice::WriteOnly) && f.write(QJsonDocument(out).toJson(QJsonDocument::Compact)) >= 0)
            f.commit(); // syncs to disk: off the main thread, except at exit
    };
    if (now)
        write();
    else
        QThreadPool::globalInstance()->start(write);
}
