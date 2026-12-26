#pragma once

#include <QRegularExpression>
#include <QString>
#include <QUrlQuery>

// The download client's rules that don't need libtorrent or the network (build feature "downloads"), unit-tested in
// tests/downloads_test.cpp.
namespace DownloadsData {

constexpr qsizetype MaxMagnet = 8 * 1024; // a magnet with a long tracker list fits
constexpr qint64 MaxTorrentFile = 32 * 1024 * 1024; // a .torrent's piece list, for a very large torrent

// A magnet link that names a torrent: magnet:? with xt=urn:btih: (40 hex or 32 base32) or urn:btmh: (a v2 hash).
inline bool isMagnet(const QString &text)
{
    if (text.size() > MaxMagnet || !text.startsWith(QLatin1String("magnet:?"), Qt::CaseInsensitive))
        return false;
    static const QRegularExpression hash(QStringLiteral("^urn:(btih:([0-9a-f]{40}|[a-z2-7]{32})|btmh:1220[0-9a-f]{64})$"),
                                         QRegularExpression::CaseInsensitiveOption);
    const QUrlQuery query(text.mid(8));
    for (const auto &item : query.queryItems(QUrl::FullyDecoded))
        if (item.first == QLatin1String("xt") && hash.match(item.second).hasMatch())
            return true;
    return false;
}

// A torrent's ID as qBittorrent and our list give it: its info hash in hex (v1, or a v2 hash cut to 20 bytes).
inline bool isTorrentId(const QString &id)
{
    static const QRegularExpression hex(QStringLiteral("^[0-9a-f]{40}$"));
    return hex.match(id).hasMatch();
}

// Seeding is done once either limit is reached; a limit of 0 or less is none.
inline bool seedingDone(double ratio, qint64 seedSeconds, double ratioLimit, int seedDays)
{
    return (ratioLimit > 0 && ratio >= ratioLimit) || (seedDays > 0 && seedSeconds >= qint64(seedDays) * 86400);
}

// Uploaded over downloaded, as qBittorrent counts it; a torrent we already had counts against its size.
inline double ratio(qint64 uploaded, qint64 downloaded, qint64 size)
{
    const qint64 base = qMax(downloaded, size);
    return base > 0 ? double(uploaded) / double(base) : 0;
}

// Our states, for both clients: metadata, checking, queued, downloading, seeding, paused, done (seeded to its limit),
// error.
inline QString qbtState(const QString &s)
{
    if (s == QLatin1String("error") || s == QLatin1String("missingFiles") || s == QLatin1String("unknown"))
        return QStringLiteral("error");
    if (s == QLatin1String("metaDL") || s == QLatin1String("forcedMetaDL"))
        return QStringLiteral("metadata");
    if (s.startsWith(QLatin1String("checking")) || s == QLatin1String("moving"))
        return QStringLiteral("checking");
    if (s.startsWith(QLatin1String("queued")))
        return QStringLiteral("queued");
    if (s == QLatin1String("pausedUP") || s == QLatin1String("stoppedUP"))
        return QStringLiteral("done"); // qBittorrent stops a finished torrent at its share limit; we gave it ours
    if (s == QLatin1String("pausedDL") || s == QLatin1String("stoppedDL"))
        return QStringLiteral("paused");
    if (s == QLatin1String("uploading") || s == QLatin1String("stalledUP") || s == QLatin1String("forcedUP"))
        return QStringLiteral("seeding");
    return QStringLiteral("downloading"); // downloading, stalledDL, forcedDL
}

} // namespace DownloadsData
