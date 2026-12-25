#pragma once

#include <QCryptographicHash>
#include <QFile>
#include <QRegularExpression>
#include <QStringList>

// The pure parts of linking files to titles (MediaLinks.h), kept apart so they can be tested without a database.
namespace MediaLinksData {

constexpr qint64 HashChunk = 64 * 1024;

inline bool validKind(const QString &kind) { return kind == QLatin1String("movie") || kind == QLatin1String("tv"); }
inline bool validId(qint64 id) { return id > 0 && id < 1000000000000; } // a TMDB id, as FavoritesData::validId
inline bool validNumber(int n) { return n >= 0 && n <= 9999; } // a season or episode number
inline bool validHash(const QString &hash)
{
    static const QRegularExpression hex(QStringLiteral("^[0-9a-f]{40}$"));
    return hex.match(hash).hasMatch();
}

inline bool isVideo(const QString &fileName)
{
    static const QStringList ext{"mkv", "mp4", "m4v", "avi", "mov", "webm", "ts", "m2ts", "wmv", "flv", "mpg", "mpeg", "ogv"};
    const qsizetype dot = fileName.lastIndexOf(QLatin1Char('.'));
    return dot > 0 && ext.contains(fileName.mid(dot + 1).toLower());
}

// The season and episode a file name gives ("Show.S01E02.mkv", "show 1x02.mp4"); {-1, -1} if none.
inline std::pair<int, int> episodeOf(const QString &fileName)
{
    static const QRegularExpression se(QStringLiteral("(?<![A-Za-z0-9])[Ss](\\d{1,3})[ ._-]?[Ee](\\d{1,4})(?!\\d)"));
    static const QRegularExpression x(QStringLiteral("(?<!\\d)(\\d{1,2})x(\\d{2,3})(?!\\d)"));
    for (const QRegularExpression *re : {&se, &x})
        if (const QRegularExpressionMatch m = re->match(fileName); m.hasMatch())
            return {m.captured(1).toInt(), m.captured(2).toInt()};
    return {-1, -1};
}

// What proves two copies are the same file (idea.md §7b): its size and its first and last 64 KB, so a 20 GB file
// takes two small reads. SHA-1 of those, in hex; empty if the file can't be read.
inline QString fileHash(const QString &path, qint64 *size = nullptr)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    const qint64 n = f.size();
    QCryptographicHash h(QCryptographicHash::Sha1);
    h.addData(QByteArray::number(n));
    h.addData(f.read(HashChunk));
    if (n > HashChunk && f.seek(qMax(HashChunk, n - HashChunk)))
        h.addData(f.read(HashChunk));
    if (size)
        *size = n;
    return QString::fromLatin1(h.result().toHex());
}

} // namespace MediaLinksData
