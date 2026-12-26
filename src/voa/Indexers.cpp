#include "Indexers.h"

#include "AppHome.h"
#include "Downloads.h"
#include "FavoritesData.h"
#include "LibraryDb.h"
#include "ReleaseParser.h"

#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QQmlEngine>
#include <QSettings>
#include <QSqlQuery>
#include <QUrlQuery>

namespace {
constexpr int Timeout = 90000; // an indexer behind FlareSolverr can take most of a minute
constexpr qint64 MaxAnswer = 16 * 1024 * 1024;

QString keyOf(const TorznabData::Release &r)
{
    if (!r.infoHash.isEmpty())
        return r.infoHash; // the same torrent from two indexers is one result
    return QString::fromLatin1(QCryptographicHash::hash((r.guid + r.link + r.title).toUtf8(), QCryptographicHash::Sha1).toHex());
}
} // namespace

Indexers::Indexers(QObject *parent)
    : QObject(parent)
{
    QSettings s(AppHome::configFile(), QSettings::IniFormat);
    m_base = QUrl(s.value("voa/prowlarrUrl").toString());
    m_key = s.value("voa/prowlarrKey").toString();
    if (configured())
        QMetaObject::invokeMethod(this, &Indexers::refresh, Qt::QueuedConnection);
    QSqlQuery q(LibraryDb::db());
    q.exec(QStringLiteral("CREATE TABLE IF NOT EXISTS voa_titles (kind TEXT NOT NULL, id TEXT NOT NULL, added INTEGER NOT NULL,"
                          " info TEXT NOT NULL, PRIMARY KEY (kind, id))"));
    if (q.exec(QStringLiteral("SELECT info FROM voa_titles ORDER BY added DESC")))
        while (q.next()) // read back through FavoritesData, checked as when it was saved
            for (const QVariant &e : FavoritesData::read(q.value(0).toByteArray()))
                if (e.toMap().value("kind") != QLatin1String("channel"))
                    m_titles.append(e);
}

bool Indexers::has(const QString &kind, const QString &id) const
{
    return std::any_of(m_titles.cbegin(), m_titles.cend(), [&](const QVariant &v) {
        return v.toMap().value("kind") == kind && v.toMap().value("id") == id;
    });
}

void Indexers::add(const QString &kind, const QString &id, const QVariantMap &info)
{
    if (kind == QLatin1String("channel") || has(kind, id))
        return;
    const QVariantMap e = FavoritesData::entry(kind, id, info, QDateTime::currentMSecsSinceEpoch());
    if (e.isEmpty())
        return;
    QSqlQuery q(LibraryDb::db());
    q.prepare(QStringLiteral("INSERT OR REPLACE INTO voa_titles (kind, id, added, info) VALUES (?, ?, ?, ?)"));
    q.addBindValue(kind);
    q.addBindValue(id);
    q.addBindValue(e.value("added"));
    q.addBindValue(QString::fromUtf8(FavoritesData::write({e})));
    if (!q.exec())
        qWarning("voa: couldn't save");
    m_titles.prepend(e);
    emit titlesChanged();
}

void Indexers::remove(const QString &kind, const QString &id)
{
    QSqlQuery q(LibraryDb::db());
    q.prepare(QStringLiteral("DELETE FROM voa_titles WHERE kind = ? AND id = ?"));
    q.addBindValue(kind);
    q.addBindValue(id);
    if (!q.exec())
        qWarning("voa: couldn't save");
    m_titles.removeIf([&](const QVariant &v) { return v.toMap().value("kind") == kind && v.toMap().value("id") == id; });
    emit titlesChanged();
}

QVariantList Indexers::list() const
{
    QVariantList out;
    for (const Indexer &i : m_indexers)
        out.append(QVariantMap{{"id", i.id}, {"name", i.name}, {"protocol", i.protocol},
                               {"search", !i.capsKnown ? QStringLiteral("…") : i.caps.error.isEmpty()
                                              ? (QStringList{i.caps.movie.join(','), i.caps.tv.join(',')}.join(QStringLiteral(" / ")))
                                              : i.caps.error}});
    return out;
}

QString Indexers::setup(const QString &url, const QString &key)
{
    QUrl base = QUrl::fromUserInput(url.trimmed());
    if (!(base.scheme() == "http" || base.scheme() == "https") || base.host().isEmpty())
        return tr("Enter Prowlarr's address, like http://localhost:9696.");
    static const QRegularExpression keyShape(QStringLiteral("^[A-Za-z0-9]{16,128}$"));
    const QString k = key.trimmed();
    if (!k.isEmpty() && !keyShape.match(k).hasMatch()) // also keeps line breaks out of the header it goes in
        return tr("That isn't a Prowlarr API key: copy it from Prowlarr's Settings → General.");
    if (k.isEmpty() && m_key.isEmpty())
        return tr("Paste Prowlarr's API key, from its Settings → General.");
    if (!base.path().endsWith(QLatin1Char('/')))
        base.setPath(base.path() + QLatin1Char('/'));
    m_base = base;
    if (!k.isEmpty())
        m_key = k;
    QSettings s(AppHome::configFile(), QSettings::IniFormat);
    s.setValue("voa/prowlarrUrl", m_base.toString());
    s.setValue("voa/prowlarrKey", m_key); // like the TMDB key: config.ini is owner-only (AppHome)
    emit setupChanged();
    refresh();
    return {};
}

QNetworkReply *Indexers::get(const QUrl &url, bool apiKeyHeader)
{
    QNetworkRequest request(url);
    request.setTransferTimeout(Timeout);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    if (apiKeyHeader)
        request.setRawHeader("X-Api-Key", m_key.toLatin1());
    return m_net.get(request);
}

void Indexers::refresh()
{
    if (!configured())
        return;
    QNetworkReply *reply = get(m_base.resolved(QUrl(QStringLiteral("api/v1/indexer"))), true);
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 401)
            m_problem = tr("Prowlarr didn't accept the API key.");
        else if (reply->error() != QNetworkReply::NoError || status != 200)
            m_problem = tr("Can't reach Prowlarr at %1: %2").arg(m_base.toDisplayString(), reply->errorString());
        else
            m_problem.clear();
        if (!m_problem.isEmpty()) {
            emit listChanged();
            return;
        }
        m_indexers.clear();
        for (const QJsonValue &v : QJsonDocument::fromJson(reply->read(MaxAnswer)).array()) {
            const QJsonObject o = v.toObject();
            const int id = o.value("id").toInt();
            const QString protocol = o.value("protocol").toString();
            if (id <= 0 || !o.value("enable").toBool() || !(protocol == "torrent" || protocol == "usenet"))
                continue;
            m_indexers.append({id, TorznabData::capped(o.value("name").toString()), protocol, {}, false});
        }
        if (m_indexers.isEmpty())
            m_problem = tr("Prowlarr has no indexers turned on. Add some in Prowlarr first.");
        emit listChanged();
        for (const Indexer &i : std::as_const(m_indexers)) { // what each takes, for searchUrl
            QUrl url = m_base.resolved(QUrl(QString::number(i.id) + QStringLiteral("/api")));
            url.setQuery(QUrlQuery{{"t", "caps"}, {"apikey", m_key}});
            QNetworkReply *caps = get(url, false);
            connect(caps, &QNetworkReply::finished, this, [this, caps, id = i.id] {
                caps->deleteLater();
                for (Indexer &i : m_indexers)
                    if (i.id == id) {
                        i.caps = TorznabData::parseCaps(caps->read(MaxAnswer));
                        if (caps->error() != QNetworkReply::NoError && i.caps.error.isEmpty())
                            i.caps.error = caps->errorString();
                        i.capsKnown = true;
                    }
                emit listChanged();
            });
        }
    });
}

namespace {
QStringList cleanAliases(const QStringList &aliases)
{
    QStringList out;
    for (const QString &a : aliases)
        if (const QString t = a.simplified().left(TorznabData::MaxText); !t.isEmpty() && !out.contains(t) && out.size() < 50)
            out.append(t);
    return out;
}
} // namespace

void Indexers::searchMovie(int tmdbId, const QString &imdbId, const QString &title, int year, const QStringList &aliases)
{
    Wanted w;
    w.movie = true;
    w.tmdbId = tmdbId;
    static const QRegularExpression imdb(QStringLiteral("^tt\\d{5,10}$"));
    w.imdbId = imdb.match(imdbId).hasMatch() ? imdbId : QString();
    w.title = title.simplified().left(TorznabData::MaxText);
    w.year = year;
    w.aliases = cleanAliases(aliases);
    start(w);
}

void Indexers::searchEpisode(int tmdbId, int tvdbId, const QString &title, int season, int episode, const QStringList &aliases)
{
    Wanted w;
    w.movie = false;
    w.tmdbId = tmdbId;
    w.tvdbId = tvdbId;
    w.title = title.simplified().left(TorznabData::MaxText);
    w.season = qMax(0, season);
    w.episode = episode;
    w.aliases = cleanAliases(aliases);
    start(w);
}

QUrl Indexers::searchUrl(const Indexer &i, const Wanted &w) const
{
    QUrlQuery q;
    const QString year = w.year > 0 ? QStringLiteral(" %1").arg(w.year) : QString();
    const QString episodeText = w.episode >= 0 ? QStringLiteral(" S%1E%2").arg(w.season, 2, 10, QLatin1Char('0')).arg(w.episode, 2, 10, QLatin1Char('0'))
                                               : QStringLiteral(" S%1").arg(w.season, 2, 10, QLatin1Char('0'));
    if (w.movie) {
        q.addQueryItem("cat", "2000");
        const QStringList &p = i.caps.movie;
        if (p.contains("tmdbid") && w.tmdbId > 0)
            q.addQueryItem("t", "movie"), q.addQueryItem("tmdbid", QString::number(w.tmdbId));
        else if (p.contains("imdbid") && !w.imdbId.isEmpty())
            q.addQueryItem("t", "movie"), q.addQueryItem("imdbid", w.imdbId);
        else if (p.contains("q"))
            q.addQueryItem("t", "movie"), q.addQueryItem("q", w.title + year);
        else
            q.addQueryItem("t", "search"), q.addQueryItem("q", w.title + year);
    } else {
        q.addQueryItem("cat", "5000");
        const QStringList &p = i.caps.tv;
        if (!p.isEmpty() && p.contains("season")) {
            q.addQueryItem("t", "tvsearch");
            if (p.contains("tmdbid") && w.tmdbId > 0)
                q.addQueryItem("tmdbid", QString::number(w.tmdbId));
            else if (p.contains("tvdbid") && w.tvdbId > 0)
                q.addQueryItem("tvdbid", QString::number(w.tvdbId));
            else
                q.addQueryItem("q", w.title);
            q.addQueryItem("season", QString::number(w.season));
            if (w.episode >= 0 && p.contains("ep"))
                q.addQueryItem("ep", QString::number(w.episode));
        } else {
            q.addQueryItem("t", "search"), q.addQueryItem("q", w.title + episodeText);
        }
    }
    q.addQueryItem("limit", "100");
    q.addQueryItem("apikey", m_key);
    QUrl url = m_base.resolved(QUrl(QString::number(i.id) + QStringLiteral("/api")));
    url.setQuery(q);
    return url;
}

void Indexers::start(const Wanted &wanted)
{
    cancel();
    m_wanted = wanted;
    const int generation = ++m_generation;
    m_releases.clear();
    m_results.clear();
    m_failures.clear();
    m_pending = 0;
    for (const Indexer &i : std::as_const(m_indexers)) {
        QNetworkReply *reply = get(searchUrl(i, wanted), false);
        m_inFlight.append(reply);
        ++m_pending;
        connect(reply, &QNetworkReply::finished, this, [this, reply, generation, i] {
            reply->deleteLater();
            if (generation != m_generation)
                return; // an older search's answer
            --m_pending;
            const QByteArray xml = reply->read(MaxAnswer);
            if (reply->error() != QNetworkReply::NoError && xml.isEmpty())
                m_failures.append(QStringLiteral("%1: %2").arg(i.name, reply->errorString()));
            else
                take(i, xml);
            rank();
        });
    }
    emit resultsChanged();
}

void Indexers::cancel()
{
    ++m_generation;
    for (const QPointer<QNetworkReply> &r : std::as_const(m_inFlight))
        if (r)
            r->abort();
    m_inFlight.clear();
    if (m_pending != 0) {
        m_pending = 0;
        emit resultsChanged();
    }
}

void Indexers::take(const Indexer &indexer, const QByteArray &xml)
{
    const TorznabData::Results results = TorznabData::parseResults(xml);
    if (!results.error.isEmpty()) {
        m_failures.append(QStringLiteral("%1: %2").arg(indexer.name, results.error));
        return;
    }
    for (const TorznabData::Release &r : results.items) {
        TorznabData::Release release = r;
        release.nzb = release.nzb || indexer.protocol == QLatin1String("usenet");
        const QString key = keyOf(release);
        const auto it = m_releases.constFind(key);
        if (it == m_releases.cend() || release.seeders > it->first.seeders) // the better-seeded copy of a duplicate
            m_releases.insert(key, {release, indexer.name});
    }
}

void Indexers::rank()
{
    struct Row { QVariantMap map; bool matches; bool seeded; int quality; int proper; int seeders; qint64 size; };
    QList<Row> rows;
    const QDateTime now = QDateTime::currentDateTimeUtc();
    for (auto it = m_releases.cbegin(); it != m_releases.cend(); ++it) {
        const TorznabData::Release &r = it->first;
        const ReleaseParser::Parsed p = ReleaseParser::parse(r.title);
        auto mismatch = [&](const QString &title) {
            return m_wanted.movie ? ReleaseParser::movieMismatch(p, title, m_wanted.year)
                                  : ReleaseParser::episodeMismatch(p, title, m_wanted.season, m_wanted.episode);
        };
        QString why = mismatch(m_wanted.title);
        for (const QString &alias : m_wanted.aliases) // its other names count too ("Dune: Part One")
            if (!why.isEmpty() && why.startsWith(QStringLiteral("Another title")) && mismatch(alias).isEmpty())
                why.clear();
        QVariantList seasons, episodes;
        for (int s : p.seasons)
            seasons.append(s);
        for (int e : p.episodes)
            episodes.append(e);
        rows.append({QVariantMap{
                         {"key", it.key()}, {"title", r.title}, {"indexer", it->second},
                         {"protocol", r.nzb ? QStringLiteral("usenet") : QStringLiteral("torrent")}, {"size", r.size},
                         {"seeders", r.seeders}, {"peers", r.peers},
                         {"age", r.published.isValid() ? r.published.daysTo(now) : -1},
                         {"quality", ReleaseParser::qualityName(p)}, {"resolution", p.resolution}, {"source", p.source},
                         {"codec", p.codec}, {"group", p.group}, {"proper", p.proper}, {"seasons", seasons},
                         {"episodes", episodes}, {"fullSeason", p.fullSeason}, {"matches", why.isEmpty()}, {"why", why}},
                     why.isEmpty(), r.nzb || r.seeders != 0, ReleaseParser::qualityRank(p), p.proper, r.seeders, r.size});
    }
    std::sort(rows.begin(), rows.end(), [](const Row &a, const Row &b) {
        if (a.matches != b.matches)
            return a.matches;
        if (a.seeded != b.seeded) // a torrent nobody seeds can't be downloaded
            return a.seeded;
        if (a.quality != b.quality)
            return a.quality > b.quality;
        if (a.proper != b.proper)
            return a.proper > b.proper;
        if (a.seeders != b.seeders)
            return a.seeders > b.seeders;
        return a.size > b.size;
    });
    m_results.clear();
    for (const Row &row : std::as_const(rows))
        m_results.append(row.map);
    emit resultsChanged();
}

QString Indexers::grab(const QString &key)
{
    const auto it = m_releases.constFind(key);
    if (it == m_releases.cend())
        return tr("That result is gone: search again.");
    const TorznabData::Release r = it->first;
    if (r.nzb)
        return tr("Usenet downloads come in a later version: pick a torrent for now.");
    if (const QString magnet = TorznabData::magnetFor(r); !magnet.isEmpty()) {
        sendToClient(r.title, magnet, {});
        return {};
    }
    const QUrl url = TorznabData::downloadUrl(m_base, r.link);
    if (!url.isValid())
        return tr("This result has no link OpenRave can use.");
    QNetworkReply *reply = get(url, false);
    connect(reply, &QNetworkReply::finished, this, [this, reply, title = r.title] {
        reply->deleteLater();
        const QString location = reply->header(QNetworkRequest::LocationHeader).toUrl().toString(QUrl::FullyEncoded);
        const QByteArray body = reply->read(DownloadsData::MaxTorrentFile + 1);
        if (DownloadsData::isMagnet(location)) // Prowlarr sends a magnet as a redirect
            sendToClient(title, location, {});
        else if (reply->error() == QNetworkReply::NoError && body.startsWith('d') && body.size() <= DownloadsData::MaxTorrentFile)
            sendToClient(title, {}, body);
        else
            emit grabbed(title, tr("Prowlarr couldn't get this torrent: %1").arg(reply->error() != QNetworkReply::NoError
                                                                                ? reply->errorString() : tr("not a torrent")));
    });
    return {};
}

void Indexers::sendToClient(const QString &title, const QString &magnet, const QByteArray &torrent)
{
    auto *downloads = qmlEngine(this) ? qmlEngine(this)->singletonInstance<Downloads *>("OpenRave", "Downloads") : nullptr;
    if (!downloads) {
        emit grabbed(title, tr("The download client isn't there."));
        return;
    }
    emit grabbed(title, magnet.isEmpty() ? downloads->addTorrentData(torrent) : downloads->add(magnet));
}
