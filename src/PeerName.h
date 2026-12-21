#pragma once

#include <QString>

// Usernames are typed by peers, so they are untrusted display text.
namespace PeerName {

constexpr int MaxLength = 24;

// Characters that render as blank but aren't spaces or format characters, so they could fake an empty name.
inline bool isBlankFiller(char32_t u)
{
    return u == 0x115F || u == 0x1160 || u == 0x3164 || u == 0xFFA0 || u == 0x2800;
}

// Letters, digits, punctuation and symbols: what makes a name actually readable.
inline bool isVisible(char32_t u)
{
    const auto cat = QChar::category(u);
    return (cat >= QChar::Number_DecimalDigit && cat <= QChar::Number_Other) || cat >= QChar::Letter_Uppercase;
}

// Reads the code point at i (joining a surrogate pair) and moves i past it.
inline char32_t next(const QString &s, qsizetype &i)
{
    const QChar c = s.at(i++);
    if (c.isHighSurrogate() && i < s.size() && s.at(i).isLowSurrogate())
        return QChar::surrogateToUcs4(c, s.at(i++));
    return c.unicode();
}

// Drops control and invisible formatting characters (newlines, RTL overrides, zero-width spaces, tag
// characters) that could break layout or fake another name, keeps the zero-width (non-)joiner that
// emoji sequences and Persian/Indic text need, collapses whitespace, and caps the length.
// Used for names and, with a longer cap, for chat text.
inline QString clean(const QString &raw, int maxLength = MaxLength)
{
    QString out;
    out.reserve(raw.size());
    int marks = 0; // combining marks in a row
    for (qsizetype i = 0; i < raw.size();) {
        const char32_t u = next(raw, i);
        if (QChar::isSpace(u)) { // tabs/newlines separate words: keep them as a space
            out.append(QLatin1Char(' '));
            continue;
        }
        const auto cat = QChar::category(u);
        const bool joiner = u == 0x200C || u == 0x200D;
        const bool mark = cat == QChar::Mark_NonSpacing || cat == QChar::Mark_Enclosing;
        if (cat == QChar::Other_Surrogate || cat == QChar::Other_PrivateUse || cat == QChar::Other_NotAssigned
            || isBlankFiller(u) || ((cat == QChar::Other_Control || cat == QChar::Other_Format) && !joiner))
            continue;
        // Stacked marks ("zalgo") smear over other lines; real scripts rarely need more than 3 in a row.
        marks = mark ? marks + 1 : 0;
        if (marks > 3)
            continue;
        out.append(QChar::fromUcs4(u));
    }
    out = out.simplified().left(maxLength);
    if (!out.isEmpty() && out.back().isHighSurrogate()) // don't leave half of an emoji at the cut
        out.chop(1);
    out = out.trimmed(); // the cut can land right after a space

    // Only joiners, combining marks or variation selectors left: that's no name at all.
    for (qsizetype i = 0; i < out.size();) {
        if (isVisible(next(out, i)))
            return out;
    }
    return {};
}

// "name (a1b2c3)", or just "a1b2c3" when the peer set no name. The short id keeps two "Alice"s apart.
inline QString label(const QString &rawName, const QString &peerId, int idChars = 6)
{
    const QString name = clean(rawName);
    const QString id = peerId.left(idChars);
    return name.isEmpty() ? id : name + QStringLiteral(" (") + id + QLatin1Char(')');
}

} // namespace PeerName
