#pragma once

#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QString>

#ifdef Q_OS_UNIX
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

// node_priv_key.json: this install's identity (idea.md §6.6), like priv_validator_key.json in Cosmos. It holds one
// 32-byte master seed; the P2P core derives a different key from it for every room.
namespace NodeKey {

// Returns the seed as 64 hex characters, creating the file (readable only by us) on first use. On failure returns an
// empty string and says why in *error. An existing file is never replaced: that would silently be a new identity.
inline QString loadOrCreate(const QString &file, QString *error)
{
    const auto ownerOnly = QFileDevice::ReadOwner | QFileDevice::WriteOwner;
    QFile f(file);
    if (f.open(QIODevice::WriteOnly | QIODevice::NewOnly, ownerOnly)) {
        quint32 words[8];
        QRandomGenerator::system()->fillRange(words); // the OS CSPRNG
        const QString seed = QString::fromLatin1(QByteArray(reinterpret_cast<const char *>(words), sizeof words).toHex());
        const QByteArray json = QJsonDocument(QJsonObject{{"version", 1}, {"seed", seed}}).toJson();
        if (f.write(json) == json.size() && f.flush())
            return seed;
        f.remove(); // a half-written key would block every later start
        *error = QStringLiteral("could not write %1").arg(file);
        return {};
    }
    // A link could make us read, or chmod, some other file; a real key is about 100 bytes.
    const QString badFile = QStringLiteral("could not read %1: it must be a small regular file").arg(file);
#ifdef Q_OS_UNIX
    // O_NOFOLLOW refuses a link in the same step as the open, so nothing can be swapped in between a check and the
    // open; the chmod then goes through this descriptor, never the path.
    // O_NONBLOCK: a FIFO put there would otherwise block startup in open(); fstat then refuses anything not a file.
    const int fd = ::open(QFile::encodeName(file).constData(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);
    if (fd < 0) {
        *error = badFile;
        return {};
    }
    if (struct stat st; ::fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
        ::close(fd);
        *error = badFile;
        return {};
    }
    if (!f.open(fd, QIODevice::ReadOnly, QFileDevice::AutoCloseHandle) || f.size() > 4096) {
        if (!f.isOpen())
            ::close(fd);
        *error = badFile;
        return {};
    }
    ::fchmod(fd, S_IRUSR | S_IWUSR); // a key copied in from elsewhere may be readable by others
#else
    if (QFileInfo(file).isSymLink() || !f.open(QIODevice::ReadOnly) || f.size() > 4096) {
        *error = badFile;
        return {};
    }
    f.setPermissions(ownerOnly); // a key copied in from elsewhere may be readable by others
#endif
    const QJsonObject o = QJsonDocument::fromJson(f.read(4096)).object();
    const QString seed = o.value("seed").toString();
    static const QRegularExpression hex64(QStringLiteral("^[0-9a-f]{64}$"));
    if (o.value("version").toInt() != 1 || !hex64.match(seed).hasMatch()) {
        *error = QStringLiteral("%1 is not a valid OpenRave key; move it away to start with a new identity").arg(file);
        return {};
    }
    return seed;
}

} // namespace NodeKey
