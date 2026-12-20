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

    if (failures == 0)
        std::printf("PASS\n");
    return failures == 0 ? 0 : 1;
}
