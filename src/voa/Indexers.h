#pragma once

#include "TorznabData.h"

#include <QHash>
#include <QNetworkAccessManager>
#include <QObject>
#include <QPointer>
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
    };
    QNetworkReply *get(const QUrl &url, bool apiKeyHeader);
    void start(const Wanted &wanted);
    QUrl searchUrl(const Indexer &indexer, const Wanted &wanted) const;
    void take(const Indexer &indexer, const QByteArray &xml);
    void rank();
    void sendToClient(const QString &title, const QString &magnet, const QByteArray &torrent, const QVariantMap &grab);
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
    QVariantMap m_context; // the page's, for the grab on its way
    bool m_watching = false;
};
