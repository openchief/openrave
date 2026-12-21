#pragma once

#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QStringList>
#include <QTimer>
#include <QtQml/qqmlregistration.h>

#include "MpvPlayer.h"
#include "P2PBridge.h"

// Keeps the room watching together (idea.md §8). The host's player is the room's clock: it sends its state on every
// change and every 2 s, and members follow it (Drift.h). Members who have a file report ready/buffering; while one
// buffers, the host holds everyone. Outside a room the player is just a player.
class SyncController : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(P2PBridge *bridge READ bridge WRITE setBridge NOTIFY bridgeChanged)
    Q_PROPERTY(MpvPlayer *player READ player WRITE setPlayer NOTIFY playerChanged)
    Q_PROPERTY(bool playing READ playing NOTIFY changed) // the room wants to play (the button shows pause)
    Q_PROPERTY(double rate READ rate NOTIFY changed) // the room's playback speed
    Q_PROPERTY(bool canControl READ canControl NOTIFY changed) // we may play/pause/seek/change speed for the room
    // A member without control paused just their own player; play catches up with the room again.
    Q_PROPERTY(bool localPause READ localPause NOTIFY changed)
    Q_PROPERTY(QStringList waitingFor READ waitingFor NOTIFY changed) // labels of members the room is waiting for
    Q_PROPERTY(QString hostFile READ hostFile NOTIFY changed) // what the host plays, as a member; empty otherwise
    Q_PROPERTY(qint64 hostFileSize READ hostFileSize NOTIFY changed)

public:
    explicit SyncController(QObject *parent = nullptr);

    P2PBridge *bridge() const { return m_bridge; }
    void setBridge(P2PBridge *bridge);
    MpvPlayer *player() const { return m_player; }
    void setPlayer(MpvPlayer *player);

    bool playing() const;
    double rate() const { return leading() ? m_rate : m_remote.value("rate").toDouble(1); }
    bool canControl() const;
    bool localPause() const { return m_localPause; }
    QStringList waitingFor() const;
    QString hostFile() const { return leading() ? QString() : m_remote.value("file").toObject().value("name").toString(); }
    qint64 hostFileSize() const { return leading() ? 0 : m_remote.value("file").toObject().value("size").toInteger(); }

    Q_INVOKABLE void play();
    Q_INVOKABLE void pause();
    Q_INVOKABLE void seek(double seconds);
    Q_INVOKABLE void setRate(double rate);

signals:
    void bridgeChanged();
    void playerChanged();
    void changed();

private:
    bool inRoom() const;
    bool leading() const; // we decide: the host, or nobody else is around
    QStringList waitingIds() const;
    void apply(); // leader: set our player from what the room wants, and tell the room
    void broadcast();
    void follow(); // member: move our player to where the host is
    void reportReady();
    void onRoomChanged();
    void onMedia(const QJsonObject &state);
    void onControl(const QString &from, const QString &action, double position);

    QPointer<P2PBridge> m_bridge;
    QPointer<MpvPlayer> m_player;
    bool m_wantPlay = false; // leader: play was pressed (actual playing also needs nobody to be buffering)
    bool m_wasLeading = true;
    double m_rate = 1; // leader: the speed we play and send
    bool m_localPause = false;
    bool m_nudging = false; // member: playing faster or slower to close a small gap (Drift::decide)
    QJsonObject m_remote; // member: the host's last state
    QHash<QString, QString> m_ready; // member id -> "none" / "ready" / "buffering"
    QString m_sentReady;
    qint64 m_settleUntil = 0; // member: after a seek, give the player a moment before judging drift again
    QTimer m_heartbeat; // leader: resend the state; member: re-check drift between states
    int m_ticks = 0;
};
