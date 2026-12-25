#pragma once

#include <QJsonObject>
#include <QObject>
#include <QProcess>
#include <QTimer>
#include <QHash>
#include <QSet>
#include <QVariant>
#include <QtQml/qqmlregistration.h>

// Runs the Bare P2P sidecar (p2p/index.js) and speaks its JSON-lines protocol on stdin/stdout.
class P2PBridge : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    // "idle", "creating", "joining" or "inRoom"
    Q_PROPERTY(QString state READ state NOTIFY stateChanged)
    // Invite code while we're in a room (host or guest); empty outside one, when invitations are closed, or while a
    // new code is on its way
    Q_PROPERTY(QString code READ code NOTIFY stateChanged)
    Q_PROPERTY(int peerCount READ peerCount NOTIFY peersChanged)
    // Connected members: [{ id, label, host }], sorted by label
    Q_PROPERTY(QVariantList peers READ peers NOTIFY peersChanged)
    // Members playing on a TV (build feature "cast"), by key: from the host's state, or (host) what SyncController
    // knows; the room panel marks them. A flag per member, never which TV.
    Q_PROPERTY(QStringList castingIds READ castingIds NOTIFY castingChanged)
    // Our display name, sent with join requests and chat (peers clean it; see PeerName.h)
    Q_PROPERTY(QString username MEMBER m_username NOTIFY usernameChanged)
    // From the host-signed room state (idea.md §6.6)
    Q_PROPERTY(bool isHost READ isHost NOTIFY roomChanged)
    Q_PROPERTY(bool inviteAll MEMBER m_inviteAll NOTIFY roomChanged) // anyone in the room may approve joins
    Q_PROPERTY(bool mediaAll MEMBER m_mediaAll NOTIFY roomChanged) // anyone may control the room's playback
    Q_PROPERTY(bool freePlay MEMBER m_freePlay NOTIFY roomChanged) // everyone plays at their own pace; may sync to the host
    Q_PROPERTY(bool invitesOpen MEMBER m_invitesOpen NOTIFY roomChanged) // false once the host closes invitations
    // Join requests waiting for our answer, oldest first: [{ id, label, answering }]; answering while ours is on its way
    Q_PROPERTY(QVariantList requests READ requests NOTIFY requestsChanged)
    // Members whose chat we don't show (ours alone; they aren't told)
    Q_PROPERTY(QStringList muted READ muted NOTIFY peersChanged)

public:
    explicit P2PBridge(QObject *parent = nullptr);
    ~P2PBridge() override;

    QString state() const { return m_state; }
    QString code() const { return m_code; }
    int peerCount() const { return int(m_peers.size()); }
    QVariantList peers() const;
    bool isHost() const { return !m_myId.isEmpty() && m_myId == m_hostId; }
    bool mediaAll() const { return m_mediaAll; }
    bool freePlay() const { return m_freePlay; }
    QString myId() const { return m_myId; }
    QStringList castingIds() const { return m_castingIds; }
    void setCastingIds(const QStringList &ids); // the host's own list
    QVariantList requests() const;
    QStringList muted() const { return m_muted.values(); }
    Q_INVOKABLE void setMuted(const QString &id, bool muted);

    // The options are fixed for the room's life once it is created.
    Q_INVOKABLE void create(bool inviteAll, const QString &media); // media: "host", "all" or "free"
    Q_INVOKABLE void join(const QString &code);
    Q_INVOKABLE void approve(const QString &id, bool allow);
    Q_INVOKABLE void leave();
    Q_INVOKABLE void sendChat(const QString &text);
    // Host only
    Q_INVOKABLE void kick(const QString &id);
    Q_INVOKABLE void makeHost(const QString &id);
    Q_INVOKABLE void endRoom();
    Q_INVOKABLE void newCode(); // the old code stops working; also reopens closed invitations
    Q_INVOKABLE void closeInvites();

    // Playback (idea.md §8), used by SyncController. Host: the room's state. Member: a request to the host.
    void sendMedia(const QJsonObject &state);
    void control(const QString &action, double value = 0); // value: position for seek, speed for rate
    void controlVideo(const QString &videoId); // ask the host to open this web video for the room
    void controlChannel(const QString &channelId, int stream); // ask the host to tune the room to this IPTV channel
    void setReady(const QString &state, bool casting = false); // "none" (no file), "ready" or "buffering"; casting: on a TV

signals:
    void castingChanged();
    void stateChanged();
    void usernameChanged();
    void peersChanged();
    void roomChanged();
    // label is "name (a1b2c3)" or "a1b2c3", already cleaned for display
    void joinRequest(const QString &id, const QString &label);
    // Someone else answered, or the guest gave up: close any dialog for this request
    void joinRequestClosed(const QString &id);
    void requestsChanged();
    void chatReceived(const QString &from, const QString &text);
    void peerJoined(const QString &label);
    void peerLeft(const QString &label);
    void errorOccurred(const QString &message);
    // From the host: {playing, position, rate, at, file: {name, size} | null, waiting: [ids]}; at is our clock, in ms
    void mediaReceived(const QJsonObject &state);
    void controlRequested(const QString &from, const QString &action, double value); // we're host; as control()
    void videoRequested(const QString &from, const QString &videoId); // we're host; as controlVideo(), ID checked
    void channelRequested(const QString &from, const QString &channelId, int stream); // we're host; as controlChannel(), ID checked
    void peerReady(const QString &id, const QString &state, bool casting);

private:
    void send(const QJsonObject &msg);
    void handle(const QJsonObject &msg);
    void setState(const QString &state);
    void startSidecar();
    bool hasIdentity();

    QString m_seed; // from node_priv_key.json; empty if it couldn't be read (m_identityError says why)
    QString m_identityError;
    QStringList m_castingIds;
    QString m_myId; // our key and the host's key in the current room
    QString m_hostId;
    bool m_inviteAll = true;
    bool m_mediaAll = false;
    bool m_freePlay = false;
    bool m_invitesOpen = true;
    QString m_leaveNotice; // shown once the sidecar has left, e.g. "the host ended the room"
    QProcess m_proc;
    QString m_state = QStringLiteral("idle");
    QString m_code;
    QHash<QString, QString> m_peers; // id -> display label
    QHash<QString, QString> m_labelOwners; // short label -> the first id shown with it in this room
    struct Request { QString id, label; bool answering = false; };
    QList<Request> m_requests;
    QSet<QString> m_muted;
    mutable QVariantList m_peerList; // peers(), sorted; empty until asked after a change
    QString m_username;
    bool m_leaving = false;
    QTimer m_leaveKill;
    QByteArray m_outbox; // commands written while the sidecar is still starting
    static constexpr int MaxChatLength = 4000; // characters shown per chat message
    static constexpr int MaxFileNameLength = 255; // the host's file name, as the sidecar caps it
};
