#pragma once

#include "CastTarget.h"
#include "CastV2Data.h"

#include <QElapsedTimer>
#include <QHostAddress>
#include <QJsonObject>
#include <QObject>
#include <QSslSocket>
#include <QTimer>
#include <optional>

// One Cast device, over the Cast protocol (TLS to port 8009): starts Google's Default Media Receiver on it, loads a
// link, and plays, pauses, seeks and sets its volume, following its status. Cast devices use self-signed certificates,
// so the certificate isn't checked: the TV is on the local network, and the address is where it answered mDNS from.
class CastV2Client : public CastTarget
{
    Q_OBJECT

public:
    explicit CastV2Client(QObject *parent = nullptr);

    void connectTo(const QVariantMap &device) override; // its host and port
    void close() override; // stops the receiver and disconnects
    void load(const Media &media) override;
    void play() override;
    void pause() override;
    void seek(double seconds) override;
    void setVolume(double level) override;
    void setMuted(bool muted) override;

    State state() const override { return m_state; }
    double position() const override;
    double duration() const override { return m_duration; }
    double volume() const override { return m_volume; }
    bool muted() const override { return m_muted; }
    QHostAddress localAddress() const override { return m_socket.localAddress(); }
    QString error() const override { return m_error; }

private:
    void send(const QString &ns, const QJsonObject &payload, const QString &destination = QStringLiteral("receiver-0"));
    void onReadyRead();
    void onMessage(const CastV2Data::Message &m);
    void setState(State s, const QString &error = {});
    void media(const QJsonObject &command); // a media command for the loaded item

    QSslSocket m_socket;
    QByteArray m_buffer;
    QTimer m_heartbeat, m_poll;
    QElapsedTimer m_lastHeard, m_sinceStatus;
    State m_state = State::Idle;
    QString m_error, m_transport, m_session;
    int m_mediaSession = 0, m_request = 0;
    double m_time = 0, m_duration = 0, m_volume = 1;
    bool m_muted = false;
    std::optional<Media> m_pending; // a load waiting for the receiver to come up
};
