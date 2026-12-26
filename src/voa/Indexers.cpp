#include "Indexers.h"

#include "AppHome.h"
#include "Downloads.h"
#include "FavoritesData.h"
#include "LibraryDb.h"
#include "MediaLinks.h"
#include "VoaImport.h"
#include "ReleaseParser.h"

#include <QCryptographicHash>
#include <QDirIterator>
#include <QThreadPool>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QQmlEngine>
#include <QSaveFile>
#include <QSettings>
#include <QSqlError>
#include <QSqlQuery>
#include <QUrlQuery>
#ifdef Q_OS_WIN
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace {
constexpr int Timeout = 90000; // an indexer behind FlareSolverr can take most of a minute
constexpr qint64 MaxAnswer = 16 * 1024 * 1024;

constexpr int MaxFiles = 5000; // a download's files, or a library folder's: a scan stops here

// A file into the library: a hardlink where the disk allows (no extra space, and the torrent keeps seeding), else a
// copy. One already there with the same size counts as done. "" when it's in place, else why not.
QString place(const QString &from, const QString &to)
{
    const QFileInfo target(to);
    if (target.exists())
        return target.size() == QFileInfo(from).size() ? QString() : QStringLiteral("%1 is already there, another file").arg(to);
    if (!QDir().mkpath(target.absolutePath()))
        return QStringLiteral("can't make the folder %1").arg(target.absolutePath());
#ifdef Q_OS_WIN
    if (CreateHardLinkW(reinterpret_cast<const wchar_t *>(QDir::toNativeSeparators(to).utf16()),
                        reinterpret_cast<const wchar_t *>(QDir::toNativeSeparators(from).utf16()), nullptr))
        return {};
#else
    if (::link(QFile::encodeName(from).constData(), QFile::encodeName(to).constData()) == 0)
        return {};
#endif
    return QFile::copy(from, to) ? QString() : QStringLiteral("can't copy %1 to %2").arg(from, to);
}

QList<VoaImport::File> filesIn(const QString &path)
{
    QList<VoaImport::File> out;
    const QFileInfo top(path);
    if (top.isFile())
        return {{top.absoluteFilePath(), top.size()}};
    for (QDirIterator it(path, QDir::Files, QDirIterator::Subdirectories); it.hasNext() && out.size() < MaxFiles;) {
        it.next();
        out.append({it.filePath(), it.fileInfo().size()});
    }
    return out;
}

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
    m_moviesFolder = s.value("voa/moviesFolder").toString();
    m_seriesFolder = s.value("voa/seriesFolder").toString();
    if (configured())
        QMetaObject::invokeMethod(this, &Indexers::refresh, Qt::QueuedConnection);
    QMetaObject::invokeMethod(this, &Indexers::watchDownloads, Qt::QueuedConnection); // imports left from last time
    // Profiles: the file, or the defaults written there to edit by hand.
    QFile file(AppHome::path() + QStringLiteral("/voa-profiles.json"));
    m_profiles = VoaProfiles::read(file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray());
    if (!file.exists())
        saveProfiles(profiles(), formats());
    QSqlQuery q(LibraryDb::db());
    q.exec(QStringLiteral("CREATE TABLE IF NOT EXISTS voa_blocklist (title TEXT PRIMARY KEY, reason TEXT NOT NULL, added INTEGER NOT NULL)"));
    QTimer::singleShot(60 * 1000, this, &Indexers::rssSync); // the first check a minute in, then every 15 minutes
    q.exec(QStringLiteral("CREATE TABLE IF NOT EXISTS voa_monitor (kind TEXT NOT NULL, id TEXT NOT NULL, profile TEXT NOT NULL,"
                          " monitored INTEGER NOT NULL DEFAULT 1, anime INTEGER, PRIMARY KEY (kind, id))"));
    q.exec(QStringLiteral("ALTER TABLE voa_monitor ADD COLUMN anime INTEGER")); // a table from before anime: fails harmlessly when there
    q.exec(QStringLiteral("ALTER TABLE voa_monitor ADD COLUMN names TEXT")); // and the user's other names for a title
    q.exec(QStringLiteral("CREATE TABLE IF NOT EXISTS voa_grabs (id INTEGER PRIMARY KEY, ids TEXT NOT NULL, grab TEXT NOT NULL,"
                          " state TEXT NOT NULL, message TEXT NOT NULL DEFAULT '', files TEXT NOT NULL DEFAULT '', added INTEGER NOT NULL)"));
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
    searchMissing(kind, id); // monitored from the start: look for it now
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
    QPointer<Indexers> self(this);
    loadEpisodes(tmdbId, [self, w] { // its episodes first: anime and daily releases are placed by them
        if (self)
            self->start(self->withSeries(w));
    });
}

// The search, and for an anime the ones its indexers answer: "Title 12" for an episode, "Title" for a season's batch,
// by its title and its first other name (fansubs use the romanized one).
QList<QUrl> Indexers::searchUrls(const Indexer &indexer, const Wanted &w) const
{
    QList<QUrl> urls{searchUrl(indexer, w)};
    if (w.movie || !w.anime)
        return urls;
    QStringList names{w.title};
    for (const QString &a : w.aliases) // the first in Latin letters, as releases are named (the user's own come first)
        if (names.size() < 2 && ReleaseParser::normalize(a) != ReleaseParser::normalize(w.title)
            && std::all_of(a.cbegin(), a.cend(), [](QChar c) { return c.unicode() < 0x250; }))
            names.append(a);
    for (const QString &name : std::as_const(names)) {
        if (w.episode >= 0 && w.absolute <= 0)
            continue;
        QUrl url = m_base.resolved(QUrl(QString::number(indexer.id) + QStringLiteral("/api")));
        url.setQuery(QUrlQuery{{"t", "search"}, {"cat", "5000"}, {"limit", "100"}, {"apikey", m_key},
                               {"q", w.episode >= 0 ? QStringLiteral("%1 %2").arg(name).arg(w.absolute, 2, 10, QLatin1Char('0')) : name}});
        urls.append(url);
    }
    return urls;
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
    for (const Indexer &i : std::as_const(m_indexers))
      for (const QUrl &url : searchUrls(i, wanted)) {
        QNetworkReply *reply = get(url, false);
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

QVariantList Indexers::profiles() const
{
    QVariantList out;
    for (const VoaProfiles::Profile &p : m_profiles.profiles) {
        QVariantMap scores;
        for (auto it = p.scores.cbegin(); it != p.scores.cend(); ++it)
            scores.insert(it.key(), it.value());
        out.append(QVariantMap{{"name", p.name}, {"allowed", p.allowed}, {"cutoff", p.cutoff}, {"upgrades", p.upgrades},
                               {"scores", scores}, {"minScore", p.minScore}, {"cutoffScore", p.cutoffScore}});
    }
    return out;
}

QVariantList Indexers::formats() const
{
    QVariantList out;
    for (const VoaProfiles::Format &f : m_profiles.formats) {
        QVariantList specs;
        for (const VoaProfiles::Spec &s : f.specs)
            specs.append(QVariantMap{{"type", s.type}, {"value", s.value}, {"negate", s.negate}, {"required", s.required}});
        out.append(QVariantMap{{"name", f.name}, {"specs", specs}});
    }
    return out;
}

QString Indexers::saveProfiles(const QVariantList &profiles, const QVariantList &formats)
{
    const QByteArray json = QJsonDocument(QJsonObject{{"profiles", QJsonArray::fromVariantList(profiles)},
                                                      {"formats", QJsonArray::fromVariantList(formats)}}).toJson();
    const VoaProfiles::Set checked = VoaProfiles::read(json); // as the file would be read back
    QSaveFile file(AppHome::path() + QStringLiteral("/voa-profiles.json"));
    const QByteArray out = VoaProfiles::write(checked);
    if (!file.open(QIODevice::WriteOnly) || file.write(out) != out.size() || !file.commit())
        return tr("Couldn't save the profiles.");
    QFile::setPermissions(file.fileName(), QFile::ReadOwner | QFile::WriteOwner);
    m_profiles = checked;
    emit profilesChanged();
    if (!m_releases.isEmpty())
        rank(); // results judged again
    return {};
}

QString Indexers::profileOf(const QString &kind, const QString &id) const
{
    QSqlQuery q(LibraryDb::db());
    q.prepare(QStringLiteral("SELECT profile FROM voa_monitor WHERE kind = ? AND id = ?"));
    q.addBindValue(kind);
    q.addBindValue(id);
    const QString name = q.exec() && q.next() ? q.value(0).toString() : QString();
    const VoaProfiles::Profile *p = m_profiles.profile(name); // a deleted profile: the first
    return p ? p->name : QString();
}

void Indexers::setProfile(const QString &kind, const QString &id, const QString &profile)
{
    QSqlQuery q(LibraryDb::db());
    q.prepare(QStringLiteral("INSERT INTO voa_monitor (kind, id, profile) VALUES (?, ?, ?)"
                             " ON CONFLICT (kind, id) DO UPDATE SET profile = excluded.profile"));
    q.addBindValue(kind);
    q.addBindValue(id);
    q.addBindValue(profile.left(100));
    if (!q.exec())
        qWarning("voa: couldn't save a title's profile");
    emit monitorChanged();
    if (!m_releases.isEmpty())
        rank();
}

void Indexers::rank()
{
    const VoaAuto::EpisodeMap map = m_wanted.movie ? VoaAuto::EpisodeMap() : episodeMap(m_wanted.tmdbId);
    const VoaProfiles::Profile *profile = m_profiles.profile(profileOf(m_wanted.movie ? QStringLiteral("movie") : QStringLiteral("tv"),
                                                                       QString::number(m_wanted.tmdbId)));
    struct Row { QVariantMap map; bool matches; bool seeded; int quality; int score; int proper; int seeders; qint64 size; };
    QList<Row> rows;
    const QDateTime now = QDateTime::currentDateTimeUtc();
    for (auto it = m_releases.cbegin(); it != m_releases.cend(); ++it) {
        const TorznabData::Release &r = it->first;
        ReleaseParser::Parsed p = ReleaseParser::parse(r.title);
        if (!m_wanted.movie)
            VoaAuto::resolve(p, map); // anime numbered straight through, daily shows by date
        auto mismatch = [&](const QString &title) {
            return m_wanted.movie ? ReleaseParser::movieMismatch(p, title, m_wanted.year)
                                  : ReleaseParser::episodeMismatch(p, title, m_wanted.season, m_wanted.episode);
        };
        QString why = mismatch(m_wanted.title);
        for (const QString &alias : m_wanted.aliases) // its other names count too ("Dune: Part One")
            if (why.startsWith(QStringLiteral("Another title")) && !mismatch(alias).startsWith(QStringLiteral("Another title")))
                why = mismatch(alias); // the name is right: why it's still not this, if anything
        // What the title's profile makes of it: its quality, custom formats and score, and why not if it's turned down.
        const VoaProfiles::Verdict verdict = profile ? VoaProfiles::judge(*profile, m_profiles.formats, p, r.title, r.nzb ? -1 : r.seeders)
                                                     : VoaProfiles::Verdict{true, {}, ReleaseParser::qualityName(p), 0, 0, {}};
        if (why.isEmpty())
            why = verdict.why;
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
                         {"quality", verdict.quality}, {"score", verdict.score}, {"formats", verdict.formats},
                         {"profile", profile ? profile->name : QString()}, {"resolution", p.resolution}, {"source", p.source},
                         {"codec", p.codec}, {"group", p.group}, {"proper", p.proper}, {"seasons", seasons},
                         {"episodes", episodes}, {"fullSeason", p.fullSeason}, {"matches", why.isEmpty()}, {"why", why}},
                     why.isEmpty(), r.nzb || r.seeders != 0, verdict.rank, verdict.score, p.proper, r.seeders, r.size});
    }
    std::sort(rows.begin(), rows.end(), [](const Row &a, const Row &b) {
        if (a.matches != b.matches)
            return a.matches;
        if (a.seeded != b.seeded) // a torrent nobody seeds can't be downloaded
            return a.seeded;
        if (a.quality != b.quality) // the profile's order: Radarr's
            return a.quality > b.quality;
        if (a.score != b.score)
            return a.score > b.score;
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

QString Indexers::grab(const QString &key, const QVariantMap &context)
{
    m_context = context;
    const auto it = m_releases.constFind(key);
    if (it == m_releases.cend())
        return tr("That result is gone: search again.");
    return grabRelease(it->first, m_wanted, context);
}

QString Indexers::grabRelease(const TorznabData::Release &r, const Wanted &w, const QVariantMap &context)
{
    // What the import will need: the title as asked for, and the page's episode names.
    QVariantMap info;
    const QString kind = w.movie ? QStringLiteral("movie") : QStringLiteral("tv");
    for (const QVariant &t : std::as_const(m_titles))
        if (t.toMap().value("kind") == kind && t.toMap().value("id") == QString::number(w.tmdbId))
            info = t.toMap();
    if (info.isEmpty())
        info = {{w.movie ? "title" : "name", w.title}};
    const int year = w.year > 0 ? w.year : context.value("year").toInt(); // a series' comes from the page
    const QString quality = ReleaseParser::qualityName(ReleaseParser::parse(r.title));
    const VoaProfiles::Profile *profile = m_profiles.profile(profileOf(kind, QString::number(w.tmdbId)));
    const int score = profile ? VoaProfiles::judge(*profile, m_profiles.formats, ReleaseParser::parse(r.title), r.title, -1).score : 0;
    const QVariantMap grab{{"score", score}, // kept, so an upgrade knows what's there
                           {"kind", kind}, {"tmdbId", w.tmdbId}, {"title", w.title}, {"year", year},
                           {"season", w.season}, {"episode", w.episode}, {"release", r.title},
                           {"quality", quality == QLatin1String("Unknown") ? QString() : quality}, // no "Unknown" in names
                           {"episodeNames", context.value("episodeNames").toMap()}, {"info", info}};
    if (r.nzb)
        return tr("Usenet downloads come in a later version: pick a torrent for now.");
    if (const QString magnet = TorznabData::magnetFor(r); !magnet.isEmpty()) {
        sendToClient(r.title, magnet, {}, grab);
        return {};
    }
    const QUrl url = TorznabData::downloadUrl(m_base, r.link);
    if (!url.isValid())
        return tr("This result has no link OpenRave can use.");
    QNetworkReply *reply = get(url, false);
    connect(reply, &QNetworkReply::finished, this, [this, reply, title = r.title, grab] {
        reply->deleteLater();
        const QString location = reply->header(QNetworkRequest::LocationHeader).toUrl().toString(QUrl::FullyEncoded);
        const QByteArray body = reply->read(DownloadsData::MaxTorrentFile + 1);
        if (DownloadsData::isMagnet(location)) // Prowlarr sends a magnet as a redirect
            sendToClient(title, location, {}, grab);
        else if (reply->error() == QNetworkReply::NoError && body.startsWith('d') && body.size() <= DownloadsData::MaxTorrentFile)
            sendToClient(title, {}, body, grab);
        else
            emit grabbed(title, tr("Prowlarr couldn't get this torrent: %1").arg(reply->error() != QNetworkReply::NoError
                                                                                ? reply->errorString() : tr("not a torrent")));
    });
    return {};
}

void Indexers::sendToClient(const QString &title, const QString &magnet, const QByteArray &torrent, const QVariantMap &grab)
{
    auto *downloads = qmlEngine(this) ? qmlEngine(this)->singletonInstance<Downloads *>("OpenRave", "Downloads") : nullptr;
    if (!downloads) {
        emit grabbed(title, tr("The download client isn't there."));
        return;
    }
    const QString error = magnet.isEmpty() ? downloads->addTorrentData(torrent) : downloads->add(magnet);
    const QStringList ids = magnet.isEmpty() ? DownloadsData::idsOfTorrent(torrent) : DownloadsData::idsOfMagnet(magnet);
    if (error.isEmpty() && !ids.isEmpty()) { // remembered, to import it once it's downloaded
        QSqlQuery q(LibraryDb::db());
        q.prepare(QStringLiteral("INSERT INTO voa_grabs (ids, grab, state, added) VALUES (?, ?, 'downloading', ?)"));
        q.addBindValue(ids.join(QLatin1Char(',')));
        q.addBindValue(QString::fromUtf8(QJsonDocument(QJsonObject::fromVariantMap(grab)).toJson(QJsonDocument::Compact)));
        q.addBindValue(QDateTime::currentMSecsSinceEpoch());
        if (!q.exec())
            qWarning("voa: couldn't remember the grab");
        emit importsChanged();
        watchDownloads();
    }
    emit grabbed(title, error);
}

QVariantList Indexers::imports() const
{
    QVariantList out;
    QSqlQuery q(LibraryDb::db());
    if (!q.exec(QStringLiteral("SELECT grab, state, message, files FROM voa_grabs ORDER BY added DESC LIMIT 50")))
        return out;
    while (q.next()) {
        const QVariantMap g = QJsonDocument::fromJson(q.value(0).toByteArray()).object().toVariantMap();
        out.append(QVariantMap{{"release", g.value("release")}, {"title", g.value("title")}, {"kind", g.value("kind")},
                               {"season", g.value("season")}, {"episode", g.value("episode")}, {"state", q.value(1)},
                               {"message", q.value(2)}, {"files", q.value(3).toString().split(QLatin1Char('\n'), Qt::SkipEmptyParts)}});
    }
    return out;
}

void Indexers::setFolder(const QString &kind, const QUrl &folder)
{
    const QString path = folder.isLocalFile() ? folder.toLocalFile() : folder.toString();
    if (path.isEmpty() || !QDir::isAbsolutePath(path) || !(kind == QLatin1String("movie") || kind == QLatin1String("tv")))
        return;
    (kind == QLatin1String("movie") ? m_moviesFolder : m_seriesFolder) = QDir::cleanPath(path);
    QSettings s(AppHome::configFile(), QSettings::IniFormat);
    s.setValue(kind == QLatin1String("movie") ? "voa/moviesFolder" : "voa/seriesFolder", QDir::cleanPath(path));
    emit setupChanged();
    checkDownloads(); // waiting for a folder: now there is one
}

void Indexers::watchDownloads()
{
    auto *downloads = qmlEngine(this) ? qmlEngine(this)->singletonInstance<Downloads *>("OpenRave", "Downloads") : nullptr;
    if (m_watching || !downloads)
        return;
    m_watching = true;
    connect(downloads, &Downloads::changed, this, &Indexers::checkDownloads);
    connect(&m_tick, &QTimer::timeout, this, &Indexers::checkDownloads);
    m_tick.start(15 * 1000);
    checkDownloads();
}

void Indexers::checkDownloads()
{
    auto *downloads = qmlEngine(this) ? qmlEngine(this)->singletonInstance<Downloads *>("OpenRave", "Downloads") : nullptr;
    if (!downloads)
        return;
    const QVariantList items = downloads->items();
    QSqlQuery q(LibraryDb::db());
    if (!q.exec(QStringLiteral("SELECT id, ids, grab FROM voa_grabs WHERE state = 'downloading'")))
        return;
    QList<std::tuple<qint64, QVariantMap, QString>> ready;
    while (q.next()) {
        const QStringList ids = q.value(1).toString().split(QLatin1Char(','));
        for (const QVariant &v : items) {
            const QVariantMap t = v.toMap();
            if (ids.contains(t.value("id").toString()) && t.value("progress").toDouble() >= 1 && !t.value("path").toString().isEmpty())
                ready.append({q.value(0).toLongLong(), QJsonDocument::fromJson(q.value(2).toByteArray()).object().toVariantMap(),
                              t.value("path").toString()});
        }
    }
    for (const auto &[id, grab, path] : ready)
        import(id, grab, path);
    checkStalled(items);
}

void Indexers::setGrabState(qint64 grabId, const QString &state, const QString &message, const QStringList &files)
{
    QSqlQuery q(LibraryDb::db());
    q.prepare(QStringLiteral("UPDATE voa_grabs SET state = ?, message = ?, files = ? WHERE id = ?"));
    q.addBindValue(state);
    q.addBindValue(message.isEmpty() ? QStringLiteral("") : message); // a null QString is NULL to SQLite: not allowed here
    q.addBindValue(files.isEmpty() ? QStringLiteral("") : files.join(QLatin1Char('\n')));
    q.addBindValue(grabId);
    if (!q.exec())
        qWarning("voa: couldn't save an import's state: %s", qPrintable(q.lastError().text()));
    emit importsChanged();
}

void Indexers::import(qint64 grabId, const QVariantMap &grab, const QString &path)
{
    const bool movie = grab.value("kind") == QLatin1String("movie");
    const QString root = movie ? m_moviesFolder : m_seriesFolder;
    if (root.isEmpty()) // kept waiting: it's imported once the folder is set
        return setGrabState(grabId, QStringLiteral("downloading"),
                            movie ? tr("Downloaded. Set the Movies folder in Settings → VOA to import it.")
                                  : tr("Downloaded. Set the Series folder in Settings → VOA to import it."));
    if (!QFileInfo::exists(path))
        return setGrabState(grabId, QStringLiteral("failed"), tr("The files aren't on this computer (%1).").arg(path));
    setGrabState(grabId, QStringLiteral("importing"), {});
    QPointer<Indexers> self(this);
    const VoaAuto::EpisodeMap map = movie ? VoaAuto::EpisodeMap() : episodeMap(grab.value("tmdbId").toInt());
    QThreadPool::globalInstance()->start([self, grabId, grab, path, root, movie, map] { // copying can take minutes
        const QList<VoaImport::File> files = filesIn(path);
        const QString title = grab.value("title").toString(), quality = grab.value("quality").toString();
        const int year = grab.value("year").toInt();
        QStringList placed, errors;
        QVariantList links; // [{ path, season, episode }] for MediaLinks
        auto put = [&](const QString &from, const QString &to, int season, int episode) {
            if (const QString error = place(from, to); !error.isEmpty())
                return errors.append(error);
            placed.append(to);
            links.append(QVariantMap{{"path", to}, {"season", season}, {"episode", episode}});
            const QString stem = to.left(to.size() - VoaImport::extension(to).size());
            for (const auto &[sub, end] : VoaImport::subtitlesFor(from, files)) // subtitles come along, renamed the same
                if (place(sub, stem + end).isEmpty())
                    placed.append(stem + end);
        };
        if (movie) {
            const QString video = VoaImport::movieVideo(files);
            if (!video.isEmpty())
                put(video, VoaImport::movieFile(root, title, year, quality, VoaImport::extension(video)), -1, -1);
        } else {
            const QVariantMap names = grab.value("episodeNames").toMap();
            for (const VoaImport::Placed &p : VoaImport::episodeVideos(files, grab.value("season").toInt(), grab.value("episode").toInt(), map))
                put(p.path, VoaImport::episodeFile(root, title, year, p.season, p.episodes,
                                                   names.value(QString::number(p.episodes.first())).toString(), quality,
                                                   VoaImport::extension(p.path)), p.season, p.episodes.first());
        }
        QString error = errors.join(QStringLiteral("; "));
        if (placed.isEmpty() && error.isEmpty())
            error = movie ? QStringLiteral("No video in the download.") : QStringLiteral("No episodes in the download could be told apart.");
        QMetaObject::invokeMethod(self, [self, grabId, grab, placed, links, error] {
            if (self)
                self->finishImport(grabId, grab, placed, links, error);
        }, Qt::QueuedConnection);
    });
}

void Indexers::finishImport(qint64 grabId, const QVariantMap &grab, const QStringList &files, const QVariantList &links, const QString &error)
{
    // Linked to its title, so its page plays it (Available, idea.md §7b).
    if (auto *media = qmlEngine(this) ? qmlEngine(this)->singletonInstance<MediaLinks *>("OpenRave", "MediaLinks") : nullptr)
        for (const QVariant &v : links) {
            const QVariantMap l = v.toMap();
            media->link(grab.value("kind").toString(), grab.value("tmdbId").toInt(), QUrl::fromLocalFile(l.value("path").toString()),
                        grab.value("info").toMap(), l.value("season").toInt(), l.value("episode").toInt());
        }
    setGrabState(grabId, files.isEmpty() ? QStringLiteral("failed") : QStringLiteral("imported"), error, files);
    replaceOld(grab, files); // an upgrade: the copy VOA put there before goes
}

QVariantList Indexers::scan(const QString &kind) const
{
    const bool movie = kind == QLatin1String("movie");
    const QString root = movie ? m_moviesFolder : m_seriesFolder;
    QVariantList out;
    if (root.isEmpty())
        return out;
    for (const QFileInfo &entry : QDir(root).entryInfoList(QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot, QDir::Name)) {
        if (out.size() >= 1000)
            break;
        const QList<VoaImport::File> files = filesIn(entry.absoluteFilePath());
        QVariantList found;
        if (movie) {
            if (const QString video = VoaImport::movieVideo(files); !video.isEmpty())
                found.append(QVariantMap{{"path", video}, {"season", -1}, {"episode", -1}});
        } else {
            for (const VoaImport::File &f : files)
                if (MediaLinksData::isVideo(f.path) && !VoaImport::isSample(f))
                    if (const auto [season, episode] = MediaLinksData::episodeOf(QFileInfo(f.path).fileName()); season >= 0)
                        found.append(QVariantMap{{"path", f.path}, {"season", season}, {"episode", episode}});
        }
        if (found.isEmpty())
            continue;
        const ReleaseParser::Parsed p = ReleaseParser::parse(entry.isDir() ? entry.fileName() : entry.completeBaseName());
        out.append(QVariantMap{{"path", entry.absoluteFilePath()}, {"title", p.title}, {"year", p.year}, {"files", found}});
    }
    return out;
}

int Indexers::linkExisting(const QString &kind, const QString &id, const QVariantMap &info, const QVariantList &files)
{
    auto *media = qmlEngine(this) ? qmlEngine(this)->singletonInstance<MediaLinks *>("OpenRave", "MediaLinks") : nullptr;
    if (!media || !(kind == QLatin1String("movie") || kind == QLatin1String("tv")))
        return 0;
    int linked = 0;
    for (const QVariant &v : files) {
        const QVariantMap f = v.toMap();
        if (media->link(kind, id.toInt(), QUrl::fromLocalFile(f.value("path").toString()), info, f.value("season", -1).toInt(),
                        f.value("episode", -1).toInt()).isEmpty())
            ++linked;
    }
    add(kind, id, info); // after linking: what it has counts when it's first searched for
    return linked;
}

bool Indexers::sameTitle(const QString &a, const QString &b) const
{
    return !a.isEmpty() && ReleaseParser::normalize(a) == ReleaseParser::normalize(b);
}
