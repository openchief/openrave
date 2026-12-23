#include "ArtworkProvider.h"

#include "AppHome.h"
#include "IptvClient.h"

#include <QDir>
#include <QFile>
#include <QImageReader>
#include <QBuffer>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QSaveFile>
#include <QThreadPool>

namespace {

class ArtResponse : public QQuickImageResponse
{
public:
    QQuickTextureFactory *textureFactory() const override { return QQuickTextureFactory::textureFactoryForImage(m_image); }
    QString errorString() const override { return m_error; }

    // Exactly once per response: Qt deletes it only after finished, even when the image is no longer wanted.
    void finish(const QImage &image, const QString &error)
    {
        m_image = image;
        m_error = error;
        emit finished();
    }

private:
    QImage m_image;
    QString m_error;
};

// Decodes at the size QML asked for (sourceSize), so a 4K backdrop on a small card costs a small texture.
// An IPTV logo's tile colour (IptvCatalog::tileColor), worked out here off the main thread, kept by IptvClient.
void reportColor(const QString &channelId, const QImage &image)
{
    const QColor color = IptvCatalog::tileColor(image);
    QMetaObject::invokeMethod(IptvClient::instance(), [channelId, color] { IptvClient::instance()->setLogoColor(channelId, color); },
                              Qt::QueuedConnection);
}

QImage decode(const QByteArray &bytes, const QSize &requested)
{
    QBuffer buffer;
    buffer.setData(bytes);
    QImageReader reader(&buffer);
    reader.setAutoTransform(true);
    const QSize full = reader.size();
    if (full.isValid() && requested.isValid() && (requested.width() < full.width() || requested.height() < full.height()))
        reader.setScaledSize(full.scaled(requested.width() > 0 ? requested.width() : full.width(),
                                         requested.height() > 0 ? requested.height() : full.height(),
                                         Qt::KeepAspectRatio));
    return reader.read();
}

} // namespace

QQuickImageResponse *ArtworkProvider::requestImageResponse(const QString &id, const QSize &requestedSize)
{
    auto *response = new ArtResponse;

    // IPTV channel logos (IptvClient): iptv/<channel id>, from whatever host iptv-org lists, saved by the channel id.
    static const QRegularExpression iptv(QStringLiteral("^iptv/([A-Za-z0-9][A-Za-z0-9_.-]{0,99})$"));
    if (const auto m = iptv.match(id); m.hasMatch()) {
        const QString url = IptvClient::instance()->logoUrl(m.captured(1));
        if (url.isEmpty()) {
            response->finish({}, {}); // none listed: quietly nothing
            return response;
        }
        fetch(response, AppHome::metadataDir() + QStringLiteral("/iptv"), m.captured(1), QUrl(url), requestedSize, true);
        return response;
    }

    // The id becomes a file name: TMDB paths only (letters and digits), known kinds and sizes, never "..".
    static const QRegularExpression valid(QStringLiteral("^(title|person|still)/(w[0-9]{2,4}|h[0-9]{2,4}|original)/([A-Za-z0-9]+\\.(jpg|png|svg))$"));
    const auto m = valid.match(id);
    if (!m.hasMatch()) {
        response->finish({}, QStringLiteral("bad artwork id"));
        return response;
    }
    static const QHash<QString, QString> folders = {
        {QStringLiteral("title"), QStringLiteral("titles")},
        {QStringLiteral("person"), QStringLiteral("people")},
        {QStringLiteral("still"), QStringLiteral("stills")},
    };
    fetch(response, AppHome::metadataDir() + QLatin1Char('/') + folders.value(m.captured(1)),
          m.captured(2) + QLatin1Char('_') + m.captured(3),
          QUrl(QStringLiteral("https://image.tmdb.org/t/p/%1/%2").arg(m.captured(2), m.captured(3))), requestedSize);
    return response;
}

ArtworkProvider::~ArtworkProvider()
{
    QThreadPool::globalInstance()->waitForDone(); // nothing left that could reach m_net once it's gone
}

// From <dir>/<name> if it's there, else downloaded from url and saved there (only if it's a real picture).
void ArtworkProvider::fetch(QQuickImageResponse *r, const QString &dir, const QString &name, const QUrl &url, const QSize &requestedSize,
                            bool quiet)
{
    auto *response = static_cast<ArtResponse *>(r);
    const QString file = dir + QLatin1Char('/') + name;
    QThreadPool::globalInstance()->start([this, response, file, dir, url, requestedSize, quiet, name] {
        QFile cached(file);
        if (cached.open(QIODevice::ReadOnly)) {
            const QImage image = decode(cached.readAll(), requestedSize);
            if (!image.isNull()) {
                if (quiet)
                    reportColor(name, image);
                response->finish(image, {});
                return;
            }
        }
        // Not on disk yet: download on the main thread (where m_net lives), then decode and save off it.
        QMetaObject::invokeMethod(&m_net, [this, response, file, dir, url, requestedSize, quiet, name] {
            if (quiet && m_gone.contains(name)) { // a dead logo: a tile scrolled back into view doesn't ask again
                response->finish({}, {});
                return;
            }
            QNetworkRequest request(url);
            if (quiet) // a channel logo, from any broadcaster's host: some fail over HTTP/2, as the stream checks found
                request.setAttribute(QNetworkRequest::Http2AllowedAttribute, false);
            QNetworkReply *reply = m_net.get(request);
            QObject::connect(reply, &QNetworkReply::downloadProgress, reply, [reply](qint64 received) {
                if (received > 16 * 1024 * 1024) // no picture here is this big: don't hold whatever a host sends
                    reply->abort();
            });
            QObject::connect(reply, &QNetworkReply::finished, reply, [this, reply, response, file, dir, requestedSize, quiet, name] {
                reply->deleteLater();
                const QByteArray bytes = reply->readAll();
                const bool ok = reply->error() == QNetworkReply::NoError;
                if (quiet && !ok)
                    m_gone.insert(name);
                const QString error = reply->errorString();
                QThreadPool::globalInstance()->start([response, bytes, ok, error, file, dir, requestedSize, quiet, name] {
                    const QImage image = ok ? decode(bytes, requestedSize) : QImage();
                    if (quiet && !image.isNull())
                        reportColor(name, image);
                    if (!image.isNull()) { // only real pictures are kept
                        QDir().mkpath(dir);
                        QSaveFile out(file);
                        if (out.open(QIODevice::WriteOnly) && out.write(bytes) == bytes.size())
                            out.commit();
                    }
                    response->finish(image, image.isNull() && !quiet ? (ok ? QStringLiteral("not an image") : error) : QString());
                });
            });
        }, Qt::QueuedConnection);
    });
}
