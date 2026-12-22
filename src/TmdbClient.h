#pragma once

#include <QJSValue>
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

    // get("movie/603", {append_to_response: "credits"}, 168, (data, error) => ...): data is the parsed JSON, or null
    // with a short error. maxAgeHours: how long a cached copy counts as fresh.
    Q_INVOKABLE void get(const QString &path, const QVariantMap &query, int maxAgeHours, const QJSValue &callback);

signals:
    void tokenChanged();

private:
    void answer(QJSValue callback, const QByteArray &json, const QString &error);

    QNetworkAccessManager m_net; // at most 6 requests at a time to one host, well under TMDB's rate limit
    QString m_token;
};
