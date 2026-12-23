#include "ArtworkProvider.h"

#include "AppHome.h"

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
    const QString dir = AppHome::metadataDir() + QLatin1Char('/') + folders.value(m.captured(1));
    const QString file = dir + QLatin1Char('/') + m.captured(2) + QLatin1Char('_') + m.captured(3);
    const QUrl url(QStringLiteral("https://image.tmdb.org/t/p/%1/%2").arg(m.captured(2), m.captured(3)));

    QThreadPool::globalInstance()->start([this, response, file, dir, url, requestedSize] {
        QFile cached(file);
        if (cached.open(QIODevice::ReadOnly)) {
            const QImage image = decode(cached.readAll(), requestedSize);
            if (!image.isNull()) {
                response->finish(image, {});
                return;
            }
        }
        // Not on disk yet: download on the main thread (where m_net lives), then decode and save off it.
        QMetaObject::invokeMethod(&m_net, [this, response, file, dir, url, requestedSize] {
            QNetworkReply *reply = m_net.get(QNetworkRequest(url));
            QObject::connect(reply, &QNetworkReply::finished, reply, [reply, response, file, dir, requestedSize] {
                reply->deleteLater();
                const QByteArray bytes = reply->readAll();
                const bool ok = reply->error() == QNetworkReply::NoError;
                const QString error = reply->errorString();
                QThreadPool::globalInstance()->start([response, bytes, ok, error, file, dir, requestedSize] {
                    const QImage image = ok ? decode(bytes, requestedSize) : QImage();
                    if (!image.isNull()) { // only real pictures are kept
                        QDir().mkpath(dir);
                        QSaveFile out(file);
                        if (out.open(QIODevice::WriteOnly) && out.write(bytes) == bytes.size())
                            out.commit();
                    }
                    response->finish(image, image.isNull() ? (ok ? QStringLiteral("not an image") : error) : QString());
                });
            });
        }, Qt::QueuedConnection);
    });
    return response;
}
