#pragma once

#include <QHash>
#include <QSet>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QStringList>
#include <QTimer>
#include <QtQml/qqmlregistration.h>

#include "P2PBridge.h"
#include "PlayerControl.h"

// Keeps the room watching together (idea.md §8). The host's player is the room's clock: it sends its state on every
// change and every 2 s, and members follow it (Drift.h). Members who have a file report ready/buffering; while one
// buffers, the host holds everyone. In a free-play room everyone drives their own player and can jump to the host
// once with syncToHost(). Outside a room it's PlayerControl: the player is just a player.
class SyncController : public PlayerControl
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(P2PBridge *bridge READ bridge WRITE setBridge NOTIFY bridgeChanged)

public:
    explicit SyncController(QObject *parent = nullptr);

    P2PBridge *bridge() const { return m_bridge; }
    void setBridge(P2PBridge *bridge);

    bool playing() const override;
    double rate() const override { return leading() ? m_rate : m_remote.value("rate").toDouble(1); }
    bool canControl() const override;
    bool localPause() const override { return m_localPause; }
    QStringList waitingFor() const override;
    // m_remote is only ever filled for a member, so these are empty for the host and outside a room.
    QString hostFile() const override { return m_remote.value("file").toObject().value("name").toString(); }
    qint64 hostFileSize() const override { return m_remote.value("file").toObject().value("size").toInteger(); }
    QString hostVideo() const override { return m_remote.value("file").toObject().value("video").toString(); }
    QString hostChannel() const override { return m_remote.value("file").toObject().value("channel").toString(); }
    bool hostLinked() const override { return m_remote.value("file").toObject().contains("title"); }
    void setWebVideo(bool on) override; // off: the host's web video isn't opened for us, nor a member's request for the room
    bool canSyncToHost() const override;

    void play() override;
    void pause() override;
    void seek(double seconds) override;
    void setRate(double rate) override;
    void syncToHost() override;
    // An IPTV channel: for the room if we may, else a request to the host (media 'all'), else just here.
    void openChannel(const QString &channelId, int stream) override;

signals:
    void bridgeChanged();

protected:
    bool leading() const override; // we decide for our player: the host, free play, or nobody else is around
    QStringList waitingIds() const override;
    // force: send even if nothing but the position moved (a seek, the 2 s heartbeat). Otherwise only real changes go
    // out: members take at most 20 states per 5 s, and a burst of no-op resends could push a pause out of that window.
    void broadcast(bool force = false) override;
    void playerStateChanged() override;
    // A web video with a say over the room changes it for everyone (a member of a media-'all' room asks the host, who
    // opens it and so sends it on); without one, it opens just for us.
    void openWebVideo(const QString &id, const QString &linkOrId) override;
    void castStateChanged() override;

private:
    bool inRoom() const;
    bool freePlay() const;
    void follow(bool force = false); // member: move our player to where the host is (force: even in free play)
    double playPosition() const; // where we are: our player, or the TV it plays on (casting)
    QStringList castingIds() const; // who plays on a TV, us included: for the host's state
    void reportReady();
    void onRoomChanged();
    void onMedia(const QJsonObject &state);
    void followHostMedia(); // member: open the web video or channel the host plays, if it changed
    void onControl(const QString &from, const QString &action, double position);
    void onVideoRequest(const QString &from, const QString &videoId);
    void onChannelRequest(const QString &from, const QString &channelId, int stream);

    QPointer<P2PBridge> m_bridge;
    bool m_wasLeading = true;
    bool m_localPause = false;
    bool m_nudging = false;
    qint64 m_catchUpUntil = 0; // free play: after syncToHost, keep closing the gap until then // member: playing faster or slower to close a small gap (Drift::decide)
    QJsonObject m_remote; // member: the host's last state
    QString m_hostVideoSeen; // member: the host's web video we last followed; a new one is opened for us (onMedia)
    QString m_hostChannelSeen; // the same for IPTV channels: "<id>#<stream>"
    QString m_hostTitleSeen; // the same for a linked title: its "title" entry, as JSON
    QHash<QString, QString> m_ready; // member id -> "none" / "ready" / "buffering"
    QSet<QString> m_castingPeers; // members who said they play on a TV
    QString m_sentReady;
    qint64 m_settleUntil = 0; // member: after a seek, give the player a moment before judging drift again
    QTimer m_openLater; // followHostMedia, after a burst of changes
    qint64 m_lastHostOpen = 0;
    QTimer m_heartbeat; // leader: resend the state; member: re-check drift between states
    int m_ticks = 0;
    QJsonObject m_lastSent; // leader: the last state sent, without the position (broadcast)
};
