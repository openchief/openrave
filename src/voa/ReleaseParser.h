#pragma once

#include <QDate>
#include <QHash>
#include <QList>
#include <QRegularExpression>
#include <QString>
#include <QStringList>

// What a release's name says (build feature "voa"): its title and year, the seasons and episodes it holds, and its
// quality, codec and group. The rules and most patterns come from Radarr and Sonarr (GPL-3.0,
// src/NzbDrone.Core/Parser/{Parser,QualityParser,ReleaseGroupParser}.cs), ported to Qt's regular expressions: a
// repeated group keeps only its last capture here, so multi-episode numbers are read again from the matched span.
// Tested in tests/voa_test.cpp.
namespace ReleaseParser {

struct Parsed
{
    QString title; // the movie's or series' name, words separated by spaces
    int year = 0;
    QList<int> seasons, episodes, absolute; // absolute: anime numbered straight through
    QDate airDate; // a daily show's episode
    bool fullSeason = false; // a season pack: seasons, and no episodes
    int resolution = 0; // 480, 576, 720, 1080, 2160; 0 unknown
    QString source; // bluray, webdl, webrip, hdtv, dvd, scr, ts, tc, cam, sdtv; "" unknown
    bool remux = false;
    int proper = 0; // PROPER / REPACK / v2: how many times it was redone
    QString codec, hdr, group;
};

namespace detail {
inline QRegularExpression re(const char *pattern)
{
    return QRegularExpression(QString::fromLatin1(pattern), QRegularExpression::CaseInsensitiveOption);
}

// Words with spaces, as Radarr cleans a title: dots and underscores are separators, brackets at the start go.
inline QString words(QString t)
{
    static const QRegularExpression leadingTags(QStringLiteral("^(?:\\[[^\\]]*\\][-_. ]*)+"));
    t.remove(leadingTags);
    t.replace(QLatin1Char('_'), QLatin1Char(' '));
    static const QRegularExpression dot(QStringLiteral("(?<!\\b[A-Za-z])\\.|\\.(?![A-Za-z]\\b)")); // S.H.I.E.L.D stays
    t.replace(dot, QStringLiteral(" "));
    static const QRegularExpression trailing(QStringLiteral("[-\\s(\\[]+$"));
    return t.simplified().remove(trailing);
}

inline QList<int> range(int first, int last)
{
    QList<int> out;
    if (first > last || last - first > 200)
        return {first};
    for (int n = first; n <= last; ++n)
        out.append(n);
    return out;
}
} // namespace detail

// Two titles are the same when this is (Sonarr's CleanSeriesTitle): lower case, no accents, "%" as "percent", and no
// punctuation, spaces or little words (a, an, the, and, or, of) after the first word.
inline QString normalize(const QString &title)
{
    QString t = title.normalized(QString::NormalizationForm_KD).toLower();
    t.replace(QLatin1Char('%'), QStringLiteral(" percent "));
    QString ascii;
    for (const QChar c : std::as_const(t))
        if (c.category() != QChar::Mark_NonSpacing)
            ascii.append(c);
    static const QRegularExpression split(QStringLiteral("[^\\p{L}\\p{N}]+"));
    static const QStringList little{"a", "an", "the", "and", "or", "of"};
    QStringList kept;
    for (const QString &w : ascii.split(split, Qt::SkipEmptyParts))
        if (kept.isEmpty() || !little.contains(w))
            kept.append(w);
    return kept.join(QString());
}

// Is a release's title this name? Also when it carries two ("Romaji (English)", "A | B", "A / B"), as Sonarr reads them.
inline bool sameName(const QString &release, const QString &wanted)
{
    const QString want = normalize(wanted);
    if (want.isEmpty())
        return false;
    static const QRegularExpression split(QStringLiteral("\\s+[|/]\\s+|\\s*\\(|\\)"));
    QStringList names{release};
    names += release.split(split, Qt::SkipEmptyParts);
    return std::any_of(names.cbegin(), names.cend(), [&](const QString &n) { return normalize(n) == want; });
}

inline void parseQuality(const QString &name, Parsed &p)
{
    using detail::re;
    const QString t = QString(name).replace(QLatin1Char('_'), QLatin1Char(' '));
    static const QRegularExpression resolution = re(
        "\\b(?:(?<r480>480p|480i|640x480|848x480)|(?<r576>576p)|(?<r720>720p|1280x720|960p)|"
        "(?<r1080>1080p|1920x1080|1440p|FHD|1080i)|(?<r2160>2160p|3840x2160|4k[-_. ](?:UHD|HEVC|BD|H\\.?26[56])|"
        "(?:UHD|HEVC|BD|H\\.?26[56])[-_. ]4k))\\b");
    static const QRegularExpression uhd = re("\\bUHD\\b|\\[4K\\]");
    if (const auto m = resolution.match(t); m.hasMatch())
        p.resolution = !m.captured("r480").isEmpty() ? 480 : !m.captured("r576").isEmpty() ? 576 : !m.captured("r720").isEmpty() ? 720
                     : !m.captured("r1080").isEmpty() ? 1080 : 2160;
    else if (uhd.match(t).hasMatch())
        p.resolution = 2160;
    // The last source named wins (Radarr): "...BluRay...WEB-DL" was re-released from the web.
    static const QRegularExpression source = re(
        "\\b(?:(?<bluray>M?Blu[-_. ]?Ray|HD[-_. ]?DVD|BD(?!$)|UHD2?BD|BDISO|BDMux|BD25|BD50|BDRip|BRRip|UHDBDRip)|"
        "(?<webdl>WEB[-_. ]?DL(?:mux)?|AmazonHD|iTunesHD|NetflixU?HD|WebHD|[. ]WEB[. ](?:[xh][ .]?26[456]|AVC|HEVC|DDP?5[. ]1)|"
        "(?:\\d{3,4}0p)[-. ](?:Hybrid[-_. ]?)?WEB[-. ]|[-. ]WEB[-. ]\\d{3,4}0p|(?:AMZN|NF|DSNP|HMAX|ATVP)[. -]WEB[. -](?!Rip))|"
        "(?<webrip>WebRip|Web-Rip|WEBMux)|(?<hdtv>HDTV|PDTV|DSR|TVRip)|(?<dvd>\\d?x?M?DVD-?[R59]|DVD(?!-R)|DVDRip|xvidvd)|"
        "(?<scr>SCR|SCREENER|DVDSCR|DVDSCREENER)|(?<ts>TS[-_. ]|TELESYNCH?|HD-TS|HDTS|PDVD|TSRip|HDTSRip)|"
        "(?<tc>TC|TELECINE|HD-TC|HDTC)|(?<cam>CAMRIP|(?:NEW)?CAM|HD-?CAM(?:Rip)?|HQCAM)|(?<sdtv>SDTV))(?:\\b|$|[ .])");
    for (auto it = source.globalMatch(t); it.hasNext();) {
        const auto m = it.next();
        for (const char *name : {"bluray", "webdl", "webrip", "hdtv", "dvd", "scr", "ts", "tc", "cam", "sdtv"})
            if (!m.captured(QLatin1String(name)).isEmpty())
                p.source = QLatin1String(name);
    }
    static const QRegularExpression animeWeb = re("\\[WEB\\]|[\\[(]WEB[ .]");
    if (p.source.isEmpty() && animeWeb.match(t).hasMatch())
        p.source = QStringLiteral("webdl");
    static const QRegularExpression remux = re("(?:[_. \\[]|\\d{4}p-|\\bHybrid-)(?:(?:BD|UHD)[-_. ]?)?Remux\\b|(?:(?:BD|UHD)[-_. ]?)?Remux[_. ]\\d{4}p");
    p.remux = remux.match(t).hasMatch();
    if (p.remux && p.source.isEmpty())
        p.source = QStringLiteral("bluray");
    // Redone: v2 (anime), REPACK2, PROPER.
    static const QRegularExpression versioned = re("\\d[-._ ]?v(\\d)[-._ ]|\\[v(\\d)\\]|repack(\\d)|rerip(\\d)|(?:480|576|720|1080|2160)p[._ ]v(\\d)");
    static const QRegularExpression proper = re("\\b(?:proper|repack\\d?|rerip\\d?)\\b");
    int version = 0;
    if (const auto m = versioned.match(t); m.hasMatch())
        for (int i = 1; i <= 5; ++i)
            if (!m.captured(i).isEmpty())
                version = m.captured(i).toInt() - 1;
    if (proper.match(t).hasMatch())
        version = qMax(version, 0) + 1;
    p.proper = qMax(0, version);
    static const QRegularExpression x265 = re("\\b(?:x265|h\\.?265|HEVC)\\b"), x264 = re("\\b(?:x264|h\\.?264|AVC)\\b"),
                                    av1 = re("\\bAV1\\b"), xvid = re("\\bX-?vid\\b");
    p.codec = x265.match(t).hasMatch() ? QStringLiteral("x265") : x264.match(t).hasMatch() ? QStringLiteral("x264")
            : av1.match(t).hasMatch() ? QStringLiteral("AV1") : xvid.match(t).hasMatch() ? QStringLiteral("XviD") : QString();
    static const QRegularExpression dv = re("\\b(?:DV|DoVi|Dolby[ ._-]?Vision)\\b"), hdr10plus = re("\\bHDR10(?:\\+|Plus)"),
                                    hdr = re("\\bHDR(?:10)?\\b");
    p.hdr = dv.match(t).hasMatch() ? QStringLiteral("DV") : hdr10plus.match(t).hasMatch() ? QStringLiteral("HDR10+")
          : hdr.match(t).hasMatch() ? QStringLiteral("HDR") : QString();
}

inline QString parseGroup(const QString &name)
{
    using detail::re;
    static const QRegularExpression anime = re("^\\[(?!\\s)([^\\]]+?)\\][-_. ]?");
    if (const auto m = anime.match(name); m.hasMatch())
        return m.captured(1); // anime: [Group] at the start
    QString t = name;
    static const QRegularExpression tracker = re("\\[(?:ettv|rartv|rarbg|cttv|publichd|eztv(?:\\.re)?)\\]$");
    static const QRegularExpression junk = re("(?:-(?:RP|1|NZBGeek|Obfuscated|Scrambled|sample|Pre|postbot|xpost|Rakuv[a-z0-9]*|WhiteRev|BUYMORE|AsRequested|AlternativeToRequested))+$");
    t.remove(tracker).remove(junk);
    QString group;
    static const QRegularExpression dash = re("-([a-z0-9]+)(?!.*?(?:480p|576p|720p|1080p|2160p))(?=\\b|[-._ ]|$)");
    for (auto it = dash.globalMatch(t); it.hasNext();)
        group = it.next().captured(1);
    static const QRegularExpression bracket = re("[-._ ]\\[([a-z0-9]+)\\]$");
    if (const auto m = bracket.match(t); group.isEmpty() && m.hasMatch())
        group = m.captured(1);
    // Not groups: parts of WEB-DL, Blu-Ray, DTS-HD..., languages, numbers, episode tokens and hashes.
    static const QStringList notGroups{"dl", "rip", "ray", "hd", "x", "ma", "es", "en", "cat", "eng", "jap", "ger", "fra", "fre",
                                       "ita", "hdrip", "bit", "sub", "subs", "dub"};
    static const QRegularExpression token = re("^(?:\\d+|[se]\\d+|[0-9a-f]{8})$");
    if (notGroups.contains(group.toLower()) || token.match(group).hasMatch())
        return {};
    return group;
}

inline Parsed parse(const QString &name)
{
    using detail::re;
    Parsed p;
    QString t = name.trimmed();
    static const QRegularExpression extension = re("\\.(?:mkv|mp4|avi|m4v|ts|wmv|webm|torrent|nzb)$");
    t.remove(extension);
    t.replace(QStringLiteral("【"), QStringLiteral("[")).replace(QStringLiteral("】"), QStringLiteral("]"));
    // A site's name in front ("[ www.Site.com ] Title", "Site.org - Title"), as Radarr's WebsitePrefixRegex drops it.
    static const QRegularExpression site = re("^(?:[\\[(]\\s*)?(?:www\\.)?[-a-z0-9]{1,63}\\.(?:[a-z]{2,6}\\.[a-z]{2,6}|[a-z]{2,6})\\b(?:\\s*[\\])]|[ -]{2,})[ -]*");
    t.remove(site);
    parseQuality(t, p);
    p.group = parseGroup(t);
    // Numbers that aren't episodes or years (resolutions, codecs, audio, bit depth) go before matching (SimpleTitleRegex).
    static const QRegularExpression noise = re(
        "(?:(?:480|540|576|720|1080|1440|2160)[ip]|[xh][\\W_]?26[456]|DDP?\\W?[257]\\W[01]|AAC\\W?[257]\\W[01]|848x480|1280x720|"
        "1920x1080|3840x2160|4096x2160|(?<![a-f0-9])(?:8|10)[ -]?(?:b(?![a-z0-9])|bit)|(?<![a-z0-9])[248]k(?![a-z0-9]))\\s*?(?![a-b0-9])");
    const QString s = QString(t).replace(noise, QStringLiteral(" "));

    static const QRegularExpression titleYear = re("^(.+?)[-_. ]+[(\\[]?((?:19|20)\\d{2})[)\\]]?$");
    static const QRegularExpression complete = re("(?:[-\\s]+|\\b)(?:complete(?:[ ._-]+(?:tv[ ._-]+)?series)?|-)\\s*$");
    auto finishTitle = [&p](const QString &raw) {
        p.title = detail::words(raw);
        for (QString before; before != p.title;) // "The Expanse - Complete", "Show Complete Series"
            before = p.title, p.title = p.title.remove(complete).trimmed();
        // A series' year at the end of its title: "Dune (2021)", "Doctor Who 2005".
        if (const auto m = titleYear.match(p.title); m.hasMatch() && p.year == 0) {
            p.title = m.captured(1).trimmed();
            p.year = m.captured(2).toInt();
        }
    };

    // Anime: [Group] Title - 12 (Sonarr's "[SubGroup] Title - Absolute"), checked first: it needs the group.
    static const QRegularExpression animeDash = re("^\\[[^\\]]+\\][-_. ]?(?<title>.+?)[. ]-[. ](?:EP)?(?<abs>\\d{2,4})(?:\\.\\d{1,2})?(?:v\\d)?(?:\\s*[~-]\\s*(?<last>\\d{2,4})(?:v\\d)?)?(?!\\d)");
    static const QRegularExpression hasSxE = re("\\bS\\d{1,2}E\\d");
    if (const auto m = animeDash.match(s); m.hasMatch() && !hasSxE.match(s).hasMatch()) {
        finishTitle(m.captured("title"));
        p.absolute = detail::range(m.captured("abs").toInt(), m.captured("last").isEmpty() ? m.captured("abs").toInt() : m.captured("last").toInt());
        return p;
    }
    // SxxEyy, 1x02, S01E01E02, S01E01-E03, S01E99-100 (Sonarr's standard format).
    static const QRegularExpression standard = re(
        "^(?<title>.+?)(?:(?:[-_\\W](?<![()\\[!]))+S?(?<season>(?<!\\d)\\d{1,2}(?!\\d))"
        "(?<eps>(?:[ex]|\\W[ex]){1,2}\\d{2,3}(?!\\d)(?:(?:-|[ex]|\\W[ex]|_|-e){1,2}\\d{2,3}(?!\\d))*))(?:[-_. ]|$)");
    static const QRegularExpression number2 = re("\\d{2,3}"), number1 = re("\\d{1,2}");
    if (const auto m = standard.match(s); m.hasMatch()) {
        finishTitle(m.captured("title"));
        p.seasons = {m.captured("season").toInt()};
        QList<int> found;
        for (auto it = number2.globalMatch(m.captured("eps")); it.hasNext();)
            found.append(it.next().captured().toInt());
        p.episodes = detail::range(found.first(), found.last());
        return p;
    }
    // Several seasons: S01-S04, Season 1-4, S01 S02 S03.
    static const QRegularExpression multiSeason = re(
        "^(?<title>.+?)(?:Complete[-_. ]Series)?[-_. ([]+(?:S|(?:Season|Series)[_. ])(?<first>\\d{1,2})(?!\\d)"
        "(?<more>(?:(?:[-_. ]|[-_. ]{3})(?:S|(?:Season|Series)[_. ])?\\d{1,2}(?!\\d))+)");
    if (const auto m = multiSeason.match(s); m.hasMatch()) {
        QList<int> found{m.captured("first").toInt()};
        for (auto it = number1.globalMatch(m.captured("more")); it.hasNext();)
            found.append(it.next().captured().toInt());
        finishTitle(m.captured("title"));
        p.seasons = found.size() == 2 ? detail::range(found.first(), found.last()) : found;
        p.fullSeason = true;
        return p;
    }
    // Daily: Title 2026.12.26 (and 26.12.2026 when the day can't be a month).
    static const QRegularExpression daily = re("^(?<title>.+?)\\W+(?<y>(?:19|20)\\d{2})[-_. ]+(?<m>[01]\\d)[-_. ]+(?<d>[0-3]\\d)(?![-_. ]*\\d)");
    if (const auto m = daily.match(s); m.hasMatch()) {
        const QDate date(m.captured("y").toInt(), m.captured("m").toInt(), m.captured("d").toInt());
        if (date.isValid()) {
            finishTitle(m.captured("title"));
            p.airDate = date;
            return p;
        }
    }
    static const QRegularExpression dailyDayFirst = re("^(?<title>.+?)\\W+(?<d>[0-3]\\d)[-_. ]+(?<m>[01]\\d)[-_. ]+(?<y>(?:19|20)\\d{2})(?!\\d)");
    if (const auto m = dailyDayFirst.match(s); m.hasMatch() && m.captured("d").toInt() > 12) { // both under 13: can't tell
        const QDate date(m.captured("y").toInt(), m.captured("m").toInt(), m.captured("d").toInt());
        if (date.isValid()) {
            finishTitle(m.captured("title"));
            p.airDate = date;
            return p;
        }
    }
    // One season: S02, Season 2, Series 2.
    static const QRegularExpression oneSeason = re("^(?<title>.+?)[-_. ([]+?(?:S|Season|Series)[-_. ]?(?<season>\\d{1,2})(?![-_. ]?\\d)(?:[-_. )\\]]|$)");
    if (const auto m = oneSeason.match(s); m.hasMatch()) {
        finishTitle(m.captured("title"));
        p.seasons = {m.captured("season").toInt()};
        p.fullSeason = true;
        return p;
    }
    // Anime without " - ": [Group] Title 12 (only with a group, or a number in a movie's name would be taken).
    static const QRegularExpression animeBare = re("^\\[[^\\]]+\\][-_. ]?(?<title>.+?)[-_. ]+(?<abs>(?<!\\d)\\d{2,4})(?!\\d|[ip])");
    static const QRegularExpression yearLike = re("^(?:19|20)\\d{2}$");
    if (const auto m = animeBare.match(s); m.hasMatch() && !yearLike.match(m.captured("abs")).hasMatch()) {
        finishTitle(m.captured("title"));
        p.absolute = {m.captured("abs").toInt()};
        return p;
    }
    // A movie: Title Year (Radarr's normal format; a year followed by another year is part of the title).
    static const QRegularExpression movie = re(
        "^(?<title>(?![(\\[]).+?)?(?:(?:[-_\\W](?<![)\\[!]))*(?<year>(?:1[89]|20)\\d{2}(?!p|i|(?:1[89]|20)\\d{2}|\\]|\\W+(?:1[89]|20)\\d{2})))+(?:\\W+|_|$)(?!\\\\)");
    static const QRegularExpression bracketed = re(
        "^(?<title>.+?)?(?:(?:[-_\\W](?<![)\\[!]))*(?<year>(?:1[89]|20)\\d{2}(?!p|i|\\d+|\\]|\\W\\d+)))+(?:\\W+|_|$)(?!\\\\)");
    static const QRegularExpression leading = re("^(?:\\[[^\\]]*\\][-_. ]*)+");
    QString stripped = s;
    stripped.remove(leading);
    for (const QRegularExpression *r : {&movie, &bracketed}) {
        if (const auto m = r->match(stripped); m.hasMatch() && !m.captured("title").trimmed().isEmpty()) {
            p.year = m.captured("year").toInt();
            p.title = detail::words(m.captured("title"));
            return p;
        }
    }
    // No year: its name is what comes before the first quality, source or codec word ("Film BDRip XviD-GRP").
    static const QRegularExpression rest = re(
        "[-_. ](?:S\\d|\\d{3,4}p\\b|[\\[(]|(?:bd|br|dvd|web|hd|tv)-?rip\\b|blu-?ray\\b|web-?dl\\b|hdtv\\b|x-?vid\\b|divx\\b|"
        "[xh]\\.?26[45]\\b|hevc\\b|avc\\b|4k\\b|uhd\\b|hdr\\b|remux\\b|\\d{2,3}fps\\b|multi\\b|proper\\b|repack\\b)");
    p.title = detail::words(stripped.section(rest, 0, 0));
    return p;
}

// Radarr's quality names, e.g. "WEBDL-1080p", "Bluray-2160p", "Remux-1080p".
inline QString qualityName(const Parsed &p)
{
    const QString res = QStringLiteral("%1p").arg(p.resolution >= 2160 ? 2160 : p.resolution >= 1080 ? 1080 : p.resolution >= 720 ? 720
                                                  : p.resolution >= 576 ? 576 : 480);
    if (p.source == QLatin1String("bluray"))
        return (p.remux && p.resolution >= 1080 ? QStringLiteral("Remux-") : QStringLiteral("Bluray-")) + res;
    if (p.source == QLatin1String("webdl"))
        return QStringLiteral("WEBDL-") + res;
    if (p.source == QLatin1String("webrip"))
        return QStringLiteral("WEBRip-") + res;
    if (p.source == QLatin1String("hdtv") || (p.source.isEmpty() && p.resolution > 0))
        return p.resolution >= 720 ? QStringLiteral("HDTV-") + res : QStringLiteral("SDTV");
    static const QHash<QString, QString> other{{"dvd", "DVD"}, {"scr", "DVDSCR"}, {"ts", "TELESYNC"}, {"tc", "TELECINE"},
                                               {"cam", "CAM"}, {"sdtv", "SDTV"}};
    return other.value(p.source, QStringLiteral("Unknown"));
}

// Higher is better, in Radarr's default order: resolution first, then source (Remux > Bluray > WEB-DL > WEBRip > HDTV).
inline int qualityRank(const Parsed &p)
{
    static const QHash<QString, int> low{{"cam", 1}, {"ts", 2}, {"tc", 3}, {"scr", 4}, {"sdtv", 5}, {"dvd", 6}};
    if (low.contains(p.source))
        return low.value(p.source);
    if (p.source.isEmpty() && p.resolution == 0)
        return 0;
    const int tier = p.resolution >= 2160 ? 4 : p.resolution >= 1080 ? 3 : p.resolution >= 720 ? 2 : 1;
    const int source = p.source == QLatin1String("bluray") ? (p.remux ? 5 : 4) : p.source == QLatin1String("webdl") ? 3
                     : p.source == QLatin1String("webrip") ? 2 : 1;
    return 10 + tier * 10 + source;
}

// "" when the release is this movie, else why not (shown to the user).
inline QString movieMismatch(const Parsed &p, const QString &title, int year)
{
    if (!p.seasons.isEmpty() || !p.absolute.isEmpty() || p.airDate.isValid())
        return QStringLiteral("A series' release");
    if (!sameName(p.title, title))
        return QStringLiteral("Another title: %1").arg(p.title);
    if (year > 0 && p.year > 0 && qAbs(p.year - year) > 1)
        return QStringLiteral("Another year: %1").arg(p.year);
    return {};
}

// "" when the release has this episode (episode -1: is this season's pack), else why not.
inline QString episodeMismatch(const Parsed &p, const QString &title, int season, int episode)
{
    static const QRegularExpression year(QStringLiteral("\\s*\\((?:19|20)\\d{2}\\)$")); // "Doctor Who (2005)"
    const QString wanted = QString(title).remove(year);
    if (!sameName(p.title, wanted) && !sameName(p.title, title))
        return QStringLiteral("Another title: %1").arg(p.title);
    if (p.seasons.isEmpty() && !p.absolute.isEmpty()) // placed already when TMDB's episodes are known (VoaAuto::resolve)
        return QStringLiteral("Numbered straight through (episode %1): can't tell the season").arg(p.absolute.first());
    if (p.seasons.isEmpty() && p.airDate.isValid())
        return QStringLiteral("A daily episode (%1): no episode aired that day").arg(p.airDate.toString(Qt::ISODate));
    if (p.seasons.isEmpty())
        return QStringLiteral("No season or episode in the name");
    if (!p.seasons.contains(season))
        return QStringLiteral("Another season");
    if (episode < 0)
        return p.fullSeason ? QString() : QStringLiteral("Single episodes, not the season");
    if (p.fullSeason || p.episodes.contains(episode))
        return {};
    return QStringLiteral("Another episode");
}

} // namespace ReleaseParser
