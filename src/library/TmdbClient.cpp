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
#include <QTimer>
#include <QUrlQuery>

TmdbClient::TmdbClient(QObject *parent) : QObject(parent)
{
    m_net.setTransferTimeout(15000);
}

void TmdbClient::get(const QString &path, const QVariantMap &query, int maxAgeHours, const QJSValue &callback)
{
    // Paths are built by our QML from TMDB ids; anything else isn't a TMDB call.
    static const QRegularExpression valid(QStringLiteral("^[a-z_]+(/[a-z0-9_]+)*$"));
    if (!BuildFeatures::Library || !valid.match(path).hasMatch()) { // built without the library: never contact TMDB
        QTimer::singleShot(0, this, [this, callback] { answer(callback, {}, QStringLiteral("bad request")); });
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
    const QFileInfo cached(file);
    const auto readCache = [file] {
        QFile f(file);
        return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
    };
    if (cached.exists() && cached.lastModified().secsTo(QDateTime::currentDateTime()) < qint64(maxAgeHours) * 3600) {
        const QByteArray json = readCache();
        QTimer::singleShot(0, this, [this, callback, json] { answer(callback, json, {}); }); // always asynchronous
        return;
    }
    if (m_token.isEmpty()) {
        QTimer::singleShot(0, this, [this, callback, json = readCache()] { answer(callback, json, tr("Add your TMDB key in Settings.")); });
        return;
    }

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
    connect(reply, &QNetworkReply::finished, this, [this, reply, callback, file, dir, readCache] {
        reply->deleteLater();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QByteArray body = reply->readAll();
        if (status == 200 && QJsonDocument::fromJson(body).isObject()) {
            QDir().mkpath(dir);
            QSaveFile out(file);
            if (out.open(QIODevice::WriteOnly) && out.write(body) == body.size())
                out.commit();
            answer(callback, body, {});
            return;
        }
        const QString error = status == 401 ? tr("TMDB didn't accept the key. Check it in Settings.")
                              : status == 404 ? tr("Not found on TMDB.")
                              : status != 0 ? tr("TMDB answered %1.").arg(status)
                                            : reply->errorString();
        answer(callback, readCache(), error); // an old copy beats nothing: offline, or TMDB having a bad moment
    });
}

void TmdbClient::answer(QJSValue callback, const QByteArray &json, const QString &error)
{
    QJSEngine *js = qjsEngine(this);
    if (!js || !callback.isCallable())
        return;
    const QJsonDocument doc = QJsonDocument::fromJson(json);
    const QJSValue data = doc.isObject() ? js->toScriptValue(doc.toVariant()) : QJSValue(QJSValue::NullValue);
    callback.call({data, doc.isObject() ? QJSValue() : QJSValue(error)});
}
