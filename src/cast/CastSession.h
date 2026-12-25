#pragma once

#include "CastDevices.h"
#include "CastFormats.h"
#include "CastPipeline.h"
#include "CastTarget.h"
#include "MediaServer.h"

#include <QObject>
#include <QTimer>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

// Playing on a TV (build feature "cast", idea.md §7d), for QML: the TVs found, the one in use, and what it plays. A
// session: once a TV is picked (start), what's played goes to it until stop().
class CastSession : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    Q_PROPERTY(QVariantList devices READ devices NOTIFY devicesChanged) // [{ id, name, model, host, port, kind }]
    Q_PROPERTY(bool searching READ searching WRITE setSearching NOTIFY searchingChanged) // while the list is open
    Q_PROPERTY(bool active READ active NOTIFY stateChanged) // a TV is picked
    Q_PROPERTY(QString deviceId READ deviceId NOTIFY stateChanged)
    Q_PROPERTY(QString deviceName READ deviceName NOTIFY stateChanged)
    // "" (no TV), connecting, ready, loading, buffering, playing, paused, ended, lost, failed
    Q_PROPERTY(QString state READ state NOTIFY stateChanged)
    Q_PROPERTY(QString error READ error NOTIFY stateChanged)
    Q_PROPERTY(QString note READ note NOTIFY stateChanged)
    Q_PROPERTY(bool casting READ casting NOTIFY stateChanged) // something is on the TV (loading, playing, paused, ended)
    Q_PROPERTY(bool playing READ playing NOTIFY stateChanged) // it plays (or is about to): the play button shows pause // e.g. "Converting the sound for Smart TV"; "" when sent as it is
    Q_PROPERTY(double position READ position NOTIFY positionChanged)
    Q_PROPERTY(double duration READ duration NOTIFY positionChanged)
    // The TV's own volume, 0-100, and mute: as MpvPlayer has them, so the volume bar drives either.
    Q_PROPERTY(double volume READ volume WRITE setVolume NOTIFY volumeChanged)
    Q_PROPERTY(bool muted READ muted WRITE setMuted NOTIFY volumeChanged)

public:
    explicit CastSession(QObject *parent = nullptr);
    ~CastSession() override;

    QVariantList devices() const { return m_devices.devices(); }
    bool searching() const { return m_devices.searching(); }
    void setSearching(bool on);
    bool active() const { return !m_device.isEmpty(); }
    QString deviceId() const { return m_device.value("id").toString(); }
    QString deviceName() const { return m_device.value("name").toString(); }
    QString state() const;
    QString error() const { return m_error.isEmpty() && m_client ? m_client->error() : m_error; }
    QString note() const;
    bool casting() const;
    bool playing() const;
    // Where it was on the TV, for carrying on here: the last position it reported while it played or paused (it goes
    // back to 0 when it ends, so this keeps the real one).
    Q_INVOKABLE double resumeAt() const { return m_last; }
    double position() const;
    double duration() const { return m_duration > 0 ? m_duration : m_client ? m_client->duration() : 0; }
    double volume() const { return m_client ? m_client->volume() * 100 : 0; }
    bool muted() const { return m_client && m_client->muted(); }

    Q_INVOKABLE bool start(const QString &deviceId); // use this TV; false if it isn't in the list
    Q_INVOKABLE void stop(); // back to this computer: the TV stops
    // Play a file on this computer on the TV, from start seconds: sent as it is, repackaged or converted as the TV
    // needs (CastFormats). audio: the audio stream index picked, or -1; subtitles: a subtitle file or the film itself
    // with subtitleStream (-1: none). "" when it's on its way, else why not.
    Q_INVOKABLE QString playFile(const QString &path, const QString &title, double start = 0, int audio = -1,
                                 const QString &subtitles = {}, int subtitleStream = -1);
    // Play a stream on the TV: an IPTV channel, a link, or a web video (its picture and sound links), as
    // MpvPlayer::streamSource gives it. Straight to the TV when it can fetch it itself; through OpenRave when it needs
    // headers, is a web video, or the TV refused it. "" when it's on its way, else why not.
    Q_INVOKABLE QString playStream(const QVariantMap &source, const QString &title, double start = 0);
    Q_INVOKABLE void play() { if (m_client) m_client->play(); }
    Q_INVOKABLE void pause() { if (m_client) m_client->pause(); }
    Q_INVOKABLE void seek(double seconds); // a repackaged or converted stream starts again from there
    void setVolume(double percent) { if (m_client) m_client->setVolume(qBound(0.0, percent, 100.0) / 100); }
    void setMuted(bool muted) { if (m_client) m_client->setMuted(muted); }

signals:
    void lost(const QString &why); // the TV went away or refused what it was given, while something was on it
    void devicesChanged();
    void searchingChanged();
    void stateChanged();
    void positionChanged();
    void volumeChanged();

private:
    CastDevices m_devices;
    CastTarget *m_client = nullptr; // the TV in use: a CastV2Client or a DlnaClient, made for it in start()
    MediaServer m_server;
    void adopt(CastTarget *client); // the TV's client (nullptr: none), the last one let go of
    void send(double start); // (re)load what's playing from start seconds
    void relay(double start); // a link through OpenRave: probed first (off this thread), then sent

    QVariantMap m_device; // the TV in use, as CastDevices lists it
    // What's playing: the file, how it goes (CastFormats::Plan), and where its stream started (the TV counts from 0).
    QString m_path, m_title, m_subtitles, m_error; // m_path: what's playing (a file, or a stream's link)
    CastPipeline::Source m_source; // a stream: its links, headers, live
    bool m_stream = false, m_relayed = false; // a stream; going through OpenRave
    int m_generation = 0; // a probe that comes back after something else was sent is dropped
    int m_subtitleStream = -1;
    CastFormats::Plan m_plan;
    double m_offset = 0, m_duration = 0, m_last = 0;
    bool m_wasCasting = false;
    QTimer m_tick; // position, while playing
};
