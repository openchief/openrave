// Checks DownloadsData: which magnets and IDs the download client takes, its seeding limits and qBittorrent's states.
// Run with ctest.
#include "DownloadsData.h"

#include <cstdio>

static int failures = 0;

static void expect(bool got, bool want, const char *what)
{
    if (got == want)
        return;
    ++failures;
    std::printf("FAIL %s: got %d, want %d\n", what, got, want);
}

static void expectText(const QString &got, const QString &want, const char *what)
{
    if (got == want)
        return;
    ++failures;
    std::printf("FAIL %s: got \"%s\", want \"%s\"\n", what, qPrintable(got), qPrintable(want));
}

int main()
{
    using namespace DownloadsData;
    const QString v1 = QStringLiteral("c9e15763f722f23e98a29decdfae341b98d53056");
    expect(isMagnet("magnet:?xt=urn:btih:" + v1), true, "v1 hex");
    expect(isMagnet("magnet:?xt=urn:btih:" + v1.toUpper() + "&dn=Big+Buck&tr=udp%3A%2F%2Ftracker.example%3A80"), true, "upper case, name, tracker");
    expect(isMagnet("MAGNET:?dn=x&xt=urn:btih:MFRGGZDFMZTWQ2LKNNWG23TPOBYXE43U"), true, "base32, xt not first");
    expect(isMagnet("magnet:?xt=urn:btmh:1220" + v1 + v1.left(24)), true, "v2");
    expect(isMagnet("magnet:?xt=urn:btih:" + v1.left(39)), false, "39 hex");
    expect(isMagnet("magnet:?xt=urn:btih:" + v1 + "0"), false, "41 hex");
    expect(isMagnet("magnet:?dn=only-a-name"), false, "no hash");
    expect(isMagnet("http://example.com/?xt=urn:btih:" + v1), false, "not a magnet");
    expect(isMagnet("magnet:?xt=urn:btih:" + v1 + "&tr=" + QString(MaxMagnet, 'a')), false, "too long");

    expect(isTorrentId(v1), true, "id");
    expect(isTorrentId(v1.toUpper()), false, "id upper case");
    expect(isTorrentId(v1.left(39)), false, "id short");
    expect(isTorrentId("../" + v1.left(37)), false, "id path");

    expect(seedingDone(1.0, 0, 1.0, 7), true, "ratio reached");
    expect(seedingDone(0.99, 0, 1.0, 7), false, "ratio not reached");
    expect(seedingDone(0.1, 7 * 86400, 1.0, 7), true, "days reached");
    expect(seedingDone(50, 100 * 86400, 0, 0), false, "no limits");
    expect(seedingDone(2, 0, 0, 7), false, "ratio not limited");

    expect(ratio(500, 1000, 1000) == 0.5, true, "ratio");
    expect(ratio(500, 0, 1000) == 0.5, true, "ratio of a torrent we had");
    expect(ratio(500, 0, 0) == 0, true, "ratio of nothing");

    expectText(qbtState("stalledDL"), "downloading", "stalledDL");
    expectText(qbtState("stalledUP"), "seeding", "stalledUP");
    expectText(qbtState("stoppedUP"), "done", "stoppedUP");
    expectText(qbtState("pausedDL"), "paused", "pausedDL");
    expectText(qbtState("metaDL"), "metadata", "metaDL");
    expectText(qbtState("checkingResumeData"), "checking", "checking");
    expectText(qbtState("queuedDL"), "queued", "queued");
    expectText(qbtState("missingFiles"), "error", "missingFiles");

    // A torrent's IDs, to find what VOA grabbed in the client's list
    expect(idsOfMagnet("magnet:?xt=urn:btih:" + v1.toUpper() + "&xt=urn:btmh:1220" + QString(64, 'a'))
               == QStringList({v1, QString(40, 'a')}), true, "a hybrid magnet's two IDs");
    // A tiny .torrent: its v1 ID is the SHA-1 of its info part exactly as bencoded; libtorrent gives this one as
    // 8b9a99a67adada6819e64edb2a9858872e91aa59.
    const QByteArray torrent = "d8:announce10:http://x/a4:infod6:lengthi5e4:name5:a.txt12:piece lengthi16384e6:pieces20:"
                               + QByteArray(20, 'p') + "ee";
    const QStringList ids = idsOfTorrent(torrent);
    expect(ids.size() == 2 && ids[0] == "8b9a99a67adada6819e64edb2a9858872e91aa59", true, "a .torrent's v1 ID, as libtorrent has it");
    expect(idsOfTorrent("d4:infoi1e").isEmpty() && idsOfTorrent("not bencode").isEmpty(), true, "broken .torrent files give none");

    // Options, as config.ini gives them (text) and as Settings sets them
    Options o = fromMap({});
    expect(o.downloadLimit == 0 && o.seeding && o.ratioLimit == 1 && o.seedDays == 7 && o.listenPort == 6881, true, "defaults");
    o = fromMap({{"downloadLimit", "500"}, {"seeding", "false"}, {"dht", "0"}, {"encryption", "require"}, {"listenPort", "0"}});
    expect(o.downloadLimit == 500 && !o.seeding && !o.dht && o.encryption == "require" && o.listenPort == 0, true, "values from text");
    o = fromMap({{"downloadLimit", -5}, {"maxActiveDownloads", 0}, {"listenPort", 80}, {"encryption", "maybe"}, {"seeding", "sure"},
                 {"ratioLimit", "lots"}});
    expect(o.downloadLimit == 0 && o.maxActiveDownloads == 3 && o.listenPort == 6881 && o.encryption == "prefer" && o.seeding
               && o.ratioLimit == 1, true, "bad values fall back to defaults");
    expect(fromMap(toMap(fromMap({{"uploadLimit", 250}, {"sequential", true}}))).uploadLimit == 250, true, "round trip");
    expect(fromMap({{"limitLocal", "true"}}).limitLocal && !fromMap({}).limitLocal, true, "local peers: unlimited unless asked");
    expect(finishedSeeding(fromMap({{"seeding", false}}), 0, 0), true, "seeding off: done at once");
    expect(finishedSeeding(fromMap({}), 0.5, 3600), false, "seeding on, under its limits");

    if (failures == 0)
        std::printf("downloads: all passed\n");
    return failures == 0 ? 0 : 1;
}
