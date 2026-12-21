// Checks PeerName::clean/label, the gate for peer-supplied usernames. Run with ctest.
#include "PeerName.h"

#include <cstdio>

static int failures = 0;

static void expect(const QString &got, const QString &want, const char *what)
{
    if (got == want)
        return;
    ++failures;
    std::printf("FAIL %s: got \"%s\", want \"%s\"\n", what, qPrintable(got), qPrintable(want));
}

int main()
{
    const QString id = QStringLiteral("a1b2c3d4e5f6");

    expect(PeerName::label({}, id), "a1b2c3", "no name shows the short id");
    expect(PeerName::label("Alice", id), "Alice (a1b2c3)", "name + short id");
    expect(PeerName::clean("  Al\n\tice  "), "Al ice", "newlines/tabs collapse");
    expect(PeerName::clean(QString("Al") + QChar(0x202E) + "ecila"), "Alecila", "RTL override removed");
    expect(PeerName::clean(QString("Bo") + QChar(0x200B) + "b"), "Bob", "zero-width space removed");
    expect(PeerName::clean(QString(30, 'x')), QString(24, 'x'), "capped at 24");
    // 23 letters + an emoji (2 UTF-16 units): the cut at 24 would split the emoji, so drop it whole.
    expect(PeerName::clean(QString(23, 'x') + QString::fromUtf8("😀")), QString(23, 'x'), "no half emoji");
    expect(PeerName::clean(QString::fromUtf8("ദീപ")), QString::fromUtf8("ദീപ"), "non-Latin kept");
    expect(PeerName::label(QString(1, QChar(0x200B)), id), "a1b2c3", "invisible-only name counts as none");

    // Above U+FFFF: Unicode tag characters are invisible format characters too.
    expect(PeerName::label(QString::fromUcs4(U"\U000E0041\U000E0042"), id), "a1b2c3", "tag-character-only name counts as none");
    expect(PeerName::clean(QString::fromUcs4(U"Al\U000E0041")), "Al", "tag characters removed");
    // Joiners stay: emoji sequences and Persian need them.
    const QString family = QString::fromUcs4(U"\U0001F468\u200D\U0001F469\u200D\U0001F467");
    expect(PeerName::clean(family), family, "ZWJ emoji sequence kept whole");
    const QString persian = QString::fromUcs4(U"می\u200Cخواهم");
    expect(PeerName::clean(persian), persian, "ZWNJ in Persian kept");
    // A cut right after a space leaves no trailing space.
    expect(PeerName::clean(QString(23, 'x') + " yyy"), QString(23, 'x'), "no trailing space after the cut");
    // Blank-looking fillers and invisible-only leftovers count as no name.
    expect(PeerName::label(QString(3, QChar(0x3164)), id), "a1b2c3", "Hangul filler name counts as none");
    expect(PeerName::label(QString(QChar(0x200D)), id), "a1b2c3", "joiner-only name counts as none");
    expect(PeerName::label(QString(QChar(0x034F)), id), "a1b2c3", "combining-mark-only name counts as none");
    // Private-use and unassigned code points show as boxes: dropped.
    expect(PeerName::clean(QString::fromUcs4(U"Al\uE000ice\U000E0080")), "Alice", "private-use/unassigned removed");
    // At most 3 combining marks in a row ("zalgo").
    expect(PeerName::clean(QString::fromUcs4(U"a\u0301\u0302\u0303\u0304\u0305")), QString::fromUcs4(U"a\u0301\u0302\u0303"), "stacked marks capped");
    expect(PeerName::label("Alice", id, 12), "Alice (a1b2c3d4e5f6)", "longer id on request");

    // Chat text gets the same cleaning with the chat cap (P2PBridge::MaxChatLength).
    expect(PeerName::clean(QString("hi ") + QChar(0x202E) + "there", 4000), "hi there", "RTL override removed from chat");
    expect(PeerName::clean(QString(5000, 'x'), 4000), QString(4000, 'x'), "chat capped at 4000, not 24");
    expect(PeerName::clean(QString(2, QChar(0x200B)), 4000), "", "invisible-only chat is empty");

    if (failures == 0)
        std::printf("PASS\n");
    return failures == 0 ? 0 : 1;
}
