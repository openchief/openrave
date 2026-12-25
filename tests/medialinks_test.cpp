// MediaLinksData: episode numbers from file names, the file hash rooms compare, and the checks on what peers send.
#include "MediaLinksData.h"

#include <QTemporaryDir>
#include <cstdio>

static int failures = 0;
static void expect(bool ok, const char *what)
{
    if (!ok) {
        std::printf("FAIL: %s\n", what);
        ++failures;
    }
}

int main()
{
    using namespace MediaLinksData;
    expect(episodeOf("Show.Name.S01E02.1080p.mkv") == std::make_pair(1, 2), "S01E02");
    expect(episodeOf("show s3e104 final.mp4") == std::make_pair(3, 104), "s3e104");
    expect(episodeOf("Show - 2x07 - Title.avi") == std::make_pair(2, 7), "2x07");
    expect(episodeOf("Movie.2019.1080p.x264.mkv") == std::make_pair(-1, -1), "a movie has no episode");
    expect(episodeOf("1920x1080.mkv") == std::make_pair(-1, -1), "a resolution isn't an episode");
    expect(episodeOf("BASS01E02.mkv") == std::make_pair(-1, -1), "not inside a word");

    expect(isVideo("a.MKV") && isVideo("b.mp4") && !isVideo("c.srt") && !isVideo("mkv"), "video extensions");
    expect(validHash(QString(40, 'a')) && !validHash(QString(40, 'A')) && !validHash("../etc/passwd"), "hash form");
    expect(validId(949) && !validId(0) && !validId(-1) && !validNumber(10000) && validNumber(0), "ids and numbers");

    QTemporaryDir dir;
    const auto write = [&dir](const char *name, const QByteArray &data) {
        QFile f(dir.filePath(name));
        f.open(QIODevice::WriteOnly);
        f.write(data);
        return f.fileName();
    };
    QByteArray big(300 * 1024, 'x');
    const QString a = write("a.mkv", big), b = write("b.mkv", big);
    big[150 * 1024] = 'y'; // the middle, which the hash doesn't read
    const QString c = write("c.mkv", big);
    big[big.size() - 1] = 'z'; // the last 64 KB, which it does
    const QString d = write("d.mkv", big);
    qint64 size = 0;
    const QString ha = fileHash(a, &size);
    expect(validHash(ha) && size == 300 * 1024, "hash and size");
    expect(fileHash(b) == ha, "the same bytes elsewhere: the same hash");
    expect(fileHash(c) == ha, "only the ends count");
    expect(fileHash(d) != ha, "a change at the end shows");
    expect(fileHash(write("e.mkv", "short")) != fileHash(write("f.mkv", "shorT")), "a small file is read whole");
    expect(fileHash(dir.filePath("none.mkv")).isEmpty(), "no file: no hash");

    if (failures == 0)
        std::printf("medialinks: all passed\n");
    return failures == 0 ? 0 : 1;
}
