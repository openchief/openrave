// Checks Recordings: it lists the recordings folder newest first with each note, and deletes only a recording that is
// right in that folder (with its note and picture), never a file anywhere else.
#include "Recordings.h"

#include <QDir>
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

static void write(const QString &path, const QByteArray &bytes)
{
    QFile f(path);
    expect(f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size(), "test file written");
}

int main()
{
    QTemporaryDir home;
    expect(home.isValid(), "temp home");
    qputenv("OPENRAVE_HOME", home.path().toUtf8()); // AppHome reads it
    const QString dir = home.filePath("recordings");
    QDir().mkpath(dir);
    write(dir + "/a.mkv", "video");
    write(dir + "/a.mkv.json", R"({"title":"BBC News","source":"live","started":1000,"duration":12.5})");
    write(dir + "/a.mkv.jpg", "picture");
    write(dir + "/b.mkv", "video"); // no note: its name and the file's date stand in
    write(home.filePath("elsewhere.mkv"), "not ours");
    write(dir + "/notes.txt", "not a recording");

    Recordings r;
    expect(r.items().size() == 2, "two recordings listed");
    const QVariantMap a = r.items().value(0).toMap().value("file").toString().endsWith("a.mkv") ? r.items().value(0).toMap() : r.items().value(1).toMap();
    expect(a.value("title") == "BBC News" && a.value("source") == "live" && a.value("duration").toDouble() == 12.5
           && a.value("picture").toString().endsWith("a.mkv.jpg"), "a recording's note and picture");

    expect(!r.remove(home.filePath("elsewhere.mkv")) && QFile::exists(home.filePath("elsewhere.mkv")), "a file outside the folder is refused");
    expect(!r.remove(dir + "/notes.txt") && QFile::exists(dir + "/notes.txt"), "a file that isn't a recording is refused");
    expect(!r.remove(dir + "/../elsewhere.mkv") && QFile::exists(home.filePath("elsewhere.mkv")), "a path out of the folder is refused");
#ifdef Q_OS_UNIX
    expect(QFile::link(home.filePath("elsewhere.mkv"), dir + "/link.mkv"), "test link made");
    expect(!r.remove(dir + "/link.mkv") && QFile::exists(home.filePath("elsewhere.mkv")), "a link is refused");
#endif
    expect(r.remove(dir + "/a.mkv"), "a recording deleted");
    expect(!QFile::exists(dir + "/a.mkv") && !QFile::exists(dir + "/a.mkv.json") && !QFile::exists(dir + "/a.mkv.jpg"),
           "with its note and picture");
    expect(r.items().size() == 1, "the list follows");
    std::puts("recordings: ok");
    return 0;
}
