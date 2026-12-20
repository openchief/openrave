#pragma once

#include <QJsonObject>
#include <QObject>
#include <QProcess>
#include <QTimer>
#include <QHash>
#include <QtQml/qqmlregistration.h>

// Runs the Bare P2P sidecar (p2p/index.js) and speaks its JSON-lines protocol on stdin/stdout.
class P2PBridge : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    // "idle", "creating", "joining" or "inRoom"
    Q_PROPERTY(QString state READ state NOTIFY stateChanged)
    // Invite code while we're in a room (host or guest), empty otherwise
    Q_PROPERTY(QString code READ code NOTIFY stateChanged)
    Q_PROPERTY(int peerCount READ peerCount NOTIFY peersChanged)
    // Our display name, sent with join requests and chat (peers clean it; see PeerName.h)
    Q_PROPERTY(QString username MEMBER m_username NOTIFY usernameChanged)

public:
    explicit P2PBridge(QObject *parent = nullptr);
    ~P2PBridge() override;

    QString state() const { return m_state; }
    QString code() const { return m_code; }
    int peerCount() const { return int(m_peers.size()); }

    Q_INVOKABLE void create();
    Q_INVOKABLE void join(const QString &code);
    Q_INVOKABLE void approve(const QString &id, bool allow);
    Q_INVOKABLE void leave();
    Q_INVOKABLE void sendChat(const QString &text);

signals:
    void stateChanged();
    void usernameChanged();
    void peersChanged();
    // label is "name (a1b2c3)" or "a1b2c3", already cleaned for display
    void joinRequest(const QString &id, const QString &label);
    // Someone else answered, or the guest gave up: close any dialog for this request
    void joinRequestClosed(const QString &id);
    void chatReceived(const QString &from, const QString &text);
    void peerJoined(const QString &label);
    void peerLeft(const QString &label);
    void errorOccurred(const QString &message);

private:
    void send(const QJsonObject &msg);
    void handle(const QJsonObject &msg);
    void setState(const QString &state);
    void startSidecar();

    QProcess m_proc;
    QString m_state = QStringLiteral("idle");
    QString m_code;
    QHash<QString, QString> m_peers; // id -> display label
    QString m_username;
    bool m_leaving = false;
    QTimer m_leaveKill;
    QByteArray m_outbox; // commands written while the sidecar is still starting
    static constexpr int MaxChatLength = 4000; // characters shown per chat message
};
