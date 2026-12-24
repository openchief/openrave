// Checks CacheTrim::trim: old files go, then the oldest until the folder fits, and only files matching the filters.
#include "CacheTrim.h"

#include <QFile>
#include <QTemporaryDir>

#include <cstdio>
#include <cstdlib>

static void expect(bool ok, const char *what)
{
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        std::exit(1);
    }
}

// A file of `size` bytes last changed `daysAgo` days ago.
static void make(const QString &path, int size, int daysAgo)
{
    QFile f(path);
    expect(f.open(QIODevice::WriteOnly) && f.write(QByteArray(size, 'x')) == size && f.flush(), "test file written"); // before dating it
    expect(f.setFileTime(QDateTime::currentDateTime().addDays(-daysAgo), QFileDevice::FileModificationTime), "test file dated");
}

int main()
{
    QTemporaryDir dir;
    expect(dir.isValid(), "temp dir");
    QDir(dir.path()).mkpath("art/titles");
    make(dir.filePath("art/titles/old.jpg"), 10, 90); // past the age: goes
    make(dir.filePath("art/titles/a.jpg"), 100, 5); // oldest of the rest: goes for size
    make(dir.filePath("art/titles/b.jpg"), 100, 3);
    make(dir.filePath("art/c.jpg"), 100, 1);
    expect(CacheTrim::trim(dir.filePath("art"), {"*"}, 60, 250) == 2, "two files trimmed");
    expect(!QFile::exists(dir.filePath("art/titles/old.jpg")) && !QFile::exists(dir.filePath("art/titles/a.jpg")), "the old and the oldest went");
    expect(QFile::exists(dir.filePath("art/titles/b.jpg")) && QFile::exists(dir.filePath("art/c.jpg")), "the newest stayed");

    make(dir.filePath("result-abcdefghijk.json"), 10, 30);
    make(dir.filePath("session.json"), 10, 30); // not a lookup result: never touched
    expect(CacheTrim::trim(dir.path(), {"result-*.json"}, 7, 1 << 20) == 1, "one result trimmed");
    expect(QFile::exists(dir.filePath("session.json")), "files outside the filter stay");
    std::puts("cachetrim: ok");
    return 0;
}
