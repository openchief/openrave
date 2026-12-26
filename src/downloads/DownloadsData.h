#pragma once

#include <QCryptographicHash>
#include <QRegularExpression>
#include <QString>
#include <QStringList>
#include <QUrlQuery>
#include <QVariantMap>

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

// The IDs a torrent may be listed under (its v1 info hash, or its v2 hash cut to 20 bytes, in hex), from a magnet: so
// what VOA grabbed can be found again in the client's list, whichever one the client uses.
inline QStringList idsOfMagnet(const QString &magnet)
{
    QStringList ids;
    static const QRegularExpression btih(QStringLiteral("urn:btih:([0-9a-fA-F]{40})")), btmh(QStringLiteral("urn:btmh:1220([0-9a-fA-F]{40})"));
    if (const auto m = btih.match(magnet); m.hasMatch())
        ids.append(m.captured(1).toLower());
    if (const auto m = btmh.match(magnet); m.hasMatch())
        ids.append(m.captured(1).toLower());
    return ids;
}

namespace detail {
// The end of the bencoded value at pos, or -1 if it's broken (or nested too deep).
inline qsizetype skipBencode(const QByteArray &b, qsizetype pos, int depth = 0)
{
    if (pos >= b.size() || depth > 64)
        return -1;
    const char c = b[pos];
    if (c == 'i') {
        const qsizetype e = b.indexOf('e', pos);
        return e < 0 ? -1 : e + 1;
    }
    if (c == 'l' || c == 'd') {
        ++pos;
        while (pos < b.size() && b[pos] != 'e')
            if ((pos = skipBencode(b, pos, depth + 1)) < 0)
                return -1;
        return pos < b.size() ? pos + 1 : -1;
    }
    const qsizetype colon = b.indexOf(':', pos);
    bool ok = false;
    const qint64 n = colon > pos && colon - pos < 12 ? b.mid(pos, colon - pos).toLongLong(&ok) : -1;
    return ok && n >= 0 && colon + 1 + n <= b.size() ? colon + 1 + n : -1;
}
} // namespace detail

// The same from a .torrent file: SHA-1 (v1) and SHA-256 cut to 20 bytes (v2) of its bencoded "info" part.
inline QStringList idsOfTorrent(const QByteArray &torrent)
{
    if (!torrent.startsWith('d'))
        return {};
    for (qsizetype pos = 1; pos < torrent.size() && torrent[pos] != 'e';) {
        const qsizetype keyEnd = detail::skipBencode(torrent, pos);
        if (keyEnd < 0)
            return {};
        const bool info = torrent.mid(pos, keyEnd - pos) == "4:info";
        const qsizetype valueEnd = detail::skipBencode(torrent, keyEnd);
        if (valueEnd < 0)
            return {};
        if (info) {
            if (torrent[keyEnd] != 'd') // a torrent's info is a dictionary
                return {};
            const QByteArray span = torrent.mid(keyEnd, valueEnd - keyEnd);
            return {QString::fromLatin1(QCryptographicHash::hash(span, QCryptographicHash::Sha1).toHex()),
                    QString::fromLatin1(QCryptographicHash::hash(span, QCryptographicHash::Sha256).left(20).toHex())};
        }
        pos = valueEnd;
    }
    return {};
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

// The client's options, as config.ini's [downloads] and Settings → Downloads have them. fromMap takes whatever was
// there and keeps only what checks out: a value of the wrong kind or out of range falls back to its default.
struct Options
{
    int downloadLimit = 0, uploadLimit = 0; // KB/s; 0 is no limit
    bool limitLocal = false; // the limits also for peers on the local network (left out, as libtorrent and qBittorrent do)
    bool seeding = true; // off: a torrent stops as soon as it's downloaded
    double ratioLimit = 1; // while seeding, stop here (0 none)
    int seedDays = 7; // or after this many days of it (0 none)
    int maxActiveDownloads = 3, maxActiveSeeds = 5; // the rest wait, queued
    int maxConnections = 200;
    int listenPort = 6881; // 0: any free port
    bool portForwarding = true; // UPnP and NAT-PMP
    bool dht = true, localPeers = true;
    QString encryption = QStringLiteral("prefer"); // prefer, require or off
    bool sequential = false; // download in order, to play while downloading
    bool debugLog = false; // <home>/downloads/client.log
};

inline Options fromMap(const QVariantMap &m)
{
    Options o;
    auto number = [&m](const char *key, double fallback, double low, double high) {
        bool ok = false;
        const double v = m.value(QLatin1String(key)).toDouble(&ok);
        return ok && v >= low && v <= high ? v : fallback;
    };
    auto flag = [&m](const char *key, bool fallback) {
        const QVariant v = m.value(QLatin1String(key));
        if (v.typeId() == QMetaType::Bool)
            return v.toBool();
        const QString t = v.toString().trimmed().toLower(); // config.ini gives text
        return t == QLatin1String("true") || t == QLatin1String("1") ? true
             : t == QLatin1String("false") || t == QLatin1String("0") ? false : fallback;
    };
    o.downloadLimit = int(number("downloadLimit", o.downloadLimit, 0, 10000000));
    o.uploadLimit = int(number("uploadLimit", o.uploadLimit, 0, 10000000));
    o.limitLocal = flag("limitLocal", o.limitLocal);
    o.seeding = flag("seeding", o.seeding);
    o.ratioLimit = number("ratioLimit", o.ratioLimit, 0, 100);
    o.seedDays = int(number("seedDays", o.seedDays, 0, 3650));
    o.maxActiveDownloads = int(number("maxActiveDownloads", o.maxActiveDownloads, 1, 100));
    o.maxActiveSeeds = int(number("maxActiveSeeds", o.maxActiveSeeds, 0, 100));
    o.maxConnections = int(number("maxConnections", o.maxConnections, 10, 5000));
    const double port = number("listenPort", o.listenPort, 0, 65535);
    o.listenPort = port == 0 || port >= 1024 ? int(port) : o.listenPort; // ports below 1024 need root
    o.portForwarding = flag("portForwarding", o.portForwarding);
    o.dht = flag("dht", o.dht);
    o.localPeers = flag("localPeers", o.localPeers);
    const QString enc = m.value(QStringLiteral("encryption")).toString();
    o.encryption = enc == QLatin1String("prefer") || enc == QLatin1String("require") || enc == QLatin1String("off") ? enc : o.encryption;
    o.sequential = flag("sequential", o.sequential);
    o.debugLog = flag("debugLog", o.debugLog);
    return o;
}

inline QVariantMap toMap(const Options &o)
{
    return {{"downloadLimit", o.downloadLimit}, {"uploadLimit", o.uploadLimit}, {"limitLocal", o.limitLocal}, {"seeding", o.seeding},
            {"ratioLimit", o.ratioLimit}, {"seedDays", o.seedDays}, {"maxActiveDownloads", o.maxActiveDownloads},
            {"maxActiveSeeds", o.maxActiveSeeds}, {"maxConnections", o.maxConnections}, {"listenPort", o.listenPort},
            {"portForwarding", o.portForwarding}, {"dht", o.dht}, {"localPeers", o.localPeers},
            {"encryption", o.encryption}, {"sequential", o.sequential}, {"debugLog", o.debugLog}};
}

// Done seeding: at once when seeding is off, else at either limit.
inline bool finishedSeeding(const Options &o, double ratio, qint64 seedSeconds)
{
    return !o.seeding || seedingDone(ratio, seedSeconds, o.ratioLimit, o.seedDays);
}

} // namespace DownloadsData
