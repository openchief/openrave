#include "ArtworkProvider.h"

#include "AppHome.h"
#include "Features.h"
#ifdef OPENRAVE_IPTV
#include "IptvClient.h"
#endif
#include "PublicHost.h"

#include <QDir>
#include <QFile>
#include <QImageReader>
#include <QPainter>
#include <QPainterPath>
#include <QBuffer>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QSaveFile>
#include <QThreadPool>

#include <QMutex>
#include <QPointer>

#include <atomic>

namespace {

constexpr int MaxSide = 8192; // no artwork is bigger; anything that claims to be isn't decoded
constexpr int TransferTimeoutMs = 15000; // a logo host that accepts and then says nothing (common in iptv-org's data)

class ArtResponse : public QQuickImageResponse
{
public:
    QQuickTextureFactory *textureFactory() const override { return QQuickTextureFactory::textureFactoryForImage(m_image); }
    QString errorString() const override { return m_error; }
    // The engine no longer wants it (a tile scrolled away). Qt calls this on its image thread: the hook only posts to
    // the main thread, which acts if the response is still waiting there (it may have been answered meanwhile).
    void cancel() override
    {
        std::function<void()> hook;
        {
            QMutexLocker guard(&m_hookLock);
            hook = std::exchange(m_onCancel, nullptr);
        }
        if (hook)
            hook();
    }
    void setOnCancel(std::function<void()> hook)
    {
        QMutexLocker guard(&m_hookLock);
        m_onCancel = std::move(hook);
    }

    // Exactly once per response: Qt deletes it only after finished, even when the image is no longer wanted.
    void finish(const QImage &image, const QString &error)
    {
        if (m_finished.exchange(true))
            return;
        m_image = image;
        m_error = error;
        emit finished();
    }

private:
    QMutex m_hookLock; // cancel() comes from another thread than the code that sets the hook
    std::function<void()> m_onCancel;
    QImage m_image;
    QString m_error;
    std::atomic<bool> m_finished = false;
};

#ifdef OPENRAVE_IPTV
// An IPTV logo's tile colour (IptvCatalog::tileColor), kept by IptvClient. Worked out once per logo, off the main
// thread, and saved beside it, so scrolling back over tiles doesn't analyse the same picture again.
void reportColor(const QString &channelId, const QString &file, const QImage &image)
{
    QColor color;
    if (QFile saved(file + QStringLiteral(".color")); saved.open(QIODevice::ReadOnly))
        color = QColor::fromString(QString::fromLatin1(saved.read(16)).trimmed());
    if (!color.isValid()) {
        color = IptvCatalog::tileColor(image);
        QSaveFile out(file + QStringLiteral(".color"));
        if (color.isValid() && out.open(QIODevice::WriteOnly) && out.write(color.name().toLatin1()) > 0)
            out.commit();
    }
    QMetaObject::invokeMethod(IptvClient::instance(), [channelId, color] { IptvClient::instance()->setLogoColor(channelId, color); },
                              Qt::QueuedConnection);
}
#endif

// The picture cut to exactly `size` (cropped to fill, from the middle) with its corners rounded: a card's whole look in
// one texture, so QML needs no mask and no offscreen passes per picture (RoundImage.qml).
QImage rounded(const QImage &image, const QSize &size, int radius)
{
    if (image.isNull() || !size.isValid())
        return image;
    const QImage fill = image.size() == size ? image : image.scaled(size, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
    QImage out(size, QImage::Format_ARGB32_Premultiplied);
    out.fill(Qt::transparent);
    QPainter p(&out);
    p.setRenderHint(QPainter::Antialiasing);
    QPainterPath corners;
    corners.addRoundedRect(QRectF(QPointF(0, 0), size), radius, radius);
    p.setClipPath(corners);
    p.drawImage(QPoint(0, 0), fill, QRect((fill.width() - size.width()) / 2, (fill.height() - size.height()) / 2, size.width(), size.height()));
    return out;
}

// Decodes at the size QML asked for (sourceSize), so a 4K backdrop on a small card costs a small texture.
// rasterOnly: a channel logo from any host, which only gets the plain picture formats, not every Qt image plugin.
// radius >= 0: cropped to exactly the requested size and rounded (rounded() above).
QImage decode(const QByteArray &bytes, const QSize &requested, bool rasterOnly, int radius = -1)
{
    QBuffer buffer;
    buffer.setData(bytes);
    QImageReader reader(&buffer);
    reader.setAutoTransform(true);
    if (rasterOnly && !QList<QByteArray>{"png", "jpeg", "jpg", "webp"}.contains(reader.format()))
        return {};
    const QSize full = reader.size();
    if (full.width() > MaxSide || full.height() > MaxSide)
        return {};
    if (radius >= 0 && full.isValid() && requested.isValid()) {
        const QSize cover = full.scaled(requested, Qt::KeepAspectRatioByExpanding);
        if (cover.width() < full.width())
            reader.setScaledSize(cover); // the decoder scales down for free; rounded() only crops then
        return rounded(reader.read(), requested, radius);
    }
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

#ifdef OPENRAVE_IPTV
    // IPTV channel logos (IptvClient): iptv/<channel id>, from whatever host iptv-org lists, saved by the channel id.
    static const QRegularExpression iptv(QStringLiteral("^iptv/([A-Za-z0-9][A-Za-z0-9_.-]{0,99})$"));
    if (const auto m = iptv.match(id); m.hasMatch()) {
        const QString channel = m.captured(1);
        QMetaObject::invokeMethod(&m_net, [this, response, channel, requestedSize] { fetchLogo(response, channel, requestedSize); },
                                  Qt::QueuedConnection);
        return response;
    }
#endif

#ifdef OPENRAVE_MOVIES
    // The id becomes a file name: TMDB paths only (letters and digits), known kinds and sizes, never "..". A
    // round<r>/ in front: cropped to the requested size, corners rounded by r pixels (RoundImage.qml).
    static const QRegularExpression valid(QStringLiteral("^(?:round([0-9]{1,3})/)?(title|person|still)/(w[0-9]{2,4}|h[0-9]{2,4}|original)/([A-Za-z0-9]+\\.(jpg|png|svg))$"));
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
    fetch(response, AppHome::metadataDir() + QLatin1Char('/') + folders.value(m.captured(2)),
          m.captured(3) + QLatin1Char('_') + m.captured(4),
          QUrl(QStringLiteral("https://image.tmdb.org/t/p/%1/%2").arg(m.captured(3), m.captured(4))), requestedSize, false,
          m.captured(1).isEmpty() ? -1 : m.captured(1).toInt());
    return response;
#else
    Q_UNUSED(id) Q_UNUSED(requestedSize)
    response->finish({}, QStringLiteral("bad artwork id"));
    return response;
#endif
}

ArtworkProvider::~ArtworkProvider()
{
    QThreadPool::globalInstance()->waitForDone(); // nothing left that could reach m_net once it's gone
}

#ifdef OPENRAVE_IPTV
// Main thread. A logo already on disk is served from there, catalogue or not. Otherwise its address comes from the
// catalogue, which may still be loading (Favourites opened first): then this waits for it instead of finishing empty.
void ArtworkProvider::fetchLogo(QQuickImageResponse *response, const QString &channel, const QSize &requestedSize)
{
    const QString dir = AppHome::metadataDir() + QStringLiteral("/iptv");
    IptvClient *iptv = IptvClient::instance();
    const QString url = iptv->logoUrl(channel);
    if (url.isEmpty() && !QFile::exists(dir + QLatin1Char('/') + channel)
        && iptv->status() != QLatin1String("ready") && iptv->status() != QLatin1String("error")) {
        auto *wait = new QObject(&m_net);
        QObject::connect(iptv, &IptvClient::statusChanged, wait, [this, wait, response, channel, requestedSize] {
            const QString status = IptvClient::instance()->status();
            if (status != QLatin1String("ready") && status != QLatin1String("error"))
                return;
            wait->deleteLater();
            fetchLogo(response, channel, requestedSize);
        });
        static_cast<ArtResponse *>(response)->setOnCancel([this, wait = QPointer<QObject>(wait), response] {
            QMetaObject::invokeMethod(&m_net, [wait, response] {
                if (!wait)
                    return; // the catalogue came first: the logo is on its way, and answers the response itself
                delete wait;
                static_cast<ArtResponse *>(response)->finish({}, {});
            }, Qt::QueuedConnection);
        });
        iptv->load(); // does nothing if it's already loading
        return;
    }
    fetch(response, dir, channel, QUrl(url), requestedSize, true);
}
#endif

// From <dir>/<name> if it's there, else downloaded from url and saved there (only if it's a real picture).
void ArtworkProvider::fetch(QQuickImageResponse *r, const QString &dir, const QString &name, const QUrl &url, const QSize &requestedSize,
                            bool quiet, int radius)
{
    auto *response = static_cast<ArtResponse *>(r);
    response->setOnCancel(nullptr);
    const QString file = dir + QLatin1Char('/') + name;
    QThreadPool::globalInstance()->start([this, response, file, dir, url, requestedSize, quiet, name, radius] {
        QFile cached(file);
        if (cached.open(QIODevice::ReadOnly)) {
            const QImage image = decode(cached.readAll(), requestedSize, quiet, radius);
            if (!image.isNull()) {
#ifdef OPENRAVE_IPTV
                if (quiet)
                    reportColor(name, file, image);
#endif
                response->finish(image, {});
                return;
            }
        }
        if (url.isEmpty()) { // nothing on disk and none listed: quietly nothing
            response->finish({}, {});
            return;
        }
        // Not on disk yet: download on the main thread (where m_net lives), then decode and save off it.
        QMetaObject::invokeMethod(&m_net, [this, response, file, dir, url, requestedSize, quiet, name, radius] {
            if (quiet && m_gone.contains(name)) { // a dead logo: a tile scrolled back into view doesn't ask again
                response->finish({}, {});
                return;
            }
            // Asked again (another size) while it downloads: waits for the same download.
            const bool started = m_inflight.contains(url);
            m_inflight[url].append({response, requestedSize, radius});
            response->setOnCancel([this, response, url] {
                QMetaObject::invokeMethod(&m_net, [this, response, url] {
                    // Still waiting? Only then is it ours to answer (once decoding starts, finishWaiting answers it).
                    QList<Waiter> &waiting = m_inflight[url];
                    if (waiting.removeIf([response](const Waiter &w) { return w.response == response; }) == 0)
                        return;
                    static_cast<ArtResponse *>(response)->finish({}, {});
                    if (waiting.isEmpty() && m_replies.value(url))
                        m_replies.value(url)->abort(); // nobody wants it any more
                }, Qt::QueuedConnection);
            });
            if (started)
                return;
            // A channel logo, from any broadcaster's host: only a public one (PublicHost.h), since nobody clicked it.
            const auto get = [this, file, dir, url, quiet, name](bool ok) {
                if (!ok)
                    return finishWaiting(url, {}, file, dir, quiet, name, false, QStringLiteral("not a public host"));
                if (m_inflight.value(url).isEmpty()) { // all cancelled while the host was checked
                    m_inflight.remove(url);
                    return;
                }
                QNetworkRequest request(url);
                request.setTransferTimeout(TransferTimeoutMs);
                if (quiet) { // some logo hosts fail over HTTP/2, as the stream checks found
                    request.setAttribute(QNetworkRequest::Http2AllowedAttribute, false);
                    PublicHost::guardRedirects(request);
                }
                QNetworkReply *reply = m_net.get(request);
                m_replies.insert(url, reply);
                if (quiet)
                    PublicHost::guardRedirects(reply);
                QObject::connect(reply, &QNetworkReply::downloadProgress, reply, [reply](qint64 received) {
                    if (received > 16 * 1024 * 1024) // no picture here is this big: don't hold whatever a host sends
                        reply->abort();
                });
                QObject::connect(reply, &QNetworkReply::finished, reply, [this, reply, file, dir, url, quiet, name] {
                    reply->deleteLater();
                    m_replies.remove(url);
                    const bool ok = reply->error() == QNetworkReply::NoError;
                    finishWaiting(url, ok ? reply->readAll() : QByteArray(), file, dir, quiet, name, ok, reply->errorString());
                });
            };
            if (quiet)
                PublicHost::check(url, &m_net, get);
            else
                get(true);
        }, Qt::QueuedConnection);
    });
}

// Main thread: a download is done (or refused); decode it for everyone waiting, off the main thread, and keep it.
void ArtworkProvider::finishWaiting(const QUrl &url, const QByteArray &bytes, const QString &file, const QString &dir, bool quiet,
                                    const QString &name, bool ok, const QString &error)
{
    const QList<Waiter> waiting = m_inflight.take(url);
    for (const Waiter &w : waiting)
        static_cast<ArtResponse *>(w.response)->setOnCancel(nullptr); // decoding now: too late to cancel
    if (quiet && !ok)
        m_gone.insert(name);
    QThreadPool::globalInstance()->start([waiting, bytes, ok, error, file, dir, quiet, name] {
        bool saved = false;
        for (const Waiter &w : waiting) {
            const QImage image = ok ? decode(bytes, w.size, quiet, w.radius) : QImage();
            if (!image.isNull() && !saved) { // only real pictures are kept
                saved = true;
                QDir().mkpath(dir);
                QSaveFile out(file);
                if (out.open(QIODevice::WriteOnly) && out.write(bytes) == bytes.size())
                    out.commit();
#ifdef OPENRAVE_IPTV
                if (quiet)
                    reportColor(name, file, image);
#endif
            }
            static_cast<ArtResponse *>(w.response)->finish(image, image.isNull() && !quiet ? (ok ? QStringLiteral("not an image") : error) : QString());
        }
    });
}
