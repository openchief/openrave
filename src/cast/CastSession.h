#pragma once

#include "CastDevices.h"
#include "CastV2Client.h"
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
    Q_PROPERTY(double position READ position NOTIFY positionChanged)
    Q_PROPERTY(double duration READ duration NOTIFY positionChanged)
    Q_PROPERTY(double volume READ volume NOTIFY volumeChanged)
    Q_PROPERTY(bool muted READ muted NOTIFY volumeChanged)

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
    QString error() const { return m_client.error(); }
    double position() const { return m_client.position(); }
    double duration() const { return m_client.duration(); }
    double volume() const { return m_client.volume(); }
    bool muted() const { return m_client.muted(); }

    Q_INVOKABLE bool start(const QString &deviceId); // use this TV; false if it isn't in the list
    Q_INVOKABLE void stop(); // back to this computer: the TV stops
    // Play a file on this computer on the TV, from start seconds. "" when it's on its way, else why not.
    Q_INVOKABLE QString playFile(const QString &path, const QString &title, double start = 0);
    Q_INVOKABLE void play() { m_client.play(); }
    Q_INVOKABLE void pause() { m_client.pause(); }
    Q_INVOKABLE void seek(double seconds) { m_client.seek(seconds); }
    Q_INVOKABLE void setVolume(double level) { m_client.setVolume(level); }
    Q_INVOKABLE void setMuted(bool muted) { m_client.setMuted(muted); }

signals:
    void devicesChanged();
    void searchingChanged();
    void stateChanged();
    void positionChanged();
    void volumeChanged();

private:
    CastDevices m_devices;
    CastV2Client m_client;
    MediaServer m_server;
    QVariantMap m_device; // the TV in use, as CastDevices lists it
    QTimer m_tick; // position, while playing
};
