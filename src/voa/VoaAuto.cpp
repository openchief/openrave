// VOA's automation (idea.md §7e stage 4): monitored titles are searched when added and on request, every indexer's
// newest releases are read every 15 minutes, and what a title still wants (a first file, or a better one up to its
// profile's cutoff) is grabbed by itself. A download nobody seeds is dropped for the next best, and an upgrade's import
// replaces the file VOA put there before. Part of Indexers, split out to keep each file to one job.
#include "Indexers.h"

#include "Downloads.h"
#include "LibraryDb.h"
#include "MediaLinks.h"
#include "TmdbClient.h"
#include "VoaImport.h"

#include <QDir>
#include <QTime>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QQmlEngine>
#include <QSqlQuery>
#include <QUrlQuery>

namespace {
constexpr int RssMinutes = 15;
constexpr qint64 MaxAnswer = 16 * 1024 * 1024;

int stallSeconds() // how long a download may have nobody to download from before it's given up
{
#ifdef OPENRAVE_HOOKS
    if (const int test = qEnvironmentVariableIntValue("OPENRAVE_VOA_STALL_SECONDS"); test > 0) // tests
        return test;
#endif
    return 30 * 60;
}

QString kindOf(bool movie) { return movie ? QStringLiteral("movie") : QStringLiteral("tv"); }

// One spelling per file: MediaLinks and VOA's records may each have reached it another way (macOS's /var is /private/var).
QString same(const QString &path)
{
    const QString canonical = QFileInfo(path).canonicalFilePath();
    return canonical.isEmpty() ? QDir::cleanPath(path) : canonical;
}
} // namespace

bool Indexers::monitored(const QString &kind, const QString &id) const
{
    QSqlQuery q(LibraryDb::db());
    q.prepare(QStringLiteral("SELECT monitored FROM voa_monitor WHERE kind = ? AND id = ?"));
    q.addBindValue(kind);
    q.addBindValue(id);
    return q.exec() && q.next() ? q.value(0).toBool() : has(kind, id); // on the list: monitored unless turned off
}

void Indexers::setMonitored(const QString &kind, const QString &id, bool on)
{
    QSqlQuery q(LibraryDb::db());
    q.prepare(QStringLiteral("INSERT INTO voa_monitor (kind, id, profile, monitored) VALUES (?, ?, ?, ?)"
                             " ON CONFLICT (kind, id) DO UPDATE SET monitored = excluded.monitored"));
    q.addBindValue(kind);
    q.addBindValue(id);
    q.addBindValue(profileOf(kind, id));
    q.addBindValue(on ? 1 : 0);
    if (!q.exec())
        qWarning("voa: couldn't save a title's monitoring");
    emit monitorChanged();
    if (on)
        searchMissing(kind, id);
}

void Indexers::setAutomation(const QString &line)
{
    m_automation = QStringLiteral("%1: %2").arg(QTime::currentTime().toString(QStringLiteral("HH:mm")), line);
    emit automationChanged();
}

bool Indexers::blocked(const QString &release) const
{
    QSqlQuery q(LibraryDb::db());
    q.prepare(QStringLiteral("SELECT 1 FROM voa_blocklist WHERE title = ?"));
    q.addBindValue(release);
    return q.exec() && q.next();
}

void Indexers::block(const QString &release, const QString &reason)
{
    QSqlQuery q(LibraryDb::db());
    q.exec(QStringLiteral("CREATE TABLE IF NOT EXISTS voa_blocklist (title TEXT PRIMARY KEY, reason TEXT NOT NULL, added INTEGER NOT NULL)"));
    q.prepare(QStringLiteral("INSERT OR REPLACE INTO voa_blocklist (title, reason, added) VALUES (?, ?, ?)"));
    q.addBindValue(release);
    q.addBindValue(reason);
    q.addBindValue(QDateTime::currentMSecsSinceEpoch());
    q.exec();
}

// A grab on its way for this item (or a season's pack, for one of its episodes): nothing more for it until it's in.
bool Indexers::busy(const VoaAuto::Item &item) const
{
    QSqlQuery q(LibraryDb::db());
    if (!q.exec(QStringLiteral("SELECT grab FROM voa_grabs WHERE state IN ('downloading', 'importing')")))
        return false;
    while (q.next()) {
        const QVariantMap g = QJsonDocument::fromJson(q.value(0).toByteArray()).object().toVariantMap();
        if (g.value("kind") != kindOf(item.movie) || g.value("tmdbId").toInt() != item.tmdbId)
            continue;
        if (item.movie || g.value("season").toInt() != item.season)
            continue;
        if (g.value("episode").toInt() < 0 || item.episode < 0 || g.value("episode").toInt() == item.episode)
            return true;
    }
    return item.movie && [&] { // a movie: any grab for it at all
        QSqlQuery m(LibraryDb::db());
        if (!m.exec(QStringLiteral("SELECT grab FROM voa_grabs WHERE state IN ('downloading', 'importing')")))
            return false;
        while (m.next()) {
            const QVariantMap g = QJsonDocument::fromJson(m.value(0).toByteArray()).object().toVariantMap();
            if (g.value("kind") == QLatin1String("movie") && g.value("tmdbId").toInt() == item.tmdbId)
                return true;
        }
        return false;
    }();
}

// What's there now for a movie or an episode: the best of its linked files, with the quality and score VOA recorded when
// it imported one, else the quality its name gives (and a score that asks for nothing more).
std::pair<QString, int> Indexers::have(const QString &kind, int tmdbId, int season, int episode) const
{
    auto *media = qmlEngine(this) ? qmlEngine(this)->singletonInstance<MediaLinks *>("OpenRave", "MediaLinks") : nullptr;
    if (!media)
        return {};
    QHash<QString, std::pair<QString, int>> imported; // library path -> (quality, score)
    QSqlQuery q(LibraryDb::db());
    if (q.exec(QStringLiteral("SELECT grab, files FROM voa_grabs WHERE state = 'imported'")))
        while (q.next()) {
            const QVariantMap g = QJsonDocument::fromJson(q.value(0).toByteArray()).object().toVariantMap();
            for (const QString &f : q.value(1).toString().split(QLatin1Char('\n'), Qt::SkipEmptyParts))
                imported.insert(same(f), {g.value("quality").toString(), g.value("score").toInt()});
        }
    QString bestQuality;
    int bestScore = 0;
    for (const QVariant &v : media->files(kind, tmdbId)) {
        const QVariantMap f = v.toMap();
        if (f.value("missing").toBool() || (kind == QLatin1String("tv") && (f.value("season").toInt() != season || f.value("episode").toInt() != episode)))
            continue;
        const QString path = f.value("path").toString();
        std::pair<QString, int> quality = imported.value(same(path), {ReleaseParser::qualityName(ReleaseParser::parse(QFileInfo(path).fileName())), 100000});
        if (quality.first.isEmpty())
            quality.first = QStringLiteral("Unknown");
        if (VoaProfiles::qualities().indexOf(quality.first) > VoaProfiles::qualities().indexOf(bestQuality))
            bestQuality = quality.first, bestScore = quality.second;
    }
    return {bestQuality, bestScore};
}

// A series as TMDB has it, kept 12 hours: its episodes, its Absolute episode group's order (anime), its other titles, and
// whether it looks like anime. then() once it's in (or on failure, with what there was).
void Indexers::loadEpisodes(int tmdbId, std::function<void()> then)
{
    if (const auto it = m_series.constFind(tmdbId); it != m_series.cend() && QDateTime::currentMSecsSinceEpoch() - it->at < 12 * 3600 * 1000) {
        then();
        return;
    }
    auto *tmdb = qmlEngine(this) ? qmlEngine(this)->singletonInstance<TmdbClient *>("OpenRave", "TmdbClient") : nullptr;
    if (!tmdb) {
        then();
        return;
    }
    QPointer<Indexers> self(this);
    tmdb->get(QStringLiteral("tv/%1").arg(tmdbId), {{"append_to_response", "alternative_titles,episode_groups"}}, 12,
              [self, tmdb, tmdbId, then](const QVariant &data, const QString &) {
        if (!self)
            return;
        const QVariantMap show = data.toMap();
        auto series = std::make_shared<Series>();
        for (const QVariant &a : show.value("alternative_titles").toMap().value("results").toList())
            if (const QString t = a.toMap().value("title").toString().simplified().left(200); !t.isEmpty() && series->aliases.size() < 50)
                series->aliases.append(t);
        if (const QString original = show.value("original_name").toString(); !original.isEmpty())
            series->aliases.append(original);
        const bool animation = std::any_of(show.value("genres").toList().cbegin(), show.value("genres").toList().cend(),
                                           [](const QVariant &g) { return g.toMap().value("id").toInt() == 16; });
        series->animeGuess = animation && show.value("origin_country").toList().contains(QStringLiteral("JP"));
        QList<int> seasons;
        for (const QVariant &v : show.value("seasons").toList())
            if (const int n = v.toMap().value("season_number").toInt(); n > 0)
                seasons.append(n);
        QString group; // TMDB's "Absolute" episode group (type 2), if it has one
        static const QRegularExpression groupId(QStringLiteral("^[0-9a-f]{24}$"));
        for (const QVariant &g : show.value("episode_groups").toMap().value("results").toList())
            if (g.toMap().value("type").toInt() == 2 && groupId.match(g.toMap().value("id").toString()).hasMatch())
                group = g.toMap().value("id").toString();
        auto pending = std::make_shared<int>(int(seasons.size()) + (group.isEmpty() ? 0 : 1) + 1);
        auto finish = [self, tmdbId, series, pending, then] {
            if (--*pending > 0 || !self)
                return;
            series->at = QDateTime::currentMSecsSinceEpoch();
            self->m_series.insert(tmdbId, *series);
            emit self->monitorChanged(); // its anime guess is known now
            then();
        };
        for (const int n : seasons)
            tmdb->get(QStringLiteral("tv/%1/season/%2").arg(tmdbId).arg(n), {}, 12, [series, n, finish](const QVariant &season, const QString &) {
                for (const QVariant &e : season.toMap().value("episodes").toList())
                    series->episodes.append({n, e.toMap().value("episode_number").toInt(),
                                             QDate::fromString(e.toMap().value("air_date").toString(), Qt::ISODate),
                                             e.toMap().value("name").toString().simplified().left(200)});
                finish();
            });
        if (!group.isEmpty())
            tmdb->get(QStringLiteral("tv/episode_group/%1").arg(group), {}, 12, [series, finish](const QVariant &g, const QString &) {
                QList<std::tuple<int, int, int, int>> all; // group order, order in it, season, episode
                for (const QVariant &part : g.toMap().value("groups").toList())
                    for (const QVariant &e : part.toMap().value("episodes").toList())
                        all.append({part.toMap().value("order").toInt(), e.toMap().value("order").toInt(),
                                    e.toMap().value("season_number").toInt(), e.toMap().value("episode_number").toInt()});
                std::sort(all.begin(), all.end());
                for (const auto &[a, b, season, episode] : all)
                    if (season > 0)
                        series->absolute.append({season, episode});
                finish();
            });
        finish();
    });
}

VoaAuto::EpisodeMap Indexers::episodeMap(int tmdbId) const
{
    const Series s = m_series.value(tmdbId);
    return VoaAuto::episodeMap(s.episodes, s.absolute);
}

bool Indexers::isAnime(const QString &id) const
{
    QSqlQuery q(LibraryDb::db());
    q.prepare(QStringLiteral("SELECT anime FROM voa_monitor WHERE kind = 'tv' AND id = ?"));
    q.addBindValue(id);
    if (q.exec() && q.next() && !q.value(0).isNull())
        return q.value(0).toBool();
    return m_series.value(id.toInt()).animeGuess; // not set: TMDB's guess
}

void Indexers::setAnime(const QString &id, bool on)
{
    QSqlQuery q(LibraryDb::db());
    q.prepare(QStringLiteral("INSERT INTO voa_monitor (kind, id, profile, anime) VALUES ('tv', ?, ?, ?)"
                             " ON CONFLICT (kind, id) DO UPDATE SET anime = excluded.anime"));
    q.addBindValue(id);
    q.addBindValue(profileOf(QStringLiteral("tv"), id));
    q.addBindValue(on ? 1 : 0);
    if (!q.exec())
        qWarning("voa: couldn't save a series' type");
    emit monitorChanged();
}

QString Indexers::otherNames(const QString &kind, const QString &id) const
{
    QSqlQuery q(LibraryDb::db());
    q.prepare(QStringLiteral("SELECT names FROM voa_monitor WHERE kind = ? AND id = ?"));
    q.addBindValue(kind);
    q.addBindValue(id);
    return q.exec() && q.next() ? q.value(0).toString() : QString();
}

void Indexers::setOtherNames(const QString &kind, const QString &id, const QString &names)
{
    QStringList kept;
    for (const QString &n : names.split(QLatin1Char('\n'), Qt::SkipEmptyParts))
        if (const QString t = n.simplified().left(200); !t.isEmpty() && kept.size() < 20)
            kept.append(t);
    QSqlQuery q(LibraryDb::db());
    q.prepare(QStringLiteral("INSERT INTO voa_monitor (kind, id, profile, names) VALUES (?, ?, ?, ?)"
                             " ON CONFLICT (kind, id) DO UPDATE SET names = excluded.names"));
    q.addBindValue(kind);
    q.addBindValue(id);
    q.addBindValue(profileOf(kind, id));
    q.addBindValue(kept.join(QLatin1Char('\n')));
    if (!q.exec())
        qWarning("voa: couldn't save a title's other names");
    emit monitorChanged();
}

void Indexers::prepareSeries(const QString &id)
{
    loadEpisodes(id.toInt(), [] {});
}

// An anime episode's straight-through number and the series' other names, for searching it as anime indexers name it.
Indexers::Wanted Indexers::withSeries(Wanted w) const
{
    if (w.movie)
        return w;
    const Series s = m_series.value(w.tmdbId);
    for (const QString &a : otherNames(QStringLiteral("tv"), QString::number(w.tmdbId)).split(QLatin1Char('\n'), Qt::SkipEmptyParts) + s.aliases)
        if (!w.aliases.contains(a))
            w.aliases.append(a);
    w.anime = isAnime(QString::number(w.tmdbId));
    if (w.anime && w.episode >= 0) {
        const VoaAuto::EpisodeMap m = VoaAuto::episodeMap(s.episodes, s.absolute);
        for (auto it = m.absolute.cbegin(); it != m.absolute.cend(); ++it)
            if (it.value() == std::pair<int, int>{w.season, w.episode})
                w.absolute = it.key();
    }
    return w;
}

// What the monitored titles (or just this one) still want: each movie without a good enough file; each aired episode
// of a series without one, and a whole season's pack where none of its aired episodes is there.
QList<VoaAuto::Item> Indexers::wantedItems(const QString &kind, const QString &id)
{
    QList<VoaAuto::Item> out;
    const QDate today = QDate::currentDate();
    for (const QVariant &v : std::as_const(m_titles)) {
        const QVariantMap t = v.toMap();
        const QString k = t.value("kind").toString(), tid = t.value("id").toString();
        if ((!kind.isEmpty() && (k != kind || tid != id)) || !monitored(k, tid))
            continue;
        const VoaProfiles::Profile *profile = m_profiles.profile(profileOf(k, tid));
        if (!profile)
            continue;
        const QString title = (t.value("title").toString().isEmpty() ? t.value("name") : t.value("title")).toString();
        const int year = (t.value("release_date").toString().isEmpty() ? t.value("first_air_date") : t.value("release_date")).toString().left(4).toInt();
        if (k == QLatin1String("movie")) {
            const auto [quality, score] = have(k, tid.toInt(), -1, -1);
            if (VoaProfiles::wantsMore(*profile, quality, score))
                out.append({true, tid.toInt(), year, -1, -1, title, quality, score, otherNames(k, tid).split(QLatin1Char('\n'), Qt::SkipEmptyParts)});
            continue;
        }
        QHash<int, std::pair<int, int>> seasons; // season -> (aired episodes, of them missing)
        const QStringList aliases = otherNames(k, tid).split(QLatin1Char('\n'), Qt::SkipEmptyParts) + m_series.value(tid.toInt()).aliases;
        for (const VoaAuto::Episode &e : m_series.value(tid.toInt()).episodes) {
            if (!e.aired.isValid() || e.aired > today)
                continue;
            const auto [quality, score] = have(k, tid.toInt(), e.season, e.episode);
            ++seasons[e.season].first;
            if (quality.isEmpty())
                ++seasons[e.season].second;
            if (VoaProfiles::wantsMore(*profile, quality, score))
                out.append({false, tid.toInt(), year, e.season, e.episode, title, quality, score, aliases});
        }
        for (auto it = seasons.cbegin(); it != seasons.cend(); ++it)
            if (it->first > 0 && it->first == it->second)
                out.append({false, tid.toInt(), year, it.key(), -1, title, {}, 0, aliases});
    }
    return out;
}

// From what was found, grab the best release for each wanted item that isn't already on its way. Returns how many.
int Indexers::decide(const Found &found, const QList<VoaAuto::Item> &items, bool rss)
{
    QList<ReleaseParser::Parsed> parsed;
    for (const auto &[r, indexer] : found)
        parsed.append(ReleaseParser::parse(r.title));
    int grabbed = 0;
    // Season packs first: one pack does a whole season's episodes.
    QList<VoaAuto::Item> ordered = items;
    std::stable_sort(ordered.begin(), ordered.end(), [](const VoaAuto::Item &a, const VoaAuto::Item &b) { return (a.episode < 0) > (b.episode < 0); });
    for (const VoaAuto::Item &item : std::as_const(ordered)) {
        if (busy(item))
            continue;
        const VoaProfiles::Profile *profile = m_profiles.profile(profileOf(kindOf(item.movie), QString::number(item.tmdbId)));
        if (!profile)
            continue;
        QList<VoaAuto::Candidate> candidates;
        const VoaAuto::EpisodeMap map = item.movie ? VoaAuto::EpisodeMap() : episodeMap(item.tmdbId);
        for (int i = 0; i < found.size(); ++i) {
            const TorznabData::Release &r = found[i].first;
            ReleaseParser::Parsed placed = parsed[i];
            VoaAuto::resolve(placed, map); // anime numbered straight through, daily shows by date
            if (r.nzb || !VoaAuto::isFor(placed, item, rss) || blocked(r.title)) // Usenet: stage 5
                continue;
            candidates.append({i, VoaProfiles::judge(*profile, m_profiles.formats, placed, r.title, r.seeders), r.seeders, placed.proper});
        }
        const int pick = VoaAuto::best(candidates, *profile, item);
        if (pick < 0)
            continue;
        Wanted w;
        w.movie = item.movie;
        w.tmdbId = item.tmdbId;
        w.title = item.title;
        w.year = item.year;
        w.season = item.season;
        w.episode = item.episode;
        QVariantMap names; // the season's episode titles, for the import's file names (as the page sends them)
        for (const VoaAuto::Episode &e : m_series.value(item.tmdbId).episodes)
            if (e.season == item.season && !e.name.isEmpty())
                names.insert(QString::number(e.episode), e.name);
        if (grabRelease(found[pick].first, w, {{"year", item.year}, {"episodeNames", names}}).isEmpty())
            ++grabbed;
    }
    return grabbed;
}

// A search for automation: every indexer, as the page's search asks them, but with its own results.
void Indexers::runSearch(const Wanted &w, std::function<void(const Found &)> done)
{
    auto found = std::make_shared<Found>();
    const Wanted full = withSeries(w);
    QList<std::pair<QUrl, QString>> urls;
    for (const Indexer &i : std::as_const(m_indexers))
        for (const QUrl &url : searchUrls(i, full))
            urls.append({url, i.name});
    auto pending = std::make_shared<int>(int(urls.size()));
    if (urls.isEmpty()) {
        done({});
        return;
    }
    QPointer<Indexers> self(this);
    for (const auto &[url, indexerName] : std::as_const(urls)) {
        const QString name = indexerName;
        QNetworkReply *reply = get(url, false);
        connect(reply, &QNetworkReply::finished, this, [self, reply, found, pending, done, name] {
            reply->deleteLater();
            for (const TorznabData::Release &r : TorznabData::parseResults(reply->read(MaxAnswer)).items)
                found->append({r, name});
            if (--*pending == 0 && self)
                done(*found);
        });
    }
}

void Indexers::searchMissing(const QString &kind, const QString &id)
{
    if (!configured() || !monitored(kind, id))
        return;
    QPointer<Indexers> self(this);
    auto go = [self, kind, id] {
        if (!self)
            return;
        const QList<VoaAuto::Item> items = self->wantedItems(kind, id);
        // A movie in one search; a series by season (its pack, or its episodes), as Sonarr does.
        QHash<int, QList<VoaAuto::Item>> bySeason;
        for (const VoaAuto::Item &item : items)
            bySeason[item.movie ? -1 : item.season].append(item);
        for (auto it = bySeason.cbegin(); it != bySeason.cend(); ++it) {
            const VoaAuto::Item &first = it->first();
            Wanted w;
            w.movie = first.movie;
            w.tmdbId = first.tmdbId;
            w.title = first.title;
            w.year = first.year;
            w.season = first.movie ? -1 : it.key();
            w.episode = -1;
            self->runSearch(w, [self, list = it.value(), title = first.title](const Found &found) {
                if (self)
                    self->setAutomation(tr("searched for %1: grabbed %2").arg(title).arg(self->decide(found, list, false)));
            });
        }
        if (items.isEmpty())
            self->setAutomation(tr("nothing missing"));
    };
    if (kind == QLatin1String("tv"))
        loadEpisodes(id.toInt(), go);
    else
        go();
}

void Indexers::rssSync()
{
    if (!m_rss.isActive()) { // from now on every 15 minutes
        connect(&m_rss, &QTimer::timeout, this, &Indexers::rssSync, Qt::UniqueConnection);
        m_rss.start(RssMinutes * 60 * 1000);
    }
    if (!configured() || m_indexers.isEmpty())
        return;
    // Every monitored series' episodes first, so its wanted list is whole.
    auto left = std::make_shared<int>(1);
    QPointer<Indexers> self(this);
    auto feeds = [self] {
        if (!self)
            return;
        const QList<VoaAuto::Item> items = self->wantedItems();
        if (items.isEmpty())
            return self->setAutomation(tr("RSS: nothing wanted"));
        auto found = std::make_shared<Found>();
        auto pending = std::make_shared<int>(int(self->m_indexers.size()));
        for (const Indexer &i : std::as_const(self->m_indexers)) {
            QUrl url = self->m_base.resolved(QUrl(QString::number(i.id) + QStringLiteral("/api")));
            url.setQuery(QUrlQuery{{"t", "search"}, {"cat", "2000,5000"}, {"limit", "100"}, {"apikey", self->m_key}}); // the newest
            QNetworkReply *reply = self->get(url, false);
            connect(reply, &QNetworkReply::finished, self, [self, reply, found, pending, items, name = i.name] {
                reply->deleteLater();
                for (const TorznabData::Release &r : TorznabData::parseResults(reply->read(MaxAnswer)).items)
                    found->append({r, name});
                if (--*pending == 0 && self)
                    self->setAutomation(tr("RSS: %1 new releases, grabbed %2").arg(found->size()).arg(self->decide(*found, items, true)));
            });
        }
    };
    for (const QVariant &v : std::as_const(m_titles))
        if (v.toMap().value("kind") == QLatin1String("tv") && monitored("tv", v.toMap().value("id").toString())) {
            ++*left;
            loadEpisodes(v.toMap().value("id").toInt(), [left, feeds] { if (--*left == 0) feeds(); });
        }
    if (--*left == 0)
        feeds();
}

// A download with nobody to download from (no seeds, no peers) for too long: given up, its release blocked, and the next
// best looked for.
void Indexers::checkStalled(const QVariantList &torrents)
{
    QSqlQuery q(LibraryDb::db());
    if (!q.exec(QStringLiteral("SELECT id, ids, grab FROM voa_grabs WHERE state = 'downloading'")))
        return;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    QList<std::tuple<qint64, QString, QVariantMap>> stalled;
    while (q.next()) {
        const qint64 grabId = q.value(0).toLongLong();
        const QStringList ids = q.value(1).toString().split(QLatin1Char(','));
        for (const QVariant &v : torrents) {
            const QVariantMap t = v.toMap();
            if (!ids.contains(t.value("id").toString()))
                continue;
            if (t.value("progress").toDouble() >= 1 || t.value("seeds").toInt() > 0 || t.value("peers").toInt() > 0
                || t.value("state") == QLatin1String("paused")) {
                m_stalledSince.remove(grabId);
            } else if (!m_stalledSince.contains(grabId)) {
                m_stalledSince.insert(grabId, now);
            } else if (now - m_stalledSince.value(grabId) > qint64(stallSeconds()) * 1000) {
                stalled.append({grabId, t.value("id").toString(), QJsonDocument::fromJson(q.value(2).toByteArray()).object().toVariantMap()});
            }
        }
    }
    auto *downloads = qmlEngine(this) ? qmlEngine(this)->singletonInstance<Downloads *>("OpenRave", "Downloads") : nullptr;
    for (const auto &[grabId, torrent, grab] : stalled) {
        m_stalledSince.remove(grabId);
        if (downloads)
            downloads->remove(torrent, true);
        block(grab.value("release").toString(), QStringLiteral("no peers"));
        setGrabState(grabId, QStringLiteral("failed"), tr("Nobody to download from for %1 minutes: dropped for the next best.").arg(qMax(1, stallSeconds() / 60)));
        if (monitored(grab.value("kind").toString(), grab.value("tmdbId").toString()))
            searchMissing(grab.value("kind").toString(), grab.value("tmdbId").toString());
    }
}

// After an upgrade is in: the file VOA put there before for the same movie or episodes goes (one the user put there,
// or linked from their own library, is never touched).
void Indexers::replaceOld(const QVariantMap &grab, const QStringList &newFiles)
{
    auto *media = qmlEngine(this) ? qmlEngine(this)->singletonInstance<MediaLinks *>("OpenRave", "MediaLinks") : nullptr;
    if (!media || newFiles.isEmpty())
        return;
    const QString kind = grab.value("kind").toString();
    const int tmdbId = grab.value("tmdbId").toInt();
    QSet<QString> ours; // files VOA imported before
    QSqlQuery q(LibraryDb::db());
    if (q.exec(QStringLiteral("SELECT files FROM voa_grabs WHERE state = 'imported'")))
        while (q.next())
            for (const QString &f : q.value(0).toString().split(QLatin1Char('\n'), Qt::SkipEmptyParts))
                ours.insert(same(f));
    QSet<QString> fresh;
    for (const QString &f : newFiles)
        fresh.insert(same(f));
    QSet<std::pair<int, int>> replaced; // the episodes the new files are for
    for (const QVariant &v : media->files(kind, tmdbId)) {
        const QVariantMap f = v.toMap();
        if (fresh.contains(same(f.value("path").toString())))
            replaced.insert({f.value("season").toInt(), f.value("episode").toInt()});
    }
    for (const QVariant &v : media->files(kind, tmdbId)) {
        const QVariantMap f = v.toMap();
        const QString path = f.value("path").toString();
        if (fresh.contains(same(path)) || !ours.contains(same(path)))
            continue;
        if (kind == QLatin1String("tv") && !replaced.contains({f.value("season").toInt(), f.value("episode").toInt()}))
            continue;
        media->unlink(f.value("id").toInt());
        QFile::remove(path);
        const QString stem = path.left(path.size() - VoaImport::extension(path).size());
        for (const QString &sub : QDir(QFileInfo(path).absolutePath()).entryList({QFileInfo(stem).fileName() + QStringLiteral(".*")}, QDir::Files))
            if (VoaImport::isSubtitle(sub))
                QFile::remove(QFileInfo(path).absoluteDir().filePath(sub));
    }
}
