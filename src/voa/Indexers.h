#pragma once

#include "TorznabData.h"
#include "VoaAuto.h"
#include "VoaProfiles.h"

#include <QHash>
#include <QNetworkAccessManager>
#include <QObject>
#include <QDate>
#include <QPointer>
#include <QTimer>
#include <functional>
#include <QUrl>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

class QNetworkReply;

// VOA's indexers (build feature "voa", idea.md §7e): the user's own Prowlarr, set up once with its address and API key.
// Its indexers are read from Prowlarr's API, and each is searched through its Torznab (torrents) or Newznab (Usenet)
// feed with what its caps say it takes. Results are parsed (ReleaseParser.h), matched to what was asked for, ranked,
// and a chosen one goes to the download client (Downloads). The address and key live in config.ini's [voa].
class Indexers : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    Q_PROPERTY(QString prowlarrUrl READ prowlarrUrl NOTIFY setupChanged)
    Q_PROPERTY(bool configured READ configured NOTIFY setupChanged) // an address and a key are saved
    // [{ id, name, protocol: "torrent" | "usenet", search: "how it's searched, e.g. tmdbid or q" }], enabled ones only
    Q_PROPERTY(QVariantList list READ list NOTIFY listChanged)
    Q_PROPERTY(QString problem READ problem NOTIFY listChanged) // why Prowlarr can't be used; "" when it can
    // The last search's releases, best first: [{ key, title, indexer, protocol, size, seeders, peers, age (days),
    // quality, resolution, source, codec, group, proper, seasons, episodes, fullSeason, matches, why }]
    Q_PROPERTY(QVariantList results READ results NOTIFY resultsChanged)
    Q_PROPERTY(int pending READ pending NOTIFY resultsChanged) // indexers not yet answered
    Q_PROPERTY(QStringList failures READ failures NOTIFY resultsChanged) // "Name: why", for those that failed
    // VOA's own movies and series, newest first (library.db): [{ kind: "movie" | "tv", id, added, ...FavoritesData::entry }]
    Q_PROPERTY(QVariantList titles READ titles NOTIFY titlesChanged)
    // Where imports go (config.ini [voa] moviesFolder, seriesFolder); "" until set, and nothing's imported then.
    Q_PROPERTY(QString moviesFolder READ moviesFolder NOTIFY setupChanged)
    Q_PROPERTY(QString seriesFolder READ seriesFolder NOTIFY setupChanged)
    // What was grabbed and how its import went, newest first: [{ release, title, kind, season, episode, state:
    // "downloading" | "importing" | "imported" | "failed", message, files: [paths in the library] }]
    Q_PROPERTY(QVariantList imports READ imports NOTIFY importsChanged)
    // Quality profiles and custom formats (VoaProfiles.h; <home>/voa-profiles.json), as maps for Settings:
    // profiles [{ name, allowed, cutoff, upgrades, scores: { format: score }, minScore, cutoffScore }],
    // formats [{ name, specs: [{ type, value, negate, required }] }]; qualities: every quality, worst first.
    Q_PROPERTY(QVariantList profiles READ profiles NOTIFY profilesChanged)
    Q_PROPERTY(QVariantList formats READ formats NOTIFY profilesChanged)
    Q_PROPERTY(QStringList qualities READ qualities CONSTANT)
    // What the automation did last ("RSS checked at 10:02: grabbed 2"), for the page.
    Q_PROPERTY(QString automation READ automation NOTIFY automationChanged)

public:
    explicit Indexers(QObject *parent = nullptr);

    QString prowlarrUrl() const { return m_base.toString(); }
    bool configured() const { return m_base.isValid() && !m_key.isEmpty(); }
    QVariantList list() const;
    QString problem() const { return m_problem; }
    QVariantList results() const { return m_results; }
    int pending() const { return m_pending; }
    QStringList failures() const { return m_failures; }
    QVariantList titles() const { return m_titles; }
    QString moviesFolder() const { return m_moviesFolder; }
    QString seriesFolder() const { return m_seriesFolder; }
    QVariantList imports() const;
    QVariantList profiles() const;
    QVariantList formats() const;
    QStringList qualities() const { return VoaProfiles::qualities(); }
    // Save edited profiles and formats (as the properties give them), checked as the file is; "" when saved.
    Q_INVOKABLE QString saveProfiles(const QVariantList &profiles, const QVariantList &formats);
    // A title's profile (by name; the first profile when it has none) and whether it's monitored (stage 4b).
    Q_INVOKABLE QString profileOf(const QString &kind, const QString &id) const;
    Q_INVOKABLE void setProfile(const QString &kind, const QString &id, const QString &profile);
    // Monitored titles (on by default when added) are grabbed and upgraded by themselves (VoaAuto.cpp).
    Q_INVOKABLE bool monitored(const QString &kind, const QString &id) const;
    Q_INVOKABLE void setMonitored(const QString &kind, const QString &id, bool on);
    Q_INVOKABLE void searchMissing(const QString &kind, const QString &id); // look for what it still wants, now
    // A series is anime (numbered straight through, searched by that number too): set here, else guessed from TMDB
    // (Animation, from Japan) once its episodes are in; prepareSeries() fetches them (monitorChanged when it has).
    Q_INVOKABLE bool isAnime(const QString &id) const;
    Q_INVOKABLE void setAnime(const QString &id, bool on);
    Q_INVOKABLE void prepareSeries(const QString &id);
    // Names releases use that TMDB doesn't know (a fansub group's romanization), one per line: matched like its title.
    Q_INVOKABLE QString otherNames(const QString &kind, const QString &id) const;
    Q_INVOKABLE void setOtherNames(const QString &kind, const QString &id, const QString &names);
    Q_INVOKABLE void rssSync(); // read the indexers' newest releases for anything wanted (every 15 minutes anyway)
    QString automation() const { return m_automation; }
    Q_INVOKABLE void setFolder(const QString &kind, const QUrl &folder); // kind "movie" or "tv"
    // An existing library: what's in the Movies (kind "movie") or Series folder, by folder: [{ path, title, year,
    // files: [{ path, season, episode }] }], for the page to match to TMDB.
    Q_INVOKABLE QVariantList scan(const QString &kind) const;
    // Link a scanned folder's files to a TMDB title where they are (nothing moves), and add it to VOA's list.
    Q_INVOKABLE int linkExisting(const QString &kind, const QString &id, const QVariantMap &info, const QVariantList &files);
    Q_INVOKABLE bool sameTitle(const QString &a, const QString &b) const; // ReleaseParser::normalize
    // Bind through titles: Indexers.titles.length >= 0 && Indexers.has(...)
    Q_INVOKABLE bool has(const QString &kind, const QString &id) const;
    Q_INVOKABLE void add(const QString &kind, const QString &id, const QVariantMap &info);
    Q_INVOKABLE void remove(const QString &kind, const QString &id);

    // Save Prowlarr's address and key (key "" keeps the saved one) and read its indexers. "" if it can try.
    Q_INVOKABLE QString setup(const QString &url, const QString &key);
    Q_INVOKABLE void refresh(); // the indexer list and their caps, again
    // A movie (its TMDB and IMDb IDs where known), or a series' episode (episode -1: the whole season, as packs).
    // aliases: other names it goes by (TMDB's original and alternative titles), which count as a match too.
    Q_INVOKABLE void searchMovie(int tmdbId, const QString &imdbId, const QString &title, int year, const QStringList &aliases = {});
    Q_INVOKABLE void searchEpisode(int tmdbId, int tvdbId, const QString &title, int season, int episode,
                                   const QStringList &aliases = {});
    Q_INVOKABLE void cancel();
    // Send a result (its key) to the download client. "" when it's on its way, else why not.
    // context: what the page knows that a file name needs, for a series { year, episodeNames: { "<episode>": "<name>" } }.
    Q_INVOKABLE QString grab(const QString &key, const QVariantMap &context = {});

signals:
    void setupChanged();
    void listChanged();
    void resultsChanged();
    void titlesChanged();
    void importsChanged();
    void profilesChanged();
    void monitorChanged(); // a title's profile or monitoring
    void automationChanged();
    void grabbed(const QString &title, const QString &error); // after grab(): error "" when the client took it

private:
    struct Indexer
    {
        int id = 0;
        QString name, protocol;
        TorznabData::Caps caps;
        bool capsKnown = false;
    };
    struct Wanted
    {
        bool movie = true;
        int tmdbId = 0, tvdbId = 0, year = 0, season = -1, episode = -1;
        QString imdbId, title;
        QStringList aliases;
        int absolute = 0; // an anime episode's straight-through number, searched for too
        bool anime = false;
    };
    QNetworkReply *get(const QUrl &url, bool apiKeyHeader);
    void start(const Wanted &wanted);
    QUrl searchUrl(const Indexer &indexer, const Wanted &wanted) const;
    QList<QUrl> searchUrls(const Indexer &indexer, const Wanted &wanted) const; // with an anime's extra searches
    Wanted withSeries(Wanted w) const; // an anime episode's number, and its other names, from what's known of it
    VoaAuto::EpisodeMap episodeMap(int tmdbId) const;
    void take(const Indexer &indexer, const QByteArray &xml);
    void rank();
    void sendToClient(const QString &title, const QString &magnet, const QByteArray &torrent, const QVariantMap &grab);
    QString grabRelease(const TorznabData::Release &r, const Wanted &wanted, const QVariantMap &context);
    // Automation (VoaAuto.cpp)
    using Found = QList<std::pair<TorznabData::Release, QString>>; // release, indexer
    void runSearch(const Wanted &w, std::function<void(const Found &)> done);
    QList<VoaAuto::Item> wantedItems(const QString &kind = {}, const QString &id = {});
    std::pair<QString, int> have(const QString &kind, int tmdbId, int season, int episode) const;
    int decide(const Found &found, const QList<VoaAuto::Item> &items, bool rss);
    bool busy(const VoaAuto::Item &item) const;
    bool blocked(const QString &release) const;
    void block(const QString &release, const QString &reason);
    void loadEpisodes(int tmdbId, std::function<void()> then);
    void checkStalled(const QVariantList &torrents);
    void replaceOld(const QVariantMap &grab, const QStringList &newFiles);
    void setAutomation(const QString &line);
    void watchDownloads();
    void checkDownloads();
    void import(qint64 grabId, const QVariantMap &grab, const QString &path);
    void finishImport(qint64 grabId, const QVariantMap &grab, const QStringList &files, const QVariantList &links, const QString &error);
    void setGrabState(qint64 grabId, const QString &state, const QString &message, const QStringList &files = {});

    QNetworkAccessManager m_net;
    QUrl m_base;
    QString m_key, m_problem;
    QList<Indexer> m_indexers;
    Wanted m_wanted;
    int m_generation = 0; // a newer search drops answers to an older one
    QList<QPointer<QNetworkReply>> m_inFlight;
    QHash<QString, std::pair<TorznabData::Release, QString>> m_releases; // key -> (release, indexer name)
    QVariantList m_results;
    int m_pending = 0;
    QStringList m_failures;
    QVariantList m_titles;
    QString m_moviesFolder, m_seriesFolder;
    VoaProfiles::Set m_profiles;
    QVariantMap m_context; // the page's, for the grab on its way
    bool m_watching = false;
    struct Series
    {
        qint64 at = 0; // fetched
        QList<VoaAuto::Episode> episodes;
        QList<std::pair<int, int>> absolute; // TMDB's Absolute episode group, in order; empty without one
        QStringList aliases; // its other titles
        bool animeGuess = false; // Animation, from Japan
    };
    QHash<int, Series> m_series; // from TMDB, kept 12 hours
    QHash<qint64, qint64> m_stalledSince; // grab -> when its torrent last had nobody to download from
    QTimer m_rss, m_tick; // tick: downloads checked though nothing changed (a stalled one doesn't)
    QString m_automation;
};
