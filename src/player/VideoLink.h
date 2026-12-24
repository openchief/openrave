#pragma once

#include <QRegularExpression>
#include <QString>
#include <QUrl>
#include <QUrlQuery>

// The 11-character video ID in what someone pasted: a bare ID, or a link with it in ?v= or as a path segment
// (/<id>, /shorts/<id>, /embed/<id>, /live/<id>). Only the ID is kept; the link itself never reaches mpv or the
// room. The host isn't checked (its name stays out of the code), so a link that ends in a stream or media file's
// extension is never an ID: it's a stream, played as one. Anything else that isn't a real video fails in the
// resolver (resolver/resolve.mjs).
// shortcut: a stream link with no extension and an ID-shaped last segment is still looked up as a video
namespace VideoLink {

inline bool isId(const QString &s)
{
    static const QRegularExpression re(QStringLiteral("^[A-Za-z0-9_-]{11}$"));
    return re.match(s).hasMatch();
}

// Empty when there's no ID in it.
inline QString id(const QString &pasted)
{
    const QString text = pasted.trimmed();
    if (isId(text))
        return text;
    QUrl url = QUrl::fromUserInput(text); // also takes links without https://
    if (!url.isValid() || (url.scheme() != QLatin1String("https") && url.scheme() != QLatin1String("http")))
        return {};
    static const QRegularExpression media(QStringLiteral("\\.(m3u8?|ts|mpd|mp4|m4v|mkv|webm|mov|avi|flv|mp3|aac|m4a|ogg|opus|flac)$"),
                                          QRegularExpression::CaseInsensitiveOption);
    if (media.match(url.path()).hasMatch())
        return {};
    if (const QString v = QUrlQuery(url).queryItemValue(QStringLiteral("v")); isId(v))
        return v;
    const QStringList parts = url.path().split(QLatin1Char('/'), Qt::SkipEmptyParts);
    if (parts.size() == 1 && isId(parts[0]))
        return parts[0]; // short links
    if (parts.size() == 2 && isId(parts[1])
        && QStringList{QStringLiteral("shorts"), QStringLiteral("embed"), QStringLiteral("live"), QStringLiteral("v")}.contains(parts[0]))
        return parts[1];
    return {};
}

} // namespace VideoLink
