// Checks IptvCatalog::build: closed, NSFW and blocklisted channels are left out, streams that aren't http(s) are
// dropped, each channel gets its best logo, its streams and feed count, and the list is ordered by country, then name.
// Run with ctest.
#include "IptvData.h"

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

    if (failures == 0)
        std::printf("iptv: ok\n");
    return failures == 0 ? 0 : 1;
}
