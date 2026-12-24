#pragma once

#include <QObject>
#include <QUrl>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

// What the player recorded (MpvPlayer::startRecording), for the Available section (build feature "available"):
// the .mkv files in <home>/recordings, newest first, each with the note and picture saved beside it when it stopped.
class Recordings : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    // [{ file, url, picture, title, source: "live" | "stream" | "file", date (ms), duration (s), size (bytes) }]
    Q_PROPERTY(QVariantList items READ items NOTIFY changed)
    Q_PROPERTY(QUrl folder READ folder CONSTANT)

public:
    explicit Recordings(QObject *parent = nullptr);

    QVariantList items() const { return m_items; }
    QUrl folder() const;
    Q_INVOKABLE void reload(); // read the folder again (a recording was saved)
    // Delete one, with its note and picture. Only a file directly in the recordings folder: false for anything else.
    Q_INVOKABLE bool remove(const QString &file);

signals:
    void changed();

private:
    QVariantList m_items;
};
