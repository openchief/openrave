#pragma once

#include <QDateTime>
#include <QDirIterator>
#include <QFileInfo>
#include <QString>

#include <algorithm>

// Caches stay bounded: at startup (off the main thread, main.cpp), files older than their age go, then the oldest
// until the folder is under its size. Everything here can be fetched again; nothing the user made lives in these
// folders (favourites, settings and the identity are elsewhere in AppHome).
namespace CacheTrim {

// Trims dir (recursively): removes files whose name matches one of nameFilters and that are older than maxDays, then
// the oldest of the rest until the total is at most maxBytes. Returns how many files went.
inline int trim(const QString &dir, const QStringList &nameFilters, int maxDays, qint64 maxBytes)
{
    const QDateTime cutoff = QDateTime::currentDateTime().addDays(-maxDays);
    QList<QFileInfo> kept;
    qint64 total = 0;
    int removed = 0;
    for (QDirIterator it(dir, nameFilters, QDir::Files | QDir::NoSymLinks, QDirIterator::Subdirectories); it.hasNext();) {
        const QFileInfo f = it.nextFileInfo();
        if (f.lastModified() < cutoff) {
            removed += QFile::remove(f.filePath()) ? 1 : 0;
            continue;
        }
        kept.append(f);
        total += f.size();
    }
    std::sort(kept.begin(), kept.end(), [](const QFileInfo &a, const QFileInfo &b) { return a.lastModified() < b.lastModified(); });
    for (const QFileInfo &f : std::as_const(kept)) {
        if (total <= maxBytes)
            break;
        if (QFile::remove(f.filePath())) {
            total -= f.size();
            ++removed;
        }
    }
    return removed;
}

// What OpenRave caches under its home (AppHome.h): TMDB answers and artwork, and the web-video lookups' results.
inline void run(const QString &home)
{
    trim(home + QStringLiteral("/metadata"), {QStringLiteral("*")}, 60, qint64(1) << 30); // 1 GiB of TMDB data and art
    trim(home + QStringLiteral("/video"), {QStringLiteral("result-*.json")}, 7, qint64(16) << 20); // streams expire in hours
}

} // namespace CacheTrim
