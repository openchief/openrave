#pragma once

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>
#include <QVariantMap>

// Favourites as saved in <home>/favorites.json (Favorites.h): a list, newest first, of
// { kind: "movie" | "tv" | "channel", id, added (ms), ...what's shown of it }. What's shown is kept so the page opens
// offline and without a TMDB key: a title's TMDB result fields, a channel's name and country.
namespace FavoritesData {

inline bool validKind(const QString &kind)
{
    return kind == QLatin1String("movie") || kind == QLatin1String("tv") || kind == QLatin1String("channel");
}

// A TMDB id (digits) or an iptv-org channel id (e.g. CGTN.cn).
inline bool validId(const QString &kind, const QString &id)
{
    static const QRegularExpression tmdb(QStringLiteral("^[0-9]{1,12}$"));
    static const QRegularExpression channel(QStringLiteral("^[A-Za-z0-9][A-Za-z0-9_.-]{0,99}$"));
    return (kind == QLatin1String("channel") ? channel : tmdb).match(id).hasMatch();
}

// The entry to save: only the fields the page shows, as text or numbers; nothing else from the page's data.
inline QVariantMap entry(const QString &kind, const QString &id, const QVariantMap &info, qint64 added)
{
    if (!validKind(kind) || !validId(kind, id))
        return {};
    static const QStringList title{QStringLiteral("title"), QStringLiteral("name"), QStringLiteral("backdrop_path"),
                                   QStringLiteral("poster_path"), QStringLiteral("overview"), QStringLiteral("release_date"),
                                   QStringLiteral("first_air_date"), QStringLiteral("vote_average")};
    static const QStringList channel{QStringLiteral("name"), QStringLiteral("countryName"), QStringLiteral("flag")};
    QVariantMap out{{QStringLiteral("kind"), kind}, {QStringLiteral("id"), id}, {QStringLiteral("added"), added}};
    for (const QString &key : kind == QLatin1String("channel") ? channel : title) {
        const QVariant v = info.value(key);
        if (v.typeId() == QMetaType::Double || v.typeId() == QMetaType::Int || v.typeId() == QMetaType::LongLong)
            out.insert(key, v.toDouble());
        else if (v.typeId() == QMetaType::QString && !v.toString().isEmpty())
            out.insert(key, v.toString().left(2000));
    }
    return out;
}

// The saved list, read back: entries that don't check out are dropped, as are repeats (the first, newest, stays).
inline QVariantList read(const QByteArray &json)
{
    QVariantList out;
    QSet<QString> seen;
    for (const QJsonValue &v : QJsonDocument::fromJson(json).array()) {
        const QVariantMap m = v.toObject().toVariantMap();
        const QString kind = m.value(QStringLiteral("kind")).toString(), id = m.value(QStringLiteral("id")).toString();
        const QVariantMap e = entry(kind, id, m, m.value(QStringLiteral("added")).toLongLong());
        if (!e.isEmpty() && !seen.contains(kind + QLatin1Char('/') + id)) {
            seen.insert(kind + QLatin1Char('/') + id);
            out.append(e);
        }
    }
    return out;
}

inline QByteArray write(const QVariantList &items)
{
    return QJsonDocument(QJsonArray::fromVariantList(items)).toJson(QJsonDocument::Indented);
}

} // namespace FavoritesData
