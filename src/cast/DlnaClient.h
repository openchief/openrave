#pragma once

#include "CastTarget.h"

#include <QElapsedTimer>
#include <QNetworkAccessManager>
#include <QTimer>
#include <QUrl>
#include <functional>

// One DLNA renderer (a smart TV that isn't a Cast device), over UPnP AV: SOAP to its AVTransport (set the link, play,
// pause, seek, and its state and position by asking every second) and RenderingControl (volume). What it plays comes
// from its ConnectionManager's protocol list. Its control links come from CastDevices, already checked to point at the
// machine that answered.
class DlnaClient : public CastTarget
{
    Q_OBJECT

public:
    explicit DlnaClient(QObject *parent = nullptr);

    void connectTo(const QVariantMap &device) override; // host, avTransport, renderingControl, connectionManager
    void close() override;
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
    QHostAddress localAddress() const override { return m_local; }
    QString error() const override { return m_error; }
    CastFormats::Receiver receiver() const override { return m_receiver; }
    bool fetchesLinks() const override { return false; } // streams go through OpenRave: renderers' HLS support varies

private:
    using Reply = std::function<void(bool ok, const QHash<QString, QString> &fields)>;
    void call(const QUrl &control, const QString &service, const QString &action, const QList<std::pair<QString, QString>> &args,
              Reply done = {});
    void poll();
    void setState(State s, const QString &error = {});

    QNetworkAccessManager m_net;
    QUrl m_avTransport, m_rendering, m_connection;
    QHostAddress m_local;
    QTimer m_poll;
    QElapsedTimer m_sinceStatus;
    State m_state = State::Idle;
    QString m_error;
    CastFormats::Receiver m_receiver;
    double m_time = 0, m_duration = 0, m_volume = 0.5, m_seekTo = -1;
    bool m_muted = false, m_played = false; // m_played: it has played since the load (STOPPED after that is its end)
    int m_failures = 0; // requests in a row with no answer
    int m_generation = 0; // answers to an earlier load or connection are dropped
};
