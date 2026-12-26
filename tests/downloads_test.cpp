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

    if (failures == 0)
        std::printf("downloads: all passed\n");
    return failures == 0 ? 0 : 1;
}
