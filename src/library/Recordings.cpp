#include "Recordings.h"
#include "AppHome.h"
#include "Features.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>

namespace {

QString recordingsDir() { return AppHome::path() + QStringLiteral("/recordings"); } // as MpvPlayer::startRecording

} // namespace

Recordings::Recordings(QObject *parent) : QObject(parent)
{
    reload();
}

QUrl Recordings::folder() const
{
    return QUrl::fromLocalFile(recordingsDir());
}

void Recordings::reload()
{
    m_items.clear();
    if (BuildFeatures::Available) { // the section that shows them; in other builds the folder is just a folder
        static const QStringList Sources{QStringLiteral("live"), QStringLiteral("stream"), QStringLiteral("file")};
        const QFileInfoList files = QDir(recordingsDir()).entryInfoList({QStringLiteral("*.mkv")}, QDir::Files | QDir::NoSymLinks,
                                                                         QDir::Time); // newest first
        for (const QFileInfo &f : files) {
            QJsonObject note; // written by MpvPlayer when the recording stopped; a missing or odd one is just not there
            if (QFile j(f.filePath() + QStringLiteral(".json")); j.open(QIODevice::ReadOnly) && j.size() < 64 * 1024)
                note = QJsonDocument::fromJson(j.readAll()).object();
            const QString source = note.value("source").toString();
            const QString picture = f.filePath() + QStringLiteral(".jpg");
            const double date = note.value("started").toDouble();
            m_items << QVariantMap{{"file", f.filePath()},
                                   {"url", QUrl::fromLocalFile(f.filePath()).toString()},
                                   {"picture", QFileInfo::exists(picture) ? QUrl::fromLocalFile(picture).toString() : QString()},
                                   {"title", note.value("title").toString(f.completeBaseName()).left(200)},
                                   {"source", Sources.contains(source) ? source : QStringLiteral("file")},
                                   {"date", date > 0 ? date : double(f.lastModified().toMSecsSinceEpoch())},
                                   {"duration", qMax(0.0, note.value("duration").toDouble())},
                                   {"size", f.size()}};
        }
    }
    emit changed();
}

bool Recordings::remove(const QString &file)
{
    const QFileInfo f(file);
    // Ours only: an .mkv right in the recordings folder (QML passes back what items gave it, but nothing else may go).
    if (f.isSymLink() || !f.isFile() || f.suffix() != QLatin1String("mkv")
        || QFileInfo(f.absolutePath()).canonicalFilePath() != QFileInfo(recordingsDir()).canonicalFilePath())
        return false;
    const bool removed = QFile::remove(f.filePath());
    QFile::remove(f.filePath() + QStringLiteral(".json"));
    QFile::remove(f.filePath() + QStringLiteral(".jpg"));
    reload();
    return removed;
}
