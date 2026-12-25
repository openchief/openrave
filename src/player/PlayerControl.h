#pragma once

#include <QObject>
#include <QPointer>
#include <QStringList>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

#include "MpvPlayer.h"

#ifdef OPENRAVE_CAST
class CastSession;
#endif

// The player's play, pause, seek and speed as its buttons use them, and opening a link or a channel the way the open
// field and the IPTV screen do. Outside a room this is all there is; SyncController (rooms) keeps a room in step on
// top of it, so builds without rooms have none of that.
class PlayerControl : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(MpvPlayer *player READ player WRITE setPlayer NOTIFY playerChanged)
    Q_PROPERTY(bool playing READ playing NOTIFY changed) // play was pressed (the button shows pause)
    Q_PROPERTY(double rate READ rate NOTIFY changed) // the playback speed
    Q_PROPERTY(bool canControl READ canControl NOTIFY changed) // we may play/pause/seek/change speed (in a room: for it)
    // A room member without control paused just their own player; play catches up with the room again.
    Q_PROPERTY(bool localPause READ localPause NOTIFY changed)
    Q_PROPERTY(bool canSyncToHost READ canSyncToHost NOTIFY changed) // free play, and the host has sent its state
    Q_PROPERTY(QStringList waitingFor READ waitingFor NOTIFY changed) // labels of room members it's waiting for
    Q_PROPERTY(QString hostFile READ hostFile NOTIFY changed) // what a room's host plays, as a member; empty otherwise
    Q_PROPERTY(qint64 hostFileSize READ hostFileSize NOTIFY changed)
    Q_PROPERTY(QString hostVideo READ hostVideo NOTIFY changed) // the web video the host plays, as a member: its ID
    Q_PROPERTY(QString hostChannel READ hostChannel NOTIFY changed) // the IPTV channel the host plays, as a member: its ID
    Q_PROPERTY(bool hostLinked READ hostLinked NOTIFY changed) // the host's file is linked to a title (MediaLinks), as a member
    // Settings: web videos at all. Off, a web video link isn't looked up (an extension may still play it).
    Q_PROPERTY(bool webVideo READ webVideo WRITE setWebVideo NOTIFY changed)
    // Playing on a TV (build feature "cast"): the CastSession, set from QML; while something is on the TV, play, pause
    // and seek go to it, and our own player stays open but paused.
    Q_PROPERTY(QObject *cast READ cast WRITE setCast NOTIFY playerChanged)
    Q_PROPERTY(bool casting READ casting NOTIFY changed)

public:
    explicit PlayerControl(QObject *parent = nullptr) : QObject(parent) {}

    MpvPlayer *player() const { return m_player; }
    void setPlayer(MpvPlayer *player);

    virtual bool playing() const { return m_wantPlay; }
    virtual double rate() const { return m_rate; }
    virtual bool canControl() const { return true; }
    virtual bool localPause() const { return false; }
    virtual bool canSyncToHost() const { return false; }
    virtual QStringList waitingFor() const { return {}; }
    virtual QString hostFile() const { return {}; }
    virtual qint64 hostFileSize() const { return 0; }
    virtual QString hostVideo() const { return {}; }
    virtual QString hostChannel() const { return {}; }
    virtual bool hostLinked() const { return false; }
    bool webVideo() const { return m_webVideo; }
    QObject *cast() const;
    void setCast(QObject *cast);
    bool casting() const;
    virtual void setWebVideo(bool on);

    Q_INVOKABLE virtual void play();
    Q_INVOKABLE virtual void pause();
    Q_INVOKABLE virtual void seek(double seconds);
    Q_INVOKABLE virtual void setRate(double rate);
    Q_INVOKABLE virtual void syncToHost() {} // free play: jump once to the host (SyncController)
    // A web video link or ID, a direct link to a stream, or a link an extension plays (in a room, a web video may
    // change for everyone: SyncController).
    Q_INVOKABLE void openVideo(const QString &linkOrId);
    Q_INVOKABLE virtual void openChannel(const QString &channelId, int stream); // an IPTV channel

signals:
    void playerChanged();
    void changed();

protected:
    virtual bool leading() const { return true; } // we decide for our player (in a room: the host, or free play)
    virtual QStringList waitingIds() const { return {}; } // who playing waits for (a room's buffering members)
    virtual void broadcast(bool force = false) { Q_UNUSED(force) } // tell the room (SyncController)
    virtual void playerStateChanged(); // the player opened, closed or buffers
    virtual void openWebVideo(const QString &id, const QString &linkOrId); // openVideo's last step: the lookup
    virtual void castStateChanged() {} // the TV's state moved (casting): SyncController tells the room
    void apply(); // set our player from what we want: play, pause and speed
    void notify(); // emit changed() if a property's value really changed

    QPointer<MpvPlayer> m_player;
    bool m_wantPlay = false; // play was pressed (actual playing also needs nobody to be buffering)
    double m_rate = 1; // the speed we play (and, as a room's host, send)
    bool m_webVideo = false;
#ifdef OPENRAVE_CAST
    QPointer<CastSession> m_cast; // SyncController drives it too: a room member's TV follows the host
#endif

private:
    QVariantList m_notified; // the properties' values at the last changed()
};
