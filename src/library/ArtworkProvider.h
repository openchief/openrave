#pragma once

#include <QNetworkAccessManager>
#include <QQuickAsyncImageProvider>

// TMDB artwork for QML as image://art/<kind>/<size>/<file>, e.g. image://art/title/w780/abc.jpg (kind: title, person,
// still). Served from <home>/metadata/, downloaded and saved there the first time. Files are named by TMDB's own image
// path, so a picture is fetched once however many titles show it (idea.md §7b).
class ArtworkProvider : public QQuickAsyncImageProvider
{
public:
    QQuickImageResponse *requestImageResponse(const QString &id, const QSize &requestedSize) override;

private:
    QNetworkAccessManager m_net; // lives on the main thread, where the provider is made; used only from there
};
