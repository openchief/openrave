// Checks VOA's pure parts: reading release names (ReleaseParser.h) and Torznab answers (TorznabData.h). Run with ctest.
#include "ReleaseParser.h"
#include "TorznabData.h"
#include "VoaImport.h"
#include "VoaAuto.h"
#include "VoaProfiles.h"

#include <cstdio>

static int failures = 0;

template <typename T>
static void expect(const T &got, const T &want, const char *what)
{
    if (got == want)
        return;
    ++failures;
    std::printf("FAIL %s\n", what);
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
    // A pattern Qt can't compile only prints a warning and never matches: make any warning a failure.
    qInstallMessageHandler([](QtMsgType type, const QMessageLogContext &, const QString &message) {
        if (type != QtDebugMsg && type != QtInfoMsg) {
            ++failures;
            std::printf("FAIL Qt says: %s\n", qPrintable(message));
        }
    });
    using namespace ReleaseParser;
    using L = QList<int>;

    // Movies
    Parsed p = parse("Dune (2021) [1080p] [WEBRip]");
    expectText(p.title, "Dune", "movie title");
    expect(p.year, 2021, "movie year");
    expectText(qualityName(p), "WEBRip-1080p", "WEBRip quality");
    p = parse("Dune.2021.2160p.UHD.BluRay.REMUX.HDR.HEVC.Atmos-FGT");
    expectText(qualityName(p), "Remux-2160p", "remux quality");
    expectText(p.hdr, "HDR", "HDR");
    expectText(p.codec, "x265", "HEVC is x265");
    expectText(p.group, "FGT", "group");
    p = parse("2001.A.Space.Odyssey.1968.1080p.BluRay.x264-AMIABLE");
    expectText(p.title, "2001 A Space Odyssey", "year in a title");
    expect(p.year, 1968, "the second year is the year");
    expectText(qualityName(p), "Bluray-1080p", "Bluray quality");
    p = parse("Blade Runner 2049 (2017) 1080p WEB-DL DDP5.1 H.264-NTb");
    expectText(p.title, "Blade Runner 2049", "a year-like number in a title");
    expect(p.year, 2017, "its year");
    expectText(qualityName(p), "WEBDL-1080p", "WEB-DL quality");
    expectText(p.group, "NTb", "group after H.264");
    p = parse("The.Matrix.1999.PROPER.720p.HDTV.x264-GRP");
    expect(p.proper, 1, "PROPER");
    expectText(qualityName(p), "HDTV-720p", "HDTV quality");
    expect(parse("Some.Film.2020.CAM.x264").source, QStringLiteral("cam"), "CAM");
    expect(qualityRank(parse("Film 2020 2160p WEB-DL")) > qualityRank(parse("Film 2020 1080p BluRay")), true, "resolution ranks first");
    expect(qualityRank(parse("Film 2020 1080p BluRay")) > qualityRank(parse("Film 2020 1080p WEBRip")), true, "then source");
    expect(qualityRank(parse("Film 2020 720p HDTV")) > qualityRank(parse("Film 2020 HDCAM")), true, "cam ranks lowest");
    expectText(movieMismatch(parse("Dune (2021) 1080p"), "Dune", 2021), "", "matching movie");
    expect(movieMismatch(parse("Dune Part Two 2024 1080p"), "Dune", 2021).isEmpty(), false, "another movie");
    expect(movieMismatch(parse("Dune 1984 1080p"), "Dune", 2021).startsWith("Another year"), true, "another year");
    expect(movieMismatch(parse("Dune S01E01 1080p"), "Dune", 2021).isEmpty(), false, "a series isn't the movie");

    // Series
    p = parse("The.Expanse.S01E01.720p.HDTV.x264-KILLERS");
    expectText(p.title, "The Expanse", "series title");
    expect(p.seasons, L{1}, "season");
    expect(p.episodes, L{1}, "episode");
    expectText(p.group, "KILLERS", "series group");
    expect(parse("The Expanse S01E01E02 1080p").episodes, L({1, 2}), "multi-episode");
    expect(parse("Show.Name.S02E05-E07.WEB-DL").episodes, L({5, 6, 7}), "episode range");
    p = parse("Show Name 1x02 HDTV");
    expect(p.seasons, L{1}, "1x02 season");
    expect(p.episodes, L{2}, "1x02 episode");
    p = parse("The Expanse S01 1080p BluRay x265-RARBG");
    expect(p.fullSeason, true, "season pack");
    expect(p.seasons, L{1}, "its season");
    p = parse("The Expanse Season 2 Complete 720p WEB-DL");
    expect(p.fullSeason && p.seasons == L{2}, true, "Season 2 pack");
    p = parse("The Expanse S01-S04 1080p");
    expect(p.seasons, L({1, 2, 3, 4}), "multi-season pack");
    p = parse("The.Daily.Show.2026.12.26.1080p.WEB.h264-EDITH");
    expect(p.airDate, QDate(2026, 12, 26), "daily episode");
    expectText(p.title, "The Daily Show", "daily title");
    p = parse("[SubsPlease] Sousou no Frieren - 12 (1080p) [ABCD1234].mkv");
    expect(p.absolute, L{12}, "anime absolute number");
    expectText(p.title, "Sousou no Frieren", "anime title");
    expectText(p.group, "SubsPlease", "anime group");
    expect(parse("[Group] Show - 05v2 [720p]").proper, 1, "anime v2");
    p = parse("Doctor Who (2005) S01E01 720p");
    expectText(p.title, "Doctor Who", "series year left out of the title");
    expectText(episodeMismatch(p, "Doctor Who", 1, 1), "", "series with a year matches");
    p = parse("1883.S01E01.1080p.WEB.H264-GGEZ");
    expectText(p.title, "1883", "a number as a series' title");
    expect(p.episodes, L{1}, "and its episode");
    expectText(episodeMismatch(parse("The Expanse S01E03 720p"), "The Expanse", 1, 3), "", "matching episode");
    expectText(episodeMismatch(parse("The Expanse S01 1080p"), "The Expanse", 1, 3), "", "a pack has the episode");
    expectText(episodeMismatch(parse("The Expanse S01 1080p"), "The Expanse", 1, -1), "", "a season search wants the pack");
    expect(episodeMismatch(parse("The Expanse S01E03 720p"), "The Expanse", 1, -1).isEmpty(), false, "not one episode");
    expect(episodeMismatch(parse("The Expanse S02E03 720p"), "The Expanse", 1, 3).isEmpty(), false, "another season");
    expect(episodeMismatch(parse("The Expanse S01E04 720p"), "The Expanse", 1, 3).isEmpty(), false, "another episode");

    // Real names that once fooled it
    p = parse("The Expanse Complete Series (S01 S06) 2160p HDR 5.1 x265 10bit Phun Psyz");
    expectText(p.title, "The Expanse", "Complete Series and a season range in brackets");
    expect(p.seasons, L({1, 2, 3, 4, 5, 6}), "its seasons");
    p = parse("The EXPANSE - Complete S01 S01 (2015) - 1080p BluRay x264");
    expectText(normalize(p.title), normalize("The Expanse"), "a trailing - Complete");
    expect(p.seasons, L{1}, "S01 S01 is season 1");
    p = parse("The Expanse (S01)(2015)(Hevc)(1080p)(WebDL)(14 lang AAC 2 0)(Complete) PHDTeam");
    expectText(p.title, "The Expanse", "a season in brackets");
    expect(p.fullSeason && p.seasons == L{1}, true, "is the season's pack");
    p = parse("[ www.example.com ] The Expanse S01E01 FRENCH HDTV");
    expectText(p.title, "The Expanse", "a site's name in front");
    expect(parse("www.example.org - The Expanse S02E01 720p").title, QStringLiteral("The Expanse"), "a site with a dash");
    p = parse("The Expanse S01E09E10 BDRip 1080p Ita Eng x265-NAHOM");
    expect(p.episodes, L({9, 10}), "two episodes, after other numbers");

    expectText(parse("Big Buck Bunny BDRip XviD MEDiC").title, "Big Buck Bunny", "no year: the title stops at the quality words");
    expectText(parse("Big Buck Bunny 4K UHD HFR 60fps DTS HD MA WEBRip 2160p X265").title, "Big Buck Bunny", "no year, 4K first");
    expectText(parse("Big Buck Bunny 1080p 30fps").title, "Big Buck Bunny", "no year, resolution first");
    expect(movieMismatch(parse("Big Buck Bunny BDRip XviD MEDiC"), "Big Buck Bunny", 2008).isEmpty(), true, "and then it matches");
    expect(movieMismatch(parse("Big Buck Bunny trailer"), "Big Buck Bunny", 2008).isEmpty(), false, "a trailer still doesn't");

    expectText(normalize("The Lord of the Rings: The Return of the King"), normalize("The Lord Of The Rings The Return Of The King"),
               "normalized titles");
    expectText(normalize("Amélie"), normalize("Amelie"), "accents");
    expectText(normalize("Marvel's Agents of S.H.I.E.L.D."), normalize("Marvels Agents of SHIELD"), "punctuation");
    expect(normalize("Dune") == normalize("Dune Part Two"), false, "different titles");

    // Torznab
    using namespace TorznabData;
    const Caps caps = parseCaps(R"(<?xml version="1.0"?><caps><server title="Prowlarr"/><searching>
        <search available="yes" supportedParams="q"/><tv-search available="yes" supportedParams="q,season,ep"/>
        <movie-search available="yes" supportedParams="q,imdbid,tmdbid"/><music-search available="no" supportedParams="q"/>
        </searching><categories><category id="2000" name="Movies"/></categories></caps>)");
    expect(caps.tv, QStringList({"q", "season", "ep"}), "caps tv params");
    expect(caps.movie.contains("tmdbid"), true, "caps movie params");
    expectText(parseCaps(R"(<error code="100" description="Invalid API Key"/>)").error, "Invalid API Key", "caps error");

    const Results results = parseResults(R"(<?xml version="1.0" encoding="UTF-8"?>
<rss version="1.0" xmlns:torznab="http://torznab.com/schemas/2015/feed"><channel><title>Prowlarr</title>
<item><title>Dune (2021) [1080p] [WEBRip]</title>
<guid>magnet:?xt=urn:btih:ED0DA850C273E3E15A819BDCBBF418BC85107EC8&amp;dn=Dune</guid>
<pubDate>Sun, 17 Oct 2021 15:00:53 +0000</pubDate><size>2947989023</size>
<link>http://localhost:9696/3/download?apikey=KEY&amp;link=abc&amp;file=Dune</link><category>2040</category>
<enclosure url="http://localhost:9696/3/download?apikey=KEY&amp;link=abc" length="2947989023" type="application/x-bittorrent"/>
<torznab:attr name="seeders" value="2671"/><torznab:attr name="peers" value="3773"/>
<torznab:attr name="infohash" value="ED0DA850C273E3E15A819BDCBBF418BC85107EC8"/></item>
<item><title>Dune 2021 NZB</title><size>123</size><link>http://localhost:9696/16/download?apikey=KEY&amp;link=x</link>
<enclosure url="http://localhost:9696/16/download?apikey=KEY&amp;link=x" length="123" type="application/x-nzb"/></item>
<item><title>Hashless</title><link>http://localhost:9696/3/download?apikey=KEY&amp;link=y</link></item>
</channel></rss>)");
    expect(results.items.size(), qsizetype(3), "three items");
    const Release &dune = results.items.value(0);
    expect(dune.seeders, 2671, "seeders");
    expect(dune.peers, 3773, "peers");
    expect(dune.size, qint64(2947989023), "size");
    expectText(dune.infoHash, "ed0da850c273e3e15a819bdcbbf418bc85107ec8", "infohash, lower case");
    expect(dune.published.isValid(), true, "pubDate");
    expect(magnetFor(dune).startsWith("magnet:?xt=urn:btih:ED0DA"), true, "the guid's magnet");
    expect(results.items.value(1).nzb, true, "an NZB");
    expect(results.items.value(1).seeders, -1, "no seeders for Usenet");
    expect(magnetFor(results.items.value(2)).isEmpty(), true, "no magnet without a hash");
    expectText(parseResults(R"(<error code="429" description="Indexer is disabled"/>)").error, "Indexer is disabled", "results error");
    expect(parseResults("not xml at all").items.isEmpty(), true, "junk answer");

    Release byHash;
    byHash.title = "Some Film 2020";
    byHash.infoHash = infoHash("MFRGGZDFMZTWQ2LKNNWG23TPOBYXE43U");
    expectText(byHash.infoHash, "6162636465666768696a6b6c6d6e6f7071727374", "base32 info hash");
    expect(DownloadsData::isMagnet(magnetFor(byHash)), true, "a magnet made from the hash");
    expectText(infoHash("not a hash"), "", "bad hash");

    const QUrl base("http://thinkcentre-2:30696/");
    expectText(downloadUrl(base, "http://localhost:9696/3/download?apikey=KEY&link=abc&file=Dune").toString(),
               "http://thinkcentre-2:30696/3/download?apikey=KEY&link=abc&file=Dune", "download link on our Prowlarr");
    expect(downloadUrl(base, "http://evil.example/3/steal?x=1").isValid(), false, "only Prowlarr's download path");
    expect(downloadUrl(base, "file:///etc/passwd").isValid(), false, "no file links");

    // Import: names and files
    using namespace VoaImport;
    expectText(movieFile("/lib/Movies", "Dune", 2021, "WEBDL-1080p", ".mkv"), "/lib/Movies/Dune (2021)/Dune (2021) WEBDL-1080p.mkv", "movie file");
    expectText(movieFile("/lib/Movies", "Mission: Impossible", 1996, "", ".mp4"), "/lib/Movies/Mission - Impossible (1996)/Mission - Impossible (1996).mp4",
               "a colon in a title");
    expectText(movieFile("/lib/Movies", "../../etc/passwd", 0, "", ".mkv"), "/lib/Movies/etcpasswd/etcpasswd.mkv", "nothing climbs out");
    expectText(episodeFile("/lib/Series", "The Expanse", 2015, 1, {3}, "Remember the Cant", "Bluray-1080p", ".mkv"),
               "/lib/Series/The Expanse (2015)/Season 01/The Expanse (2015) - S01E03 - Remember the Cant Bluray-1080p.mkv", "episode file");
    expectText(episodeFile("/lib/Series", "Show", 0, 2, {5, 6}, "", "", ".mkv"), "/lib/Series/Show/Season 02/Show - S02E05-E06.mkv", "two episodes");
    const QList<VoaImport::File> movieFiles{{"/d/Film.2020.1080p/Film.2020.1080p.mkv", 4000000000}, {"/d/Film.2020.1080p/Sample/film-sample.mkv", 30000000},
                                            {"/d/Film.2020.1080p/Film.2020.1080p.en.srt", 50000}, {"/d/Film.2020.1080p/Subs/Spanish.srt", 40000},
                                            {"/d/Film.2020.1080p/RARBG.txt", 30}};
    expectText(movieVideo(movieFiles), "/d/Film.2020.1080p/Film.2020.1080p.mkv", "the film, not its sample");
    const auto subs = subtitlesFor("/d/Film.2020.1080p/Film.2020.1080p.mkv", movieFiles);
    expect(subs.size(), qsizetype(2), "two subtitles");
    expectText(subs.value(0).second, ".en.srt", "a language kept");
    expectText(subs.value(1).second, ".Spanish.srt", "one from Subs");
    const QList<VoaImport::File> pack{{"/d/Show.S01/Show.S01E01.1080p.mkv", 2000000000}, {"/d/Show.S01/Show.S01E02.1080p.mkv", 2000000000},
                                      {"/d/Show.S01/Show.S01E02.sample.mkv", 10000000}};
    const auto placed = episodeVideos(pack, 1, -1);
    expect(placed.size() == 2 && placed[0].episodes == L{1} && placed[1].episodes == L{2} && placed[1].season == 1, true, "a pack split into episodes");
    const auto single = episodeVideos({{"/d/x/episode.mkv", 900000000}}, 3, 7);
    expect(single.size() == 1 && single[0].season == 3 && single[0].episodes == L{7}, true, "one unnamed file is the episode grabbed");

    // Profiles and custom formats
    using namespace VoaProfiles;
    const Set def = defaults();
    const Profile &hd = *def.profile("HD");
    const auto judged = [&](const QString &name, const QList<Format> &f = {}, const Profile *pr = nullptr) {
        return judge(pr ? *pr : hd, f, ReleaseParser::parse(name), name, 10);
    };
    expect(judged("Film.2020.1080p.BluRay.x264-GRP").accepted, true, "HD takes Bluray-1080p");
    expect(judged("Film.2020.2160p.WEB-DL.x265-GRP").why.startsWith("WEBDL-2160p isn't wanted"), true, "HD turns down 2160p");
    expect(judged("Film.2020.CAM.x264-GRP").accepted, false, "and CAM");
    expect(judge(hd, {}, ReleaseParser::parse("Film 2020 1080p WEB-DL"), "Film 2020 1080p WEB-DL", 0).why, QStringLiteral("No seeds"), "no seeds");
    expect(judge(hd, {}, ReleaseParser::parse("Film 2020 1080p WEB-DL"), "Film 2020 1080p WEB-DL", -1).accepted, true, "Usenet has no seeds to count");
    expect(wantsMore(hd, "", 0) && wantsMore(hd, "WEBDL-1080p", 0) && !wantsMore(hd, "Bluray-1080p", 0) && !wantsMore(hd, "Remux-1080p", 0), true,
           "wanted until the cutoff");
    expect(improves(hd, judged("Film 2020 1080p BluRay"), "WEBDL-720p", 0), true, "an upgrade");
    expect(improves(hd, judged("Film 2020 720p BluRay"), "WEBDL-1080p", 0), false, "not a downgrade");
    expect(improves(hd, judged("Film 2020 1080p REMUX BluRay"), "Bluray-1080p", 0), false, "nothing past the cutoff");
    Profile noUpgrades = hd;
    noUpgrades.upgrades = false;
    expect(improves(noUpgrades, judged("Film 2020 1080p BluRay"), "WEBDL-720p", 0), false, "upgrades off");

    const Format x265{"x265", {{"codec", "x265", false, false}}};
    const Format noYify{"Not YIFY", {{"group", "^(YIFY|YTS)$", true, true}}};
    const Format hdrOrDv{"HDR", {{"hdr", "any", false, false}}};
    const Format web4k{"4K WEB", {{"resolution", "2160", false, true}, {"source", "webdl", false, false}, {"source", "webrip", false, false}}};
    Profile scored = hd;
    scored.scores = {{"x265", 50}, {"Not YIFY", 10}, {"HDR", 100}};
    scored.minScore = 10;
    const QList<Format> formats{x265, noYify, hdrOrDv, web4k};
    Verdict v = judge(scored, formats, ReleaseParser::parse("Film.2020.1080p.BluRay.x265-GRP"), "Film.2020.1080p.BluRay.x265-GRP", 5);
    expect(v.score == 60 && v.formats == QStringList({"x265", "Not YIFY"}) && v.accepted, true, "scores add up");
    v = judge(scored, formats, ReleaseParser::parse("Film.2020.1080p.BluRay.x264-YIFY"), "Film.2020.1080p.BluRay.x264-YIFY", 5);
    expect(v.score == 0 && !v.accepted && v.why.startsWith("Custom formats score 0"), true, "a negated, required condition; and the minimum");
    expect(formatMatches(web4k, ReleaseParser::parse("F 2020 2160p WEB-DL"), "F 2020 2160p WEB-DL"), true, "required and one optional");
    expect(formatMatches(web4k, ReleaseParser::parse("F 2020 2160p BluRay"), "F 2020 2160p BluRay"), false, "required, but none of the optional");
    expect(formatMatches(web4k, ReleaseParser::parse("F 2020 1080p WEB-DL"), "F 2020 1080p WEB-DL"), false, "optional, but not the required");
    expect(formatMatches({"bad", {{"title", "(unclosed", false, false}}}, ReleaseParser::parse("x"), "(unclosed"), false, "a broken pattern matches nothing");

    const Set back = read(write(Set{{scored}, formats}));
    expect(back.profiles.size() == 1 && back.profiles[0].scores.value("HDR") == 100 && back.profiles[0].minScore == 10
               && back.formats.size() == 4 && back.formats[3].specs[0].required, true, "written and read back");
    const Set hand = read(R"({"profiles":[{"name":"Mine","allowed":["WEBDL-1080p","Nonsense","WEBDL-1080p"],"cutoff":"Remux-2160p",
                              "minScore":999999999}],"formats":[{"name":"x","specs":[{"type":"evil","value":"y"}]}]})");
    expect(hand.profiles.size() == 1 && hand.profiles[0].allowed == QStringList{"WEBDL-1080p"} && hand.profiles[0].cutoff == "WEBDL-1080p"
               && hand.profiles[0].minScore == 100000 && hand.formats[0].specs.isEmpty(), true, "a hand-edited file, checked");
    expect(read("not json").profiles.size() == 3 && read("{}").profiles.size() == 3, true, "a broken file: the defaults");

    // Automation: is a release for something wanted, and which to grab
    using VoaAuto::Item;
    const Item duneItem{true, 438631, 2021, -1, -1, "Dune", "", 0};
    expect(VoaAuto::isFor(ReleaseParser::parse("Dune.2021.1080p.BluRay.x264-GRP"), duneItem, true), true, "a movie with its year");
    expect(VoaAuto::isFor(ReleaseParser::parse("Dune.1984.1080p.BluRay.x264-GRP"), duneItem, true), false, "another year");
    expect(VoaAuto::isFor(ReleaseParser::parse("Dune BDRip XviD-GRP"), duneItem, true), false, "no year, from RSS: not trusted");
    expect(VoaAuto::isFor(ReleaseParser::parse("Dune BDRip XviD-GRP"), duneItem, false), true, "no year, searched for: fine");
    expect(VoaAuto::isFor(ReleaseParser::parse("Dune.S01E01.1080p.WEB"), duneItem, true), false, "a series isn't the movie");
    const Item ep{false, 1399, 0, 1, 3, "Big Show", "", 0}, season{false, 1399, 0, 1, -1, "Big Show", "", 0};
    expect(VoaAuto::isFor(ReleaseParser::parse("Big.Show.S01E03.720p.WEB-DL"), ep, true), true, "the episode");
    expect(VoaAuto::isFor(ReleaseParser::parse("Big.Show.S01E02-E04.720p.WEB-DL"), ep, true), true, "a range holding it");
    expect(VoaAuto::isFor(ReleaseParser::parse("Big.Show.S01.720p.WEB-DL"), ep, true), false, "a pack is for the season, not one episode");
    expect(VoaAuto::isFor(ReleaseParser::parse("Big.Show.S01.720p.WEB-DL"), season, true), true, "the season's pack");
    expect(VoaAuto::isFor(ReleaseParser::parse("Big.Show.S01E03.720p.WEB-DL"), season, true), false, "an episode isn't the pack");
    expect(VoaAuto::isFor(ReleaseParser::parse("Other.Show.S01E03.720p.WEB-DL"), ep, true), false, "another series");
    const auto cand = [&](int i, const QString &name, int seeds) {
        return VoaAuto::Candidate{i, judge(hd, {}, ReleaseParser::parse(name), name, seeds), seeds, ReleaseParser::parse(name).proper};
    };
    const QList<VoaAuto::Candidate> cs{cand(0, "Dune 2021 720p WEB-DL", 500), cand(1, "Dune 2021 1080p WEB-DL", 20),
                                       cand(2, "Dune 2021 1080p WEB-DL", 90), cand(3, "Dune 2021 2160p WEB-DL", 999)};
    expect(VoaAuto::best(cs, hd, duneItem), 2, "the best quality the profile wants, then seeds");
    Item haveIt = duneItem;
    haveIt.haveQuality = "WEBDL-1080p";
    expect(VoaAuto::best(cs, hd, haveIt), -1, "nothing better than what's there");
    haveIt.haveQuality = "Bluray-1080p";
    expect(VoaAuto::best({cand(0, "Dune 2021 1080p REMUX BluRay", 50)}, hd, haveIt), -1, "the cutoff is met");

    // Anime and daily shows, placed by TMDB's episodes
    expect(parse("[SubsPlease] Sousou no Frieren - 01 ~ 12 (1080p) [Batch]").absolute, L({1,2,3,4,5,6,7,8,9,10,11,12}), "an anime batch, 01 ~ 12");
    expect(parse("[Group] Show - 05-08 [720p]").absolute, L({5, 6, 7, 8}), "an anime batch, 05-08");
    const QList<VoaAuto::Episode> eps{{1, 1, QDate(2023, 9, 29)}, {1, 2, QDate(2023, 9, 29)}, {1, 3, QDate(2023, 10, 6)},
                                      {2, 1, QDate(2026, 1, 16)}, {2, 2, QDate(2026, 1, 23)}, {0, 1, QDate(2024, 3, 1)}};
    const VoaAuto::EpisodeMap counted = VoaAuto::episodeMap(eps, {});
    ReleaseParser::Parsed a = parse("[SubsPlease] Sousou no Frieren - 04 (1080p) [ABCD1234].mkv");
    VoaAuto::resolve(a, counted);
    expect(a.seasons == L{2} && a.episodes == L{1}, true, "counted across seasons, specials left out: 4 is S02E01");
    const VoaAuto::EpisodeMap grouped = VoaAuto::episodeMap(eps, {{1, 2}, {1, 1}, {1, 3}});
    a = parse("[SubsPlease] Sousou no Frieren - 01 (1080p).mkv");
    VoaAuto::resolve(a, grouped);
    expect(a.seasons == L{1} && a.episodes == L{2}, true, "TMDB's Absolute group wins over counting");
    a = parse("[SubsPlease] Sousou no Frieren - 02 ~ 04 (1080p) [Batch]");
    VoaAuto::resolve(a, counted);
    expect(a.seasons == L{1} && a.episodes == L({2, 3}), true, "a batch across two seasons: the first season's episodes");
    a = parse("The.Daily.Show.2023.10.06.1080p.WEB.h264-EDITH");
    VoaAuto::resolve(a, counted);
    expect(a.seasons == L{1} && a.episodes == L{3}, true, "a daily show by its air date");
    a = parse("Show.S03E02.1080p.WEB");
    VoaAuto::resolve(a, counted);
    expect(a.seasons == L{3} && a.episodes == L{2}, true, "SxxEyy is left as it is");
    const Item frieren{false, 209867, 2023, 1, 2, "Frieren: Beyond Journey's End", "", 0, {"Sousou no Frieren"}};
    a = parse("[SubsPlease] Sousou no Frieren - 02 (1080p).mkv");
    VoaAuto::resolve(a, counted);
    expect(VoaAuto::isFor(a, frieren, true), true, "matched by its romanized name, once placed");
    a = parse("[ToonsHub] Frieren: Beyond Journey's End - 12 (Multi-Audio 1080p x264 AAC)");
    QList<VoaAuto::Episode> season1;
    for (int e = 1; e <= 12; ++e)
        season1.append({1, e, QDate(2023, 9, 1).addDays(7 * e)});
    VoaAuto::resolve(a, VoaAuto::episodeMap(season1, {}));
    expectText(episodeMismatch(a, "Frieren: Beyond Journey's End", 1, 12), "", "a placed anime release matches its episode");
    expectText(episodeMismatch(parse("[Judas] Sousou no Frieren (Frieren: Beyond Journey's End) - S01E12 [1080p]"), "Frieren: Beyond Journey's End", 1, 12),
               "", "two titles in one name: either counts");
    expect(ReleaseParser::sameName("Sousou no Frieren | Frieren: Beyond Journey's End", "Frieren: Beyond Journey's End")
               && ReleaseParser::sameName("葬送的芙莉莲 / Sousou no Frieren", "Sousou no Frieren") && !ReleaseParser::sameName("Frieren Mini", "Frieren"),
           true, "titles split at | and /, but not loosely");

    if (failures == 0)
        std::printf("voa: all passed\n");
    return failures == 0 ? 0 : 1;
}
