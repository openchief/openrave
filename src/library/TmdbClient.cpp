#include "TmdbClient.h"
#include "Features.h"

#include "AppHome.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QJSEngine>
#include <QJsonDocument>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QSaveFile>
#include <QThreadPool>
#include <QTimer>
#include <QUrlQuery>

TmdbClient::TmdbClient(QObject *parent) : QObject(parent)
{
    m_net.setTransferTimeout(15000);
}

TmdbClient::~TmdbClient()
{
    QThreadPool::globalInstance()->waitForDone();
}

void TmdbClient::get(const QString &path, const QVariantMap &query, int maxAgeHours, const QJSValue &callback)
{
    get(path, query, maxAgeHours, Done([this, callback](const QVariant &data, const QString &error) { answer(callback, data, error); }));
}

void TmdbClient::get(const QString &path, const QVariantMap &query, int maxAgeHours, Done callback)
{
    // Paths are built by our QML from TMDB ids; anything else isn't a TMDB call.
    static const QRegularExpression valid(QStringLiteral("^[a-z_]+(/[a-z0-9_]+)*$"));
    if (!BuildFeatures::Library || !valid.match(path).hasMatch()) { // built without the library: never contact TMDB
        QTimer::singleShot(0, this, [callback] { callback(QVariant(), QStringLiteral("bad request")); });
        return;
    }

    QUrlQuery q;
    for (auto it = query.constBegin(); it != query.constEnd(); ++it) // QVariantMap is sorted: same query, same file
        q.addQueryItem(it.key(), QString::fromLatin1(QUrl::toPercentEncoding(it.value().toString()))); // it expects encoded text
    QUrl url(QStringLiteral("https://api.themoviedb.org/3/") + path);
    url.setQuery(q);

    // Named by the request without the key, so changing the key keeps the cache.
    const QString dir = AppHome::metadataDir() + QStringLiteral("/api");
    const QString file = dir + QLatin1Char('/')
        + QString::fromLatin1(QCryptographicHash::hash(url.toEncoded(), QCryptographicHash::Sha1).toHex())
        + QStringLiteral(".json");
    const qint64 maxAgeMs = qint64(maxAgeHours) * 3600 * 1000;

    // Asked for again while fresh (a page rebuilt, the same genre list on every page): straight from memory.
    if (const auto hit = m_memory.constFind(file); hit != m_memory.cend() && QDateTime::currentMSecsSinceEpoch() - hit->at < maxAgeMs) {
        QTimer::singleShot(0, this, [callback, data = hit->data] { callback(data, {}); });
        return;
    }
    // Already being fetched: this one waits for the same answer.
    const bool started = m_waiting.contains(file);
    m_waiting[file].append(callback);
    if (started)
        return;

    // Reading and parsing (a dozen of these when a page opens) happen off the main thread.
    QThreadPool::globalInstance()->start([this, file, maxAgeMs] {
        QFile f(file);
        const QFileInfo info(file);
        const bool fresh = info.exists() && info.lastModified().msecsTo(QDateTime::currentDateTime()) < maxAgeMs;
        const QJsonDocument doc = f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()) : QJsonDocument();
        const QVariant data = doc.isObject() ? doc.toVariant() : QVariant();
        const qint64 at = info.exists() ? info.lastModified().toMSecsSinceEpoch() : 0;
        QMetaObject::invokeMethod(this, [this, file, data, fresh, at] { fromDisk(file, data, fresh, at); }, Qt::QueuedConnection);
    });
    m_urls.insert(file, url);
}

// Main thread: what the disk had for a request. Fresh: that's the answer. Else ask TMDB, and keep this copy for when
// it can't be reached.
void TmdbClient::fromDisk(const QString &file, const QVariant &data, bool fresh, qint64 at)
{
    if (fresh && data.isValid())
        return deliver(file, data, {}, at);
    if (m_token.isEmpty())
        return deliver(file, data, tr("Add your TMDB key in Settings."), 0);
    QUrl url = m_urls.value(file);
    QUrlQuery q(url);
    // A v4 read access token is a long JWT; a v3 key is 32 hex characters.
    QNetworkRequest request;
    if (m_token.size() > 40) {
        request.setRawHeader("Authorization", "Bearer " + m_token.toUtf8());
    } else {
        q.addQueryItem(QStringLiteral("api_key"), m_token);
        url.setQuery(q);
    }
    request.setUrl(url);
    request.setRawHeader("Accept", "application/json");
    QNetworkReply *reply = m_net.get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply, file, stale = data] {
        reply->deleteLater();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QString error = status == 200 ? QString()
                              : status == 401 ? tr("TMDB didn't accept the key. Check it in Settings.")
                              : status == 404 ? tr("Not found on TMDB.")
                              : status != 0 ? tr("TMDB answered %1.").arg(status)
                                            : reply->errorString();
        // Parsed once, and saved (QSaveFile syncs to disk), off the main thread.
        QThreadPool::globalInstance()->start([this, file, body = reply->readAll(), error, stale] {
            const QJsonDocument doc = error.isEmpty() ? QJsonDocument::fromJson(body) : QJsonDocument();
            if (doc.isObject()) {
                QDir().mkpath(QFileInfo(file).path());
                QSaveFile out(file);
                if (out.open(QIODevice::WriteOnly) && out.write(body) == body.size())
                    out.commit();
            }
            const QVariant data = doc.isObject() ? doc.toVariant() : QVariant();
            const QString why = doc.isObject() ? QString() : error.isEmpty() ? tr("TMDB sent something unreadable.") : error;
            QMetaObject::invokeMethod(this, [this, file, data, why, stale] {
                // An old copy beats nothing: offline, or TMDB having a bad moment.
                deliver(file, data.isValid() ? data : stale, why, data.isValid() ? QDateTime::currentMSecsSinceEpoch() : 0);
            }, Qt::QueuedConnection);
        });
    });
}

// Main thread: the answer for everyone waiting on this request; a good one is kept in memory (at: when it was fetched).
void TmdbClient::deliver(const QString &file, const QVariant &data, const QString &error, qint64 at)
{
    m_urls.remove(file);
    if (data.isValid() && at > 0) {
        if (m_memory.size() >= MemoryEntries)
            m_memory.erase(std::min_element(m_memory.begin(), m_memory.end(), [](const Kept &a, const Kept &b) { return a.at < b.at; }));
        m_memory.insert(file, {data, at});
    }
    for (const Done &callback : m_waiting.take(file))
        callback(data, error);
}

void TmdbClient::answer(QJSValue callback, const QVariant &data, const QString &error)
{
    QJSEngine *js = qjsEngine(this);
    if (!js || !callback.isCallable())
        return;
    callback.call({data.isValid() ? js->toScriptValue(data) : QJSValue(QJSValue::NullValue), data.isValid() ? QJSValue() : QJSValue(error)});
}
