// Checks NodeKey::loadOrCreate: first run creates a private key file, later runs read the same seed, and a broken
// file is reported, never replaced. Run with ctest.
#include "NodeKey.h"

#ifdef Q_OS_UNIX
#include <sys/stat.h>
#endif

#include <QTemporaryDir>

#include <cstdio>

static int failures = 0;

static void expect(bool ok, const char *what)
{
    if (ok)
        return;
    ++failures;
    std::printf("FAIL %s\n", what);
}

int main()
{
    QTemporaryDir dir;
    const QString file = dir.filePath("node_priv_key.json");
    QString error;

    const QString seed = NodeKey::loadOrCreate(file, &error);
    expect(seed.size() == 64 && error.isEmpty(), "first run makes a 64-hex seed");
    const auto others = QFileDevice::ReadGroup | QFileDevice::WriteGroup | QFileDevice::ReadOther | QFileDevice::WriteOther;
    expect(!(QFile::permissions(file) & others), "file is readable by us only");
    expect(NodeKey::loadOrCreate(file, &error) == seed, "later runs read the same seed");
    expect(NodeKey::loadOrCreate(dir.filePath("other.json"), &error) != seed, "a new file gets a new seed");

    QFile broken(file);
    expect(broken.open(QIODevice::WriteOnly | QIODevice::Truncate), "test file opens");
    broken.write("{\"version\": 1, \"seed\": \"not hex\"}");
    broken.close();
    error.clear();
    expect(NodeKey::loadOrCreate(file, &error).isEmpty() && !error.isEmpty(), "a broken file is an error");
    expect(broken.open(QIODevice::ReadOnly), "test file reopens");
    expect(broken.readAll().contains("not hex"), "a broken file is left as it was");

    // A link is refused, even to a valid key: it could point us at, and chmod, some other file.
    const QString real = dir.filePath("real.json");
    const QString seed2 = NodeKey::loadOrCreate(real, &error);
    const QString link = dir.filePath("link.json");
    expect(QFile::link(real, link), "test link made");
    error.clear();
    expect(NodeKey::loadOrCreate(link, &error).isEmpty() && !error.isEmpty() && !seed2.isEmpty(), "a symlinked key is refused");

#ifdef Q_OS_UNIX
    // A FIFO in its place is refused at once, not waited on (opening one for reading blocks until a writer comes).
    const QString fifo = dir.filePath("fifo.json");
    expect(::mkfifo(QFile::encodeName(fifo).constData(), 0600) == 0, "test fifo made");
    error.clear();
    expect(NodeKey::loadOrCreate(fifo, &error).isEmpty() && !error.isEmpty(), "a fifo key is refused");
#endif

    // An oversized file is refused, not read whole.
    const QString big = dir.filePath("big.json");
    QFile bigFile(big);
    expect(bigFile.open(QIODevice::WriteOnly), "big file opens");
    bigFile.write(QByteArray(8192, ' '));
    bigFile.close();
    error.clear();
    expect(NodeKey::loadOrCreate(big, &error).isEmpty() && !error.isEmpty(), "an oversized key file is refused");

    if (failures == 0)
        std::printf("PASS\n");
    return failures == 0 ? 0 : 1;
}
