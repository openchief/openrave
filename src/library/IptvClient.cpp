#include "IptvClient.h"
#include "AppHome.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLocale>
#include <QNetworkReply>
#include <QQmlEngine>
#include <QSaveFile>
#include <QThread>

namespace {

const QStringList Files{QStringLiteral("channels"), QStringLiteral("streams"), QStringLiteral("logos"),
                        QStringLiteral("countries"), QStringLiteral("categories"), QStringLiteral("blocklist")};
constexpr qint64 FreshSecs = 24 * 60 * 60; // iptv-org rebuilds its data about once a day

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
            if (!m_collapsed.contains(c.country))
                m_rows.append({i, c.country, 0, i});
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
    default: return {};
    }
}

QHash<int, QByteArray> IptvClient::roleNames() const
{
    return {{Kind, "kind"}, {Id, "channelId"}, {Name, "name"}, {AltName, "altName"}, {Country, "country"},
            {CountryName, "countryName"}, {Flag, "flag"}, {Feeds, "feeds"}, {HasStreams, "hasStreams"},
            {Collapsed, "collapsed"}, {Count, "count"}};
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
    for (const IptvStream &s : m_catalog->channels[m_byId.value(channelId)].streams)
        out << QVariantMap{{"title", s.title}, {"url", s.url}, {"referrer", s.referrer}, {"userAgent", s.userAgent},
                           {"quality", s.quality}, {"labels", s.labels}};
    return out;
}

QString IptvClient::logoUrl(const QString &channelId) const
{
    return m_catalog && m_byId.contains(channelId) ? m_catalog->channels[m_byId.value(channelId)].logo : QString();
}
