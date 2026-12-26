#pragma once

#include "MediaLinksData.h"
#include "ReleaseParser.h"
#include "VoaAuto.h"

#include <QDir>
#include <QFileInfo>
#include <QList>
#include <QString>

// Where a finished download's files go, and which (build feature "voa", idea.md §7e stage 3): named as Radarr and
// Sonarr name them by default, inside the user's Movies and Series folders. Pure, so it's tested in tests/voa_test.cpp;
// Indexers does the moving.
namespace VoaImport {

constexpr qint64 SampleSize = 300LL * 1024 * 1024; // a "sample" smaller than this is a preview, not the film

struct File
{
    QString path;
    qint64 size = 0;
};

// A safe file or folder name: no characters Windows or macOS refuse, no dots or spaces at the ends, never "." or "..",
// so nothing from a release or TMDB can point outside the library folder. ":" becomes " -", as Radarr does.
inline QString safeName(QString name)
{
    name.replace(QStringLiteral(": "), QStringLiteral(" - ")).replace(QLatin1Char(':'), QLatin1Char('-'));
    static const QRegularExpression bad(QStringLiteral("[\\\\/*?\"<>|\\x00-\\x1f]"));
    name.remove(bad);
    name = name.simplified();
    while (name.startsWith(QLatin1Char('.')))
        name = name.mid(1).trimmed();
    while (name.endsWith(QLatin1Char('.')))
        name.chop(1), name = name.trimmed();
    return name.left(180); // room for the rest of the path on systems with short limits
}

inline QString withYear(const QString &title, int year)
{
    return year > 0 ? QStringLiteral("%1 (%2)").arg(title).arg(year) : title;
}

inline QString extension(const QString &path)
{
    const QString name = QFileInfo(path).fileName();
    const qsizetype dot = name.lastIndexOf(QLatin1Char('.'));
    return dot > 0 ? name.mid(dot).toLower() : QString();
}

// Movies/Title (Year)/Title (Year) Quality.ext
inline QString movieFile(const QString &root, const QString &title, int year, const QString &quality, const QString &ext)
{
    const QString name = safeName(withYear(title, year));
    const QString file = safeName(name + (quality.isEmpty() ? QString() : QLatin1Char(' ') + quality)) + ext;
    return QDir(root).filePath(name + QLatin1Char('/') + file);
}

// Series/Title (Year)/Season 01/Title (Year) - S01E02[-E03] - Episode Name Quality.ext
inline QString episodeFile(const QString &root, const QString &title, int year, int season, const QList<int> &episodes,
                           const QString &episodeName, const QString &quality, const QString &ext)
{
    const QString series = safeName(withYear(title, year));
    QString code = QStringLiteral("S%1").arg(season, 2, 10, QLatin1Char('0'));
    for (int i = 0; i < episodes.size(); ++i)
        code += (i ? QStringLiteral("-E") : QStringLiteral("E")) + QStringLiteral("%1").arg(episodes[i], 2, 10, QLatin1Char('0'));
    QString file = series + QStringLiteral(" - ") + code;
    if (!episodeName.isEmpty())
        file += QStringLiteral(" - ") + episodeName;
    if (!quality.isEmpty())
        file += QLatin1Char(' ') + quality;
    return QDir(root).filePath(series + QStringLiteral("/Season %1/").arg(season, 2, 10, QLatin1Char('0')) + safeName(file) + ext);
}

inline bool isSample(const File &f)
{
    static const QRegularExpression sample(QStringLiteral("(?:^|[-_. \\[(])sample(?:[-_. \\])]|$)"), QRegularExpression::CaseInsensitiveOption);
    return f.size < SampleSize && sample.match(QFileInfo(f.path).completeBaseName()).hasMatch();
}

inline bool isSubtitle(const QString &path)
{
    static const QStringList ext{".srt", ".ass", ".ssa", ".sub", ".vtt", ".idx"};
    return ext.contains(extension(path));
}

// A movie: its biggest video that isn't a sample; "" if there's none.
inline QString movieVideo(const QList<File> &files)
{
    const File *best = nullptr;
    for (const File &f : files)
        if (MediaLinksData::isVideo(f.path) && !isSample(f) && (!best || f.size > best->size))
            best = &f;
    return best ? best->path : QString();
}

// A series' download: each video that isn't a sample, with the season and episodes its name gives (a single file
// with none, in a download for one episode, is that episode). Videos it can't place are left out.
struct Placed
{
    QString path;
    int season = -1;
    QList<int> episodes;
};
inline QList<Placed> episodeVideos(const QList<File> &files, int wantedSeason, int wantedEpisode, const VoaAuto::EpisodeMap &map = {})
{
    QList<Placed> out;
    QList<const File *> videos;
    for (const File &f : files)
        if (MediaLinksData::isVideo(f.path) && !isSample(f))
            videos.append(&f);
    for (const File *f : std::as_const(videos)) {
        ReleaseParser::Parsed p = ReleaseParser::parse(QFileInfo(f->path).fileName());
        VoaAuto::resolve(p, map); // "[Group] Show - 12.mkv", "Show.2026.12.26.mkv"
        if (!p.seasons.isEmpty() && !p.episodes.isEmpty())
            out.append({f->path, p.seasons.first(), p.episodes});
        else if (videos.size() == 1 && wantedEpisode >= 0)
            out.append({f->path, wantedSeason, {wantedEpisode}});
    }
    return out;
}

// Subtitles that go with a video: beside it with the same name (and maybe a language: "Film.en.srt"), or in a Subs
// folder of the download. What follows the video's name is kept, so "Film.en.srt" becomes "<new name>.en.srt".
inline QList<std::pair<QString, QString>> subtitlesFor(const QString &video, const QList<File> &files)
{
    QList<std::pair<QString, QString>> out; // path, the end to keep (".en.srt")
    const QFileInfo v(video);
    const QString stem = v.completeBaseName();
    for (const File &f : files) {
        if (!isSubtitle(f.path))
            continue;
        const QFileInfo s(f.path);
        if (s.absolutePath() == v.absolutePath() && s.fileName().startsWith(stem + QLatin1Char('.')))
            out.append({f.path, s.fileName().mid(stem.size())});
        else if (s.absolutePath().endsWith(QStringLiteral("/Subs"), Qt::CaseInsensitive))
            out.append({f.path, QLatin1Char('.') + s.fileName()}); // "Subs/English.srt" -> ".English.srt"
    }
    return out;
}

} // namespace VoaImport
