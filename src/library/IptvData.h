#pragma once

#include <QCollator>
#include <QColor>
#include <QHash>
#include <QImage>

#include <cmath>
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
    QHash<QString, int> byId; // channel id -> index in channels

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
        for (int i = 0; i < out.channels.size(); ++i)
            out.byId.insert(out.channels[i].id, i);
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

    // The stream to play by default: the highest quality ("1080p" over "720p") among those checked as working, else
    // among those not checked yet; never one checked as dead (then the first). states as for channelState.
    static int bestStream(const QList<IptvStream> &streams, const QStringList &states)
    {
        const auto height = [](const QString &quality) { return quality.left(quality.indexOf(QLatin1Char('p'))).toInt(); };
        for (const QString &wanted : {QStringLiteral("online"), QString()}) {
            int best = -1;
            for (int i = 0; i < streams.size(); ++i)
                if (states.value(i) == wanted && (best < 0 || height(streams[i].quality) > height(streams[best].quality)))
                    best = i;
            if (best >= 0)
                return best;
        }
        return 0;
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

    // A tile colour for a logo that keeps the logo clearly visible. A logo with its own solid background (an opaque,
    // even border) gets that background, so the tile reads as the logo. A logo on transparency gets whichever of a pale
    // or deep tint of its hue, or near-white or near-black, its least visible parts contrast with best.
    static QColor tileColor(const QImage &source)
    {
        if (source.isNull())
            return {};
        const QImage img = source.convertToFormat(QImage::Format_ARGB32).scaled(48, 48, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        const int w = img.width(), h = img.height();
        // The border: the logo's own background, if it has one.
        QList<QColor> border;
        for (int x = 0; x < w; ++x)
            border << img.pixelColor(x, 0) << img.pixelColor(x, h - 1);
        for (int y = 1; y < h - 1; ++y)
            border << img.pixelColor(0, y) << img.pixelColor(w - 1, y);
        double r = 0, g = 0, b = 0;
        int opaque = 0;
        for (const QColor &c : border)
            if (c.alpha() > 230) { r += c.redF(); g += c.greenF(); b += c.blueF(); ++opaque; }
        if (opaque > 0 && opaque >= border.size() * 9 / 10) {
            const QColor mean = QColor::fromRgbF(float(r / opaque), float(g / opaque), float(b / opaque));
            double spread = 0;
            for (const QColor &c : border)
                if (c.alpha() > 230)
                    spread += std::abs(c.redF() - mean.redF()) + std::abs(c.greenF() - mean.greenF()) + std::abs(c.blueF() - mean.blueF());
            if (spread / opaque < 0.15) // one even colour all round
                return mean;
        }
        // On transparency: measure how well the logo's least visible parts (the worst tenth of its pixels) stand out, by
        // contrast ratio, from a pale and a deep tint of its hue, and from near-white and near-black. A tint that
        // reaches Legible wins (its own colour, as long as the logo still reads); else whichever tile reads best.
        const auto lum = [](const QColor &c) { // relative luminance, as contrast ratios use it
            const auto lin = [](float v) { return v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f); };
            return 0.2126f * lin(c.redF()) + 0.7152f * lin(c.greenF()) + 0.0722f * lin(c.blueF());
        };
        QList<float> logo; // the luminance of each opaque pixel
        double hr = 0, hg = 0, hb = 0;
        int colourful = 0;
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                const QColor c = img.pixelColor(x, y);
                if (c.alpha() < 128)
                    continue;
                logo << lum(c);
                if (c.hsvSaturationF() > 0.3 && c.valueF() > 0.2) { hr += c.redF(); hg += c.greenF(); hb += c.blueF(); ++colourful; }
            }
        }
        constexpr float Legible = 2.5f;
        QList<std::pair<QColor, bool>> tiles{{QColor(0xf0, 0xf0, 0xf0), false}, {QColor(0x1c, 0x1c, 0x1c), false}}; // tinted?
        if (colourful >= 8) {
            const float hue = std::max(0.f, QColor::fromRgbF(float(hr / colourful), float(hg / colourful), float(hb / colourful)).hsvHueF());
            tiles << std::pair{QColor::fromHsvF(hue, 0.10f, 0.95f), true} << std::pair{QColor::fromHsvF(hue, 0.55f, 0.30f), true};
        }
        if (logo.isEmpty())
            return tiles.first().first;
        QColor best, bestTint;
        float bestScore = -1, bestTintScore = -1;
        for (const auto &[tile, tinted] : tiles) {
            const float t = lum(tile);
            QList<float> ratios;
            for (float l : logo)
                ratios << (std::max(l, t) + 0.05f) / (std::min(l, t) + 0.05f);
            std::nth_element(ratios.begin(), ratios.begin() + ratios.size() / 10, ratios.end());
            const float score = ratios[ratios.size() / 10];
            if (score > bestScore) { bestScore = score; best = tile; }
            if (tinted && score > bestTintScore) { bestTintScore = score; bestTint = tile; }
        }
        return bestTintScore >= Legible ? bestTint : best;
    }

    // Stream and logo URLs: http or https only (many IPTV hosts have no https), nothing local or odd.
    static bool web(const QString &url)
    {
        const QUrl u(url);
        return u.isValid() && !u.host().isEmpty() && (u.scheme() == QLatin1String("https") || u.scheme() == QLatin1String("http"));
    }
};
