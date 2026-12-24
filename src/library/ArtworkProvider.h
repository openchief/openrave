#pragma once

#include <QHash>
#include <QNetworkAccessManager>
#include <QPointer>
#include <QQuickAsyncImageProvider>
#include <QSet>

// TMDB artwork for QML as image://art/<kind>/<size>/<file>, e.g. image://art/title/w780/abc.jpg (kind: title, person,
// still), and IPTV channel logos as image://art/iptv/<channel id> (IptvClient). Served from <home>/metadata/, downloaded and saved there the first time. Files are named by TMDB's own image
// path, so a picture is fetched once however many titles show it (idea.md §7b).
class ArtworkProvider : public QQuickAsyncImageProvider
{
public:
    ~ArtworkProvider() override; // waits for its pool tasks: they call back into m_net
    QQuickImageResponse *requestImageResponse(const QString &id, const QSize &requestedSize) override;

private:
    // quiet: a failure is an empty picture, not an error (iptv-org lists many logos that are gone; the row shows a letter)
    void fetch(QQuickImageResponse *response, const QString &dir, const QString &name, const QUrl &url, const QSize &requestedSize,
               bool quiet = false, int radius = -1); // radius >= 0: cropped to requestedSize and rounded
    void fetchLogo(QQuickImageResponse *response, const QString &channel, const QSize &requestedSize); // main thread
    void finishWaiting(const QUrl &url, const QByteArray &bytes, const QString &file, const QString &dir, bool quiet,
                       const QString &name, bool ok, const QString &error); // main thread
    struct Waiter { QQuickImageResponse *response; QSize size; int radius; };
    QHash<QUrl, QList<Waiter>> m_inflight; // downloads under way and who waits for each; main thread only
    QHash<QUrl, QPointer<QNetworkReply>> m_replies; // their replies, once started
    QNetworkAccessManager m_net; // lives on the main thread, where the provider is made; used only from there
    QSet<QString> m_gone; // quiet downloads that failed this run (dead logos): not asked again; main thread only
};
