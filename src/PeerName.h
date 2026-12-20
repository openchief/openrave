#pragma once

#include <QString>

// Usernames are typed by peers, so they are untrusted display text.
namespace PeerName {

constexpr int MaxLength = 24;

// Drops control and invisible formatting characters (newlines, RTL overrides, zero-width marks)
// that could break layout or fake another name, collapses whitespace, and caps the length.
inline QString clean(const QString &raw)
{
    QString out;
    out.reserve(raw.size());
    for (const QChar c : raw) {
        if (c.isSpace()) { // tabs/newlines separate words: keep them as a space
            out.append(QLatin1Char(' '));
            continue;
        }
        const auto cat = c.category();
        if (cat == QChar::Other_Control || cat == QChar::Other_Format)
            continue;
        out.append(c);
    }
    out = out.simplified().left(MaxLength);
    // Don't leave half of a surrogate pair (emoji) at the cut.
    if (!out.isEmpty() && out.back().isHighSurrogate())
        out.chop(1);
    return out;
}

// "name (a1b2c3)", or just "a1b2c3" when the peer set no name. The short id keeps two "Alice"s apart.
inline QString label(const QString &rawName, const QString &peerId)
{
    const QString name = clean(rawName);
    const QString id = peerId.left(6);
    return name.isEmpty() ? id : name + QStringLiteral(" (") + id + QLatin1Char(')');
}

} // namespace PeerName
