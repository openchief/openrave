#pragma once

#include "ReleaseParser.h"
#include "VoaProfiles.h"

#include <QDate>
#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>
#include <algorithm>
#include <tuple>

// What VOA's automation decides (build feature "voa", idea.md §7e stage 4), apart from the network and the database so
// it's tested in tests/voa_test.cpp: whether a release is for something wanted, and which of the candidates to grab.
namespace VoaAuto {

// A series' episodes as TMDB has them, to place releases that don't say SxxEyy: anime numbered straight through
// ("Frieren - 12"), by TMDB's "Absolute" episode group or, without one, by counting aired episodes in order (specials
// left out); and daily shows by air date.
struct EpisodeMap
{
    QHash<int, std::pair<int, int>> absolute; // straight-through number -> (season, episode)
    QHash<QDate, std::pair<int, int>> byDate;
};

struct Episode
{
    int season = 0, episode = 0;
    QDate aired;
    QString name; // its title, for file names
};

// order: the Absolute group's episodes in its order, as (season, episode); empty when TMDB has no such group.
inline EpisodeMap episodeMap(QList<Episode> episodes, const QList<std::pair<int, int>> &order)
{
    EpisodeMap m;
    std::sort(episodes.begin(), episodes.end(), [](const Episode &a, const Episode &b) { return std::tie(a.season, a.episode) < std::tie(b.season, b.episode); });
    int n = 0;
    for (const Episode &e : episodes) {
        if (e.aired.isValid())
            m.byDate.insert(e.aired, {e.season, e.episode});
        if (order.isEmpty() && e.season > 0)
            m.absolute.insert(++n, {e.season, e.episode});
    }
    for (int i = 0; i < order.size(); ++i)
        m.absolute.insert(i + 1, order[i]);
    return m;
}

// Gives a release that's numbered straight through, or by air date, its season and episodes (those in the first season
// it reaches); one already saying SxxEyy is left as it is.
inline void resolve(ReleaseParser::Parsed &p, const EpisodeMap &m)
{
    if (!p.seasons.isEmpty())
        return;
    if (p.airDate.isValid() && m.byDate.contains(p.airDate)) {
        const auto [season, episode] = m.byDate.value(p.airDate);
        p.seasons = {season};
        p.episodes = {episode};
        return;
    }
    for (const int n : std::as_const(p.absolute)) {
        if (!m.absolute.contains(n))
            continue;
        const auto [season, episode] = m.absolute.value(n);
        if (p.seasons.isEmpty())
            p.seasons = {season};
        if (season == p.seasons.first())
            p.episodes.append(episode);
    }
}

// Something a monitored title still wants: a movie, a series' episode, or a whole season (episode -1, as a pack).
struct Item
{
    bool movie = true;
    int tmdbId = 0, year = 0, season = -1, episode = -1;
    QString title;
    QString haveQuality; // what's there now ("" nothing)
    int haveScore = 0;
    QStringList aliases; // other names it goes by (anime's romanized title)
};

// Is this release for that item? From an RSS feed (rss) a movie must name its year: feeds are full of other films with
// the same name. A season pack counts for a season; an episode (or a range holding it) for an episode.
inline bool isFor(const ReleaseParser::Parsed &p, const Item &item, bool rss)
{
    if (!ReleaseParser::sameName(p.title, item.title)
        && std::none_of(item.aliases.cbegin(), item.aliases.cend(), [&](const QString &a) { return ReleaseParser::sameName(p.title, a); }))
        return false;
    if (item.movie) {
        if (!p.seasons.isEmpty() || !p.absolute.isEmpty() || p.airDate.isValid())
            return false;
        if (p.year == 0)
            return !rss;
        return item.year == 0 || qAbs(p.year - item.year) <= 1;
    }
    if (!p.seasons.contains(item.season))
        return false;
    return item.episode < 0 ? p.fullSeason : (!p.fullSeason && p.episodes.contains(item.episode));
}

struct Candidate
{
    int index = -1; // in the caller's list
    VoaProfiles::Verdict verdict;
    int seeders = 0;
    int proper = 0;
};

// The best candidate that improves on what's there (index -1 if none): the profile's quality order, then the custom
// formats' score, then PROPER, then seeds.
inline int best(const QList<Candidate> &candidates, const VoaProfiles::Profile &profile, const Item &item)
{
    int found = -1;
    const Candidate *top = nullptr;
    for (const Candidate &c : candidates) {
        if (!VoaProfiles::improves(profile, c.verdict, item.haveQuality, item.haveScore))
            continue;
        if (!top || std::tie(c.verdict.rank, c.verdict.score, c.proper, c.seeders)
                        > std::tie(top->verdict.rank, top->verdict.score, top->proper, top->seeders)) {
            top = &c;
            found = c.index;
        }
    }
    return found;
}

} // namespace VoaAuto
