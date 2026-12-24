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
// buffers, the host holds everyone. In a free-play room everyone drives their own player and can jump to the host
// once with syncToHost(). Outside a room the player is just a player.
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
    Q_PROPERTY(bool canSyncToHost READ canSyncToHost NOTIFY changed) // free play, and the host has sent its state
    Q_PROPERTY(QStringList waitingFor READ waitingFor NOTIFY changed) // labels of members the room is waiting for
    Q_PROPERTY(QString hostFile READ hostFile NOTIFY changed) // what the host plays, as a member; empty otherwise
    Q_PROPERTY(qint64 hostFileSize READ hostFileSize NOTIFY changed)
    Q_PROPERTY(QString hostVideo READ hostVideo NOTIFY changed) // the web video the host plays, as a member: its ID
    Q_PROPERTY(QString hostChannel READ hostChannel NOTIFY changed) // the IPTV channel the host plays, as a member: its ID
    // Settings: web videos at all. Off, the host's web video isn't opened for us, nor a member's request for the room.
    Q_PROPERTY(bool webVideo READ webVideo WRITE setWebVideo NOTIFY changed)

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
    // m_remote is only ever filled for a member, so these are empty for the host and outside a room.
    QString hostFile() const { return m_remote.value("file").toObject().value("name").toString(); }
    qint64 hostFileSize() const { return m_remote.value("file").toObject().value("size").toInteger(); }
    QString hostVideo() const { return m_remote.value("file").toObject().value("video").toString(); }
    QString hostChannel() const { return m_remote.value("file").toObject().value("channel").toString(); }
    bool webVideo() const { return m_webVideo; }
    void setWebVideo(bool on);
    bool canSyncToHost() const;

    Q_INVOKABLE void play();
    Q_INVOKABLE void pause();
    Q_INVOKABLE void seek(double seconds);
    Q_INVOKABLE void setRate(double rate);
    Q_INVOKABLE void syncToHost(); // free play: jump once to the host's position, play/pause and speed
    // A web video link or ID. With a say over the room it changes for everyone (a member of a media-'all' room asks
    // the host, who opens it and so sends it on); without one, it opens just for us.
    Q_INVOKABLE void openVideo(const QString &linkOrId);
    // An IPTV channel: for the room if we may, else a request to the host (media 'all'), else just here.
    Q_INVOKABLE void openChannel(const QString &channelId, int stream);

signals:
    void bridgeChanged();
    void playerChanged();
    void changed();

private:
    bool inRoom() const;
    bool leading() const; // we decide for our player: the host, free play, or nobody else is around
    bool freePlay() const;
    QStringList waitingIds() const;
    void apply(); // leader: set our player from what the room wants, and tell the room
    // force: send even if nothing but the position moved (a seek, the 2 s heartbeat). Otherwise only real changes go
    // out: members take at most 20 states per 5 s, and a burst of no-op resends could push a pause out of that window.
    void broadcast(bool force = false);
    void follow(bool force = false); // member: move our player to where the host is (force: even in free play)
    void reportReady();
    void notify(); // emit changed() if a property's value really changed
    void onRoomChanged();
    void onMedia(const QJsonObject &state);
    void followHostMedia(); // member: open the web video or channel the host plays, if it changed
    void onControl(const QString &from, const QString &action, double position);
    void onVideoRequest(const QString &from, const QString &videoId);
    void onChannelRequest(const QString &from, const QString &channelId, int stream);

    QPointer<P2PBridge> m_bridge;
    QPointer<MpvPlayer> m_player;
    bool m_wantPlay = false; // leader: play was pressed (actual playing also needs nobody to be buffering)
    bool m_wasLeading = true;
    double m_rate = 1; // leader: the speed we play and send
    bool m_localPause = false;
    bool m_nudging = false;
    qint64 m_catchUpUntil = 0; // free play: after syncToHost, keep closing the gap until then // member: playing faster or slower to close a small gap (Drift::decide)
    QJsonObject m_remote; // member: the host's last state
    QString m_hostVideoSeen; // member: the host's web video we last followed; a new one is opened for us (onMedia)
    QString m_hostChannelSeen; // the same for IPTV channels: "<id>#<stream>"
    bool m_webVideo = false;
    QHash<QString, QString> m_ready; // member id -> "none" / "ready" / "buffering"
    QString m_sentReady;
    qint64 m_settleUntil = 0; // member: after a seek, give the player a moment before judging drift again
    QTimer m_openLater; // followHostMedia, after a burst of changes
    qint64 m_lastHostOpen = 0;
    QTimer m_heartbeat; // leader: resend the state; member: re-check drift between states
    int m_ticks = 0;
    QVariantList m_notified; // the properties' values at the last changed()
    QJsonObject m_lastSent; // leader: the last state sent, without the position (broadcast)
};
