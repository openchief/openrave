#pragma once

#include "CastV2Data.h"

#include <QElapsedTimer>
#include <QHostAddress>
#include <QJsonObject>
#include <QObject>
#include <QSslSocket>
#include <QTimer>

// One Cast device, over the Cast protocol (TLS to port 8009): starts Google's Default Media Receiver on it, loads a
// link, and plays, pauses, seeks and sets its volume, following its status. Cast devices use self-signed certificates,
// so the certificate isn't checked: the TV is on the local network, and the address is where it answered mDNS from.
class CastV2Client : public QObject
{
    Q_OBJECT

public:
    // idle → connecting → launching → ready (the receiver is up) → loading → playing / paused / buffering → ended;
    // lost: the TV went away or another app took it over; failed: it refused what we sent.
    enum class State { Idle, Connecting, Launching, Ready, Loading, Buffering, Playing, Paused, Ended, Lost, Failed };
    Q_ENUM(State)

    explicit CastV2Client(QObject *parent = nullptr);

    void connectTo(const QHostAddress &host, quint16 port);
    void close(); // stops the receiver and disconnects
    struct Media {
        QString url, contentType, title, image, subtitles; // subtitles: a WebVTT link, or ""
        bool live = false;
        double start = 0;
        double duration = 0; // known here when the TV can't tell (a stream made as it goes); 0: let the TV find out
    };
    void load(const Media &media);
    void play();
    void pause();
    void seek(double seconds);
    void setVolume(double level); // 0..1
    void setMuted(bool muted);

    State state() const { return m_state; }
    double position() const; // seconds, moving on between statuses while it plays
    double duration() const { return m_duration; }
    double volume() const { return m_volume; }
    bool muted() const { return m_muted; }
    QHostAddress localAddress() const { return m_socket.localAddress(); } // ours, as the TV sees it: for the file server
    QString error() const { return m_error; }

signals:
    void stateChanged();
    void statusChanged(); // position, duration, volume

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
