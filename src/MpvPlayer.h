#pragma once

#include <QQuickFramebufferObject>
#include <QUrl>
#include <QtQml/qqmlregistration.h>
#include <memory>

struct mpv_handle;

// A video player inside QML: libmpv draws into this item through its OpenGL render API, so the video sits in the
// window like any other item. Needs the OpenGL scene graph backend (main.cpp picks it).
class MpvPlayer : public QQuickFramebufferObject
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(bool loaded READ loaded NOTIFY loadedChanged) // a file is open and playable
    Q_PROPERTY(QString fileName READ fileName NOTIFY loadedChanged)
    Q_PROPERTY(qint64 fileSize READ fileSize NOTIFY loadedChanged)
    Q_PROPERTY(bool paused READ paused NOTIFY pausedChanged)
    Q_PROPERTY(double position READ position NOTIFY positionChanged) // seconds
    Q_PROPERTY(double duration READ duration NOTIFY durationChanged)
    Q_PROPERTY(bool buffering READ buffering NOTIFY bufferingChanged) // waiting for data (network files, slow disks)
    Q_PROPERTY(QString error READ error NOTIFY errorChanged) // why the last file didn't open; empty otherwise

public:
    explicit MpvPlayer(QQuickItem *parent = nullptr);
    ~MpvPlayer() override;

    Renderer *createRenderer() const override;

    bool loaded() const { return m_loaded; }
    QString fileName() const { return m_fileName; }
    qint64 fileSize() const { return m_fileSize; }
    bool paused() const { return m_paused; }
    double position() const { return m_position; }
    double duration() const { return m_duration; }
    bool buffering() const { return m_buffering; }
    QString error() const { return m_error; }

    // Opens paused at the start, so nothing plays until the room says so.
    Q_INVOKABLE void load(const QUrl &file);
    Q_INVOKABLE void setPaused(bool paused);
    Q_INVOKABLE void seek(double seconds);
    void setSpeed(double speed);

signals:
    void loadedChanged();
    void pausedChanged();
    void positionChanged();
    void durationChanged();
    void bufferingChanged();
    void errorChanged();

private:
    void onEvents();
    void command(std::initializer_list<const char *> args);

    std::shared_ptr<mpv_handle> m_mpv; // shared with the renderer, which can outlive this item on the render thread
    bool m_loaded = false;
    QString m_fileName;
    qint64 m_fileSize = 0;
    QString m_pendingName; // the file being opened, until mpv says it loaded
    qint64 m_pendingSize = 0;
    bool m_paused = true;
    double m_position = 0;
    double m_duration = 0;
    bool m_buffering = false;
    QString m_error;
    double m_speed = 1;
};
