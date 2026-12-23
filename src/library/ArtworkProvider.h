#pragma once

#include <QNetworkAccessManager>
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
               bool quiet = false);
    QNetworkAccessManager m_net; // lives on the main thread, where the provider is made; used only from there
    QSet<QString> m_gone; // quiet downloads that failed this run (dead logos): not asked again; main thread only
};
