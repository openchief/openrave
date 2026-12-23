#pragma once

#include <QCollator>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QStringList>
#include <QUrl>

#include <algorithm>

// iptv-org's channel catalogue (https://github.com/iptv-org/api, CC0), joined into what the IPTV page shows: each
// channel with its logo, country and streams. Closed, NSFW and blocklisted channels are left out, and so are streams
// that aren't http(s). A channel without streams stays in the list, shown as unavailable (like iptv-org's own site).
struct IptvStream
{
    QString title, url, referrer, userAgent, quality, feed;
    QStringList labels; // "Geo-blocked", "Not 24/7"
};

struct IptvChannel
{
    QString id, name, altName, country, countryName, flag, logo;
    QStringList categories;
    QList<IptvStream> streams;
    int feeds = 0; // feeds that have a stream
};

struct IptvCatalog
{
    QList<IptvChannel> channels; // by country name, then channel name
    QList<std::pair<QString, QString>> categories; // id, name: those the channels use, by name

    static QJsonArray array(const QByteArray &json) { return QJsonDocument::fromJson(json).array(); }

    static IptvCatalog build(const QByteArray &channelsJson, const QByteArray &streamsJson, const QByteArray &logosJson,
                             const QByteArray &countriesJson, const QByteArray &categoriesJson,
                             const QByteArray &blocklistJson)
    {
        QSet<QString> blocked;
        for (const QJsonValue &v : array(blocklistJson))
            blocked.insert(v[QLatin1String("channel")].toString());

        QHash<QString, std::pair<QString, QString>> countries; // code -> name, flag
        for (const QJsonValue &v : array(countriesJson))
            countries.insert(v[QLatin1String("code")].toString(),
                             {v[QLatin1String("name")].toString(), v[QLatin1String("flag")].toString()});

        QHash<QString, QString> categoryNames;
        for (const QJsonValue &v : array(categoriesJson))
            categoryNames.insert(v[QLatin1String("id")].toString(), v[QLatin1String("name")].toString());

        // Logo: the channel's own (not one feed's) first, one still in use, then the biggest.
        QHash<QString, std::pair<int, QString>> logos; // channel -> score, url
        for (const QJsonValue &v : array(logosJson)) {
            const QString url = v[QLatin1String("url")].toString();
            if (!web(url))
                continue;
            const int score = (v[QLatin1String("feed")].isString() ? 0 : 1 << 30) + (v[QLatin1String("in_use")].toBool() ? 1 << 29 : 0)
                + std::min(v[QLatin1String("width")].toInt(), (1 << 28) - 1);
            auto &best = logos[v[QLatin1String("channel")].toString()];
            if (best.second.isEmpty() || score > best.first)
                best = {score, url};
        }

        QHash<QString, QList<IptvStream>> streams;
        for (const QJsonValue &v : array(streamsJson)) {
            IptvStream s;
            s.url = v[QLatin1String("url")].toString();
            if (!web(s.url))
                continue;
            s.title = v[QLatin1String("title")].toString();
            s.referrer = v[QLatin1String("referrer")].toString();
            s.userAgent = v[QLatin1String("user_agent")].toString();
            s.quality = v[QLatin1String("quality")].toString();
            s.feed = v[QLatin1String("feed")].toString();
            for (const QJsonValue &l : v[QLatin1String("labels")].toArray())
                s.labels << l.toString();
            streams[v[QLatin1String("channel")].toString()] << s;
        }

        IptvCatalog out;
        QSet<QString> usedCategories;
        for (const QJsonValue &v : array(channelsJson)) {
            IptvChannel c;
            c.id = v[QLatin1String("id")].toString();
            if (c.id.isEmpty() || blocked.contains(c.id) || v[QLatin1String("is_nsfw")].toBool()
                || v[QLatin1String("closed")].isString())
                continue;
            c.name = v[QLatin1String("name")].toString(c.id);
            c.altName = v[QLatin1String("alt_names")].toArray().first().toString();
            c.country = v[QLatin1String("country")].toString();
            const auto country = countries.value(c.country, {c.country, QString()});
            c.countryName = country.first.isEmpty() ? QStringLiteral("Unknown") : country.first;
            c.flag = country.second;
            for (const QJsonValue &cat : v[QLatin1String("categories")].toArray()) {
                c.categories << cat.toString();
                usedCategories.insert(cat.toString());
            }
            c.logo = logos.value(c.id).second;
            c.streams = streams.value(c.id);
            QSet<QString> feeds;
            for (const IptvStream &s : c.streams)
                feeds.insert(s.feed); // "" is the channel's main feed
            c.feeds = int(feeds.size());
            out.channels << c;
        }
        QCollator natural; // "1TV" before "11 TV", as on iptv-org's site
        natural.setNumericMode(true);
        natural.setCaseSensitivity(Qt::CaseInsensitive);
        std::sort(out.channels.begin(), out.channels.end(), [&natural](const IptvChannel &a, const IptvChannel &b) {
            const int byCountry = natural.compare(a.countryName, b.countryName);
            return byCountry != 0 ? byCountry < 0 : natural.compare(a.name, b.name) < 0;
        });
        for (const QString &id : usedCategories)
            out.categories.append({id, categoryNames.value(id, id)});
        std::sort(out.categories.begin(), out.categories.end(),
                  [](const auto &a, const auto &b) { return a.second.compare(b.second, Qt::CaseInsensitive) < 0; });
        return out;
    }

    // A channel's status from its streams' checks (IptvClient): "online" if one works, "limited" if none works but all
    // are marked geo-blocked or not 24/7 (they may work elsewhere, or later), "offline" if all failed, "" while not all
    // are known, "none" with no streams. states: per stream, "online", "offline" or "" (not checked yet).
    static QString channelState(const QList<IptvStream> &streams, const QStringList &states)
    {
        if (streams.isEmpty())
            return QStringLiteral("none");
        bool unknown = false, limited = true;
        for (int i = 0; i < streams.size(); ++i) {
            const QString s = states.value(i);
            if (s == QLatin1String("online"))
                return QStringLiteral("online");
            unknown = unknown || s.isEmpty();
            limited = limited && !streams[i].labels.isEmpty();
        }
        return unknown ? QString() : limited ? QStringLiteral("limited") : QStringLiteral("offline");
    }

    // A check's answer: a 200 with an HLS playlist, or with video, is a working stream.
    static bool looksLive(int httpStatus, const QByteArray &contentType, const QByteArray &firstBytes)
    {
        if (httpStatus != 200)
            return false;
        if (firstBytes.trimmed().startsWith("#EXTM3U"))
            return true;
        const QByteArray type = contentType.toLower();
        return type.startsWith("video/") || type.contains("mp2t") || type.contains("mpegurl") || type.startsWith("audio/")
            || (!firstBytes.isEmpty() && firstBytes.at(0) == 0x47); // an MPEG-TS sync byte
    }

    // Stream and logo URLs: http or https only (many IPTV hosts have no https), nothing local or odd.
    static bool web(const QString &url)
    {
        const QUrl u(url);
        return u.isValid() && !u.host().isEmpty() && (u.scheme() == QLatin1String("https") || u.scheme() == QLatin1String("http"));
    }
};
