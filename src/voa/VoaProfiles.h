#pragma once

#include "ReleaseParser.h"

#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QStringList>

// Quality profiles and custom formats (build feature "voa", idea.md §7e stage 4), as Radarr and Sonarr have them: a
// profile says which qualities are wanted, which one is enough (the cutoff) and how custom formats score; a custom
// format is a named set of conditions on a release. Kept in <home>/voa-profiles.json, to edit there or in Settings.
// Pure, so it's tested in tests/voa_test.cpp.
namespace VoaProfiles {

// Every quality ReleaseParser::qualityName gives, worst first (Radarr's order).
inline const QStringList &qualities()
{
    static const QStringList order{"Unknown", "CAM", "TELESYNC", "TELECINE", "DVDSCR", "SDTV", "DVD", "WEBRip-480p", "WEBDL-480p",
                                   "Bluray-480p", "WEBRip-576p", "WEBDL-576p", "Bluray-576p", "HDTV-720p", "WEBRip-720p",
                                   "WEBDL-720p", "Bluray-720p", "HDTV-1080p", "WEBRip-1080p", "WEBDL-1080p", "Bluray-1080p",
                                   "Remux-1080p", "HDTV-2160p", "WEBRip-2160p", "WEBDL-2160p", "Bluray-2160p", "Remux-2160p"};
    return order;
}

// One condition of a custom format. type: title or group (a regular expression, case-insensitive), resolution (480,
// 720, 1080, 2160), source (bluray, webdl, webrip, hdtv, dvd, remux...), codec (x264, x265, AV1, XviD) or hdr (HDR,
// HDR10+, DV, or "any"). negate turns it around; required means it must hold, else one of the others must.
struct Spec
{
    QString type, value;
    bool negate = false, required = false;
};

struct Format
{
    QString name;
    QList<Spec> specs;
};

struct Profile
{
    QString name;
    QStringList allowed; // qualities wanted
    QString cutoff; // once a file of this quality (or better) is there, no more upgrades
    bool upgrades = true;
    QHash<QString, int> scores; // custom format name -> score
    int minScore = 0; // a release must score at least this
    int cutoffScore = 0; // and upgrades go on until a file scores this much (with the cutoff met)
};

struct Set
{
    QList<Profile> profiles;
    QList<Format> formats;
    const Profile *profile(const QString &name) const
    {
        for (const Profile &p : profiles)
            if (p.name == name)
                return &p;
        return profiles.isEmpty() ? nullptr : &profiles.first();
    }
};

inline QStringList between(const QString &from, const QString &to)
{
    const qsizetype a = qualities().indexOf(from), b = qualities().indexOf(to);
    return a >= 0 && b >= a ? qualities().mid(a, b - a + 1) : QStringList();
}

// What a first start gets: as Radarr's own profiles.
inline Set defaults()
{
    Set s;
    s.profiles.append({"Any", between("SDTV", "Remux-2160p"), "WEBDL-1080p", true, {}, 0, 0});
    s.profiles.append({"HD", between("HDTV-720p", "Remux-1080p"), "Bluray-1080p", true, {}, 0, 0});
    s.profiles.append({"Ultra-HD", between("HDTV-2160p", "Remux-2160p"), "Remux-2160p", true, {}, 0, 0});
    return s;
}

inline bool specMatches(const Spec &spec, const ReleaseParser::Parsed &p, const QString &title)
{
    bool hit = false;
    if (spec.type == QLatin1String("title") || spec.type == QLatin1String("group")) {
        const QRegularExpression re(spec.value, QRegularExpression::CaseInsensitiveOption);
        hit = re.isValid() && !spec.value.isEmpty() && re.match(spec.type == QLatin1String("title") ? title : p.group).hasMatch();
    } else if (spec.type == QLatin1String("resolution")) {
        hit = spec.value.toInt() == p.resolution;
    } else if (spec.type == QLatin1String("source")) {
        hit = spec.value == QLatin1String("remux") ? p.remux : spec.value.compare(p.source, Qt::CaseInsensitive) == 0;
    } else if (spec.type == QLatin1String("codec")) {
        hit = !p.codec.isEmpty() && spec.value.compare(p.codec, Qt::CaseInsensitive) == 0;
    } else if (spec.type == QLatin1String("hdr")) {
        hit = !p.hdr.isEmpty() && (spec.value == QLatin1String("any") || spec.value.compare(p.hdr, Qt::CaseInsensitive) == 0);
    }
    return hit != spec.negate;
}

// Radarr's rule: every required condition holds, and if there are others, at least one of them does.
inline bool formatMatches(const Format &f, const ReleaseParser::Parsed &p, const QString &title)
{
    bool anyOptional = false, optionalHit = false;
    for (const Spec &s : f.specs) {
        const bool hit = specMatches(s, p, title);
        if (s.required && !hit)
            return false;
        if (!s.required) {
            anyOptional = true;
            optionalHit = optionalHit || hit;
        }
    }
    return !f.specs.isEmpty() && (!anyOptional || optionalHit);
}

struct Verdict
{
    bool accepted = false;
    QString why; // why not
    QString quality;
    int rank = -1; // the quality's place in qualities(): higher is better
    int score = 0;
    QStringList formats; // those that matched
};

// What a profile makes of a release. seeders: -1 for Usenet (no seeds to count).
inline Verdict judge(const Profile &profile, const QList<Format> &formats, const ReleaseParser::Parsed &p, const QString &title, int seeders)
{
    Verdict v;
    v.quality = ReleaseParser::qualityName(p);
    v.rank = int(qualities().indexOf(v.quality));
    for (const Format &f : formats)
        if (formatMatches(f, p, title)) {
            v.formats.append(f.name);
            v.score += profile.scores.value(f.name);
        }
    if (!profile.allowed.contains(v.quality))
        v.why = QStringLiteral("%1 isn't wanted in “%2”").arg(v.quality, profile.name);
    else if (v.score < profile.minScore)
        v.why = QStringLiteral("Custom formats score %1; “%2” wants %3").arg(v.score).arg(profile.name).arg(profile.minScore);
    else if (seeders == 0)
        v.why = QStringLiteral("No seeds");
    v.accepted = v.why.isEmpty();
    return v;
}

// Is there still something to get, given a file of this quality and score? (No file: quality "".)
inline bool wantsMore(const Profile &profile, const QString &haveQuality, int haveScore)
{
    if (haveQuality.isEmpty())
        return true;
    if (!profile.upgrades)
        return false;
    return qualities().indexOf(haveQuality) < qualities().indexOf(profile.cutoff) || haveScore < profile.cutoffScore;
}

// Would this release improve on the file there: a better quality up to the cutoff, or the same quality scoring more
// (until the cutoff score)?
inline bool improves(const Profile &profile, const Verdict &v, const QString &haveQuality, int haveScore)
{
    if (!v.accepted || !wantsMore(profile, haveQuality, haveScore))
        return false;
    if (haveQuality.isEmpty())
        return true;
    const qsizetype have = qualities().indexOf(haveQuality), cutoff = qualities().indexOf(profile.cutoff);
    if (v.rank > have && have < cutoff)
        return true;
    return v.rank == have && v.score > haveScore && haveScore < profile.cutoffScore;
}

// The file, checked: names and patterns capped, qualities only those known, a cutoff among the wanted ones. Missing or
// unreadable, the defaults.
inline Set read(const QByteArray &json)
{
    const QJsonObject o = QJsonDocument::fromJson(json).object();
    if (o.isEmpty())
        return defaults();
    Set s;
    static const QStringList types{"title", "group", "resolution", "source", "codec", "hdr"};
    for (const QJsonValue &v : o.value("formats").toArray()) {
        const QJsonObject f = v.toObject();
        Format format{f.value("name").toString().simplified().left(100), {}};
        for (const QJsonValue &sv : f.value("specs").toArray()) {
            const QJsonObject so = sv.toObject();
            const QString type = so.value("type").toString();
            if (types.contains(type) && format.specs.size() < 20)
                format.specs.append({type, so.value("value").toString().left(500), so.value("negate").toBool(), so.value("required").toBool()});
        }
        if (!format.name.isEmpty() && s.formats.size() < 200)
            s.formats.append(format);
    }
    for (const QJsonValue &v : o.value("profiles").toArray()) {
        const QJsonObject p = v.toObject();
        Profile profile;
        profile.name = p.value("name").toString().simplified().left(100);
        for (const QJsonValue &q : p.value("allowed").toArray())
            if (qualities().contains(q.toString()) && !profile.allowed.contains(q.toString()))
                profile.allowed.append(q.toString());
        profile.cutoff = profile.allowed.contains(p.value("cutoff").toString()) ? p.value("cutoff").toString()
                       : profile.allowed.isEmpty() ? QString() : profile.allowed.last();
        profile.upgrades = p.value("upgrades").toBool(true);
        const QJsonObject scores = p.value("scores").toObject();
        for (auto it = scores.begin(); it != scores.end(); ++it)
            profile.scores.insert(it.key().left(100), qBound(-100000, it.value().toInt(), 100000));
        profile.minScore = qBound(-100000, p.value("minScore").toInt(), 100000);
        profile.cutoffScore = qBound(-100000, p.value("cutoffScore").toInt(), 100000);
        if (!profile.name.isEmpty() && !profile.allowed.isEmpty() && s.profiles.size() < 50)
            s.profiles.append(profile);
    }
    return s.profiles.isEmpty() ? defaults() : s;
}

inline QByteArray write(const Set &s)
{
    QJsonArray profiles, formats;
    for (const Profile &p : s.profiles) {
        QJsonObject scores;
        for (auto it = p.scores.cbegin(); it != p.scores.cend(); ++it)
            scores.insert(it.key(), it.value());
        profiles.append(QJsonObject{{"name", p.name}, {"allowed", QJsonArray::fromStringList(p.allowed)}, {"cutoff", p.cutoff},
                                    {"upgrades", p.upgrades}, {"scores", scores}, {"minScore", p.minScore}, {"cutoffScore", p.cutoffScore}});
    }
    for (const Format &f : s.formats) {
        QJsonArray specs;
        for (const Spec &sp : f.specs)
            specs.append(QJsonObject{{"type", sp.type}, {"value", sp.value}, {"negate", sp.negate}, {"required", sp.required}});
        formats.append(QJsonObject{{"name", f.name}, {"specs", specs}});
    }
    return QJsonDocument(QJsonObject{{"profiles", profiles}, {"formats", formats}}).toJson(QJsonDocument::Indented);
}

} // namespace VoaProfiles
