// Checks IptvCatalog::build: closed, NSFW and blocklisted channels are left out, streams that aren't http(s) are
// dropped, each channel gets its best logo, its streams and feed count, and the list is ordered by country, then name.
// Run with ctest.
#include "IptvData.h"
#include "PublicHost.h"

#include <cstdio>

static int failures = 0;

static void expect(bool ok, const char *what)
{
    if (ok)
        return;
    ++failures;
    std::printf("FAIL %s\n", what);
}

int main()
{
    const QByteArray channels = R"([
        {"id": "Zed.af", "name": "Zed TV", "alt_names": ["Zed"], "country": "AF", "categories": ["news"], "is_nsfw": false, "closed": null},
        {"id": "Alpha.af", "name": "alpha", "alt_names": [], "country": "AF", "categories": ["music"], "is_nsfw": false, "closed": null},
        {"id": "Old.af", "name": "Old", "alt_names": [], "country": "AF", "categories": [], "is_nsfw": false, "closed": "2020-01-01"},
        {"id": "Adult.af", "name": "Adult", "alt_names": [], "country": "AF", "categories": [], "is_nsfw": true, "closed": null},
        {"id": "Gone.af", "name": "Gone", "alt_names": [], "country": "AF", "categories": [], "is_nsfw": false, "closed": null},
        {"id": "Bee.al", "name": "Bee", "alt_names": [], "country": "AL", "categories": ["news"], "is_nsfw": false, "closed": null},
        {"id": "Nowhere.xx", "name": "Nowhere", "alt_names": [], "country": "XX", "categories": [], "is_nsfw": false, "closed": null}
    ])";
    const QByteArray streams = R"([
        {"channel": "Zed.af", "feed": null, "title": "Zed TV", "url": "http://example.com/zed.m3u8", "referrer": "https://zed.af/", "user_agent": null, "quality": "720p", "labels": ["Not 24/7"]},
        {"channel": "Zed.af", "feed": "SD", "title": "Zed TV SD", "url": "https://example.com/zed-sd.m3u8", "referrer": null, "user_agent": "UA/1", "quality": null, "labels": []},
        {"channel": "Zed.af", "feed": "SD", "title": "Zed TV SD 2", "url": "https://example.com/zed-sd2.m3u8", "referrer": null, "user_agent": null, "quality": null, "labels": []},
        {"channel": "Zed.af", "feed": null, "title": "local", "url": "file:///etc/passwd", "referrer": null, "user_agent": null, "quality": null, "labels": []},
        {"channel": "Bee.al", "feed": null, "title": "Bee", "url": "rtmp://example.com/bee", "referrer": null, "user_agent": null, "quality": null, "labels": []}
    ])";
    const QByteArray logos = R"j([
        {"channel": "Zed.af", "feed": "SD", "in_use": true, "width": 1000, "url": "https://img.test/feed.png"},
        {"channel": "Zed.af", "feed": null, "in_use": false, "width": 900, "url": "https://img.test/old.png"},
        {"channel": "Zed.af", "feed": null, "in_use": true, "width": 100, "url": "https://img.test/zed.png"},
        {"channel": "Zed.af", "feed": null, "in_use": true, "width": 200, "url": "javascript:alert(1)"}
    ])j";
    const QByteArray countries = R"([{"code": "AF", "name": "Afghanistan", "flag": "🇦🇫"}, {"code": "AL", "name": "Albania", "flag": "🇦🇱"}])";
    const QByteArray categories = R"([{"id": "news", "name": "News"}, {"id": "music", "name": "Music"}, {"id": "kids", "name": "Kids"}])";
    const QByteArray blocklist = R"([{"channel": "Gone.af", "reason": "dmca", "ref": "https://example.com"}])";

    const IptvCatalog c = IptvCatalog::build(channels, streams, logos, countries, categories, blocklist);
    QStringList ids;
    for (const IptvChannel &ch : c.channels)
        ids << ch.id;
    expect(ids == QStringList({"Alpha.af", "Zed.af", "Bee.al", "Nowhere.xx"}), "closed, NSFW and blocklisted out; by country, then name");

    const IptvChannel &zed = c.channels[1];
    expect(zed.streams.size() == 3, "file:// streams are dropped");
    expect(zed.feeds == 2, "feeds: the main one and SD");
    expect(zed.streams[0].referrer == "https://zed.af/" && zed.streams[0].labels == QStringList{"Not 24/7"}, "referrer and labels");
    expect(zed.streams[1].userAgent == "UA/1", "user agent");
    expect(zed.logo == "https://img.test/zed.png", "logo: the channel's own, in use, before a feed's or an old one");
    expect(zed.altName == "Zed" && zed.countryName == "Afghanistan" && zed.flag == "🇦🇫", "names and country");

    expect(c.channels[2].streams.isEmpty() && c.channels[2].feeds == 0, "rtmp streams are dropped: no stream left");
    expect(c.channels[0].logo.isEmpty(), "no logo listed: none");
    expect(c.channels[3].countryName == "XX", "an unknown country keeps its code");

    QStringList used;
    for (const auto &[id, name] : c.categories)
        used << name;
    expect(used == QStringList({"Music", "News"}), "categories: only those used, by name");

    expect(IptvCatalog::web("http://a.test/x") && IptvCatalog::web("https://a.test/x"), "http and https are fine");
    expect(!IptvCatalog::web("ftp://a.test/x") && !IptvCatalog::web("http:///x") && !IptvCatalog::web(""), "nothing else");

    // The built catalogue kept as bytes reads back the same, and anything else is refused.
    IptvCatalog back;
    expect(IptvCatalog::fromBytes(c.toBytes(), &back), "catalogue bytes read back");
    expect(back.channels.size() == c.channels.size() && back.categories == c.categories && back.byId == c.byId, "same channels and categories");
    for (int i = 0; i < c.channels.size(); ++i) {
        const IptvChannel &a = c.channels[i], &b = back.channels[i];
        expect(a.id == b.id && a.name == b.name && a.logo == b.logo && a.categories == b.categories && a.feeds == b.feeds
               && a.streams.size() == b.streams.size(), "a channel reads back whole");
        for (int j = 0; j < a.streams.size(); ++j)
            expect(a.streams[j].url == b.streams[j].url && a.streams[j].labels == b.streams[j].labels
                   && a.streams[j].referrer == b.streams[j].referrer, "a stream reads back whole");
    }
    expect(!IptvCatalog::fromBytes("not a catalogue", &back) && !IptvCatalog::fromBytes(c.toBytes().chopped(3), &back), "junk is refused");

    // Automatic requests (checks, logos) only go to public hosts.
    for (const char *local : {"localhost", "printer.local", "router.lan", "127.0.0.1", "10.0.0.8", "192.168.1.1", "172.16.4.2",
                              "169.254.1.1", "100.64.0.1", "0.0.0.0", "::1", "fe80::1", "fd00::2", "app.localhost", "nas"})
        expect(!PublicHost::name(local), QStringLiteral("local host refused: %1").arg(local).toStdString().c_str());
    for (const char *open : {"iptv-org.github.io", "8.8.8.8", "2001:4860:4860::8888", "cdn.example.com"})
        expect(PublicHost::name(open), QStringLiteral("public host allowed: %1").arg(open).toStdString().c_str());

    // Natural order: "1TV" before "11 TV".
    const IptvCatalog n = IptvCatalog::build(R"([{"id": "a", "name": "11 TV", "country": "AF"}, {"id": "b", "name": "1TV", "country": "AF"}])",
                                             "[]", "[]", countries, "[]", "[]");
    expect(n.channels.size() == 2 && n.channels[0].name == "1TV", "numbers sort naturally");

    // A channel's state from its streams' checks.
    IptvStream plain, geo;
    geo.labels = QStringList{"Geo-blocked"};
    expect(IptvCatalog::channelState({}, {}) == "none", "no streams: none");
    expect(IptvCatalog::channelState({plain, plain}, {"offline", "online"}) == "online", "one working: online");
    expect(IptvCatalog::channelState({plain, plain}, {"offline", ""}).isEmpty(), "one still unchecked: not known yet");
    expect(IptvCatalog::channelState({plain, plain}, {"offline", "offline"}) == "offline", "all dead: offline");
    expect(IptvCatalog::channelState({geo, geo}, {"offline", "offline"}) == "limited", "dead but geo-blocked: limited");
    expect(IptvCatalog::channelState({geo, plain}, {"offline", "offline"}) == "offline", "one unlabelled dead stream: offline");

    // What a check counts as a working stream.
    expect(IptvCatalog::looksLive(200, "application/vnd.apple.mpegurl", "#EXTM3U\n#EXT-X-VERSION:3"), "an HLS playlist");
    expect(IptvCatalog::looksLive(200, "text/plain", "\n#EXTM3U"), "a playlist served as text");
    expect(IptvCatalog::looksLive(200, "video/mp2t", "x"), "MPEG-TS by type");
    expect(IptvCatalog::looksLive(200, "application/octet-stream", QByteArray(1, 0x47)), "MPEG-TS by its sync byte");
    expect(!IptvCatalog::looksLive(404, "application/vnd.apple.mpegurl", "#EXTM3U"), "not a 200");
    expect(!IptvCatalog::looksLive(200, "text/html", "<html>blocked</html>"), "a web page isn't a stream");

    // The default stream: the best quality that works, else the best not checked yet, never a dead one.
    const auto at = [](const char *quality) { IptvStream s; s.quality = quality; return s; };
    const QList<IptvStream> three{at("480p"), at("1080p"), at("720p")};
    expect(IptvCatalog::bestStream(three, {"online", "online", "online"}) == 1, "all working: the highest quality");
    expect(IptvCatalog::bestStream(three, {"", "", ""}) == 1, "none checked: the highest quality");
    expect(IptvCatalog::bestStream(three, {"online", "offline", ""}) == 0, "a dead 1080p loses to a working 480p");
    expect(IptvCatalog::bestStream(three, {"offline", "offline", ""}) == 2, "only one not dead: that one");
    expect(IptvCatalog::bestStream(three, {"offline", "offline", "offline"}) == 0, "all dead: the first");
    expect(IptvCatalog::bestStream({at(""), at("")}, {"", "online"}) == 1, "no quality given: still the working one");

    // Tile colours keep the logo visible.
    const auto picture = [](QColor background, QColor ink) { // a 64x64 logo: an ink square on a background
        QImage img(64, 64, QImage::Format_ARGB32);
        img.fill(background);
        for (int y = 16; y < 48; ++y)
            for (int x = 16; x < 48; ++x)
                img.setPixelColor(x, y, ink);
        return img;
    };
    const QColor own = IptvCatalog::tileColor(picture(QColor(200, 20, 30), Qt::white));
    expect(std::abs(own.red() - 200) < 6 && own.green() < 30, "a logo with its own background: that background");
    const QColor forWhite = IptvCatalog::tileColor(picture(Qt::transparent, Qt::white));
    expect(forWhite.valueF() < 0.3f, "a white logo on transparency: a deep tile");
    const QColor forRed = IptvCatalog::tileColor(picture(Qt::transparent, QColor(150, 10, 10)));
    expect(forRed.valueF() > 0.85f && (forRed.hsvHue() < 15 || forRed.hsvHue() > 345), "a dark red logo: a pale red tile");
    QImage mixed = picture(Qt::transparent, QColor(200, 20, 30)); // a red logo with white lettering in it
    for (int y = 20; y < 30; ++y)
        for (int x = 16; x < 48; ++x)
            mixed.setPixelColor(x, y, Qt::white);
    const QColor forMixed = IptvCatalog::tileColor(mixed);
    expect(forMixed.valueF() < 0.35f, "a logo with white lettering: a deep tile, so the white shows");
    const QColor forBlack = IptvCatalog::tileColor(picture(Qt::transparent, Qt::black));
    expect(forBlack.valueF() > 0.85f && forBlack.hsvSaturationF() < 0.05f, "a black logo: a light neutral tile");
    expect(!IptvCatalog::tileColor(QImage()).isValid(), "no picture: no colour");

    if (failures == 0)
        std::printf("iptv: ok\n");
    return failures == 0 ? 0 : 1;
}
