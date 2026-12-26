#pragma once

#include <QHash>
#include <functional>
#include <QJSValue>
#include <QUrl>
#include <QNetworkAccessManager>
#include <QObject>
#include <QtQml/qqmlregistration.h>

// TMDB API v3 for the media library (idea.md §7b). Every response is kept in <home>/metadata/api/ and served from
// there while it's fresh, and also when TMDB can't be reached, so a page seen once still opens offline.
class TmdbClient : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    // A v4 read access token (sent as a Bearer header) or a v3 API key (sent as api_key). Set from Settings.
    Q_PROPERTY(QString token MEMBER m_token NOTIFY tokenChanged)

public:
    explicit TmdbClient(QObject *parent = nullptr);
    ~TmdbClient() override; // waits for its pool tasks: they call back into it

    // get("movie/603", {append_to_response: "credits"}, 168, (data, error) => ...): data is the parsed JSON, or null
    // with a short error. maxAgeHours: how long a cached copy counts as fresh.
    Q_INVOKABLE void get(const QString &path, const QVariantMap &query, int maxAgeHours, const QJSValue &callback);
    // The same for C++ (VOA's automation): done(data, error) on this thread, data invalid on error.
    using Done = std::function<void(const QVariant &data, const QString &error)>;
    void get(const QString &path, const QVariantMap &query, int maxAgeHours, Done done);

signals:
    void tokenChanged();

private:
    void fromDisk(const QString &file, const QVariant &data, bool fresh, qint64 at);
    void deliver(const QString &file, const QVariant &data, const QString &error, qint64 at);
    void answer(QJSValue callback, const QVariant &data, const QString &error);

    QNetworkAccessManager m_net; // at most 6 requests at a time to one host, well under TMDB's rate limit
    QString m_token;
    struct Kept { QVariant data; qint64 at; }; // at: when TMDB gave it (ms since the epoch)
    static constexpr int MemoryEntries = 200; // recent answers; the oldest goes when full
    QHash<QString, Kept> m_memory; // cache file -> answer
    QHash<QString, QList<Done>> m_waiting; // cache file -> callbacks of a request under way
    QHash<QString, QUrl> m_urls; // cache file -> its URL (without the key), while under way
};
