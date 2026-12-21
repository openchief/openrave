#include "SyncController.h"
#include "Drift.h"

#include <QDateTime>
#include <QJsonArray>

namespace {
constexpr int HeartbeatMs = 2000; // the host resends its state this often (idea.md §8)
constexpr int FollowMs = 500; // a member checks its drift this often
constexpr int SettleMs = 1000;
qint64 now() { return QDateTime::currentMSecsSinceEpoch(); }
} // namespace

SyncController::SyncController(QObject *parent) : QObject(parent)
{
    m_heartbeat.setInterval(FollowMs);
    connect(&m_heartbeat, &QTimer::timeout, this, [this] {
        if (!inRoom())
            return;
        if (leading()) {
            if (++m_ticks % (HeartbeatMs / FollowMs) == 0) // the timer runs at the follow rate
                broadcast();
        } else {
            follow();
        }
    });
    m_heartbeat.start();
}

void SyncController::setBridge(P2PBridge *bridge)
{
    if (m_bridge == bridge)
        return;
    if (m_bridge)
        disconnect(m_bridge, nullptr, this, nullptr);
    m_bridge = bridge;
    if (bridge) {
        connect(bridge, &P2PBridge::roomChanged, this, &SyncController::onRoomChanged);
        connect(bridge, &P2PBridge::stateChanged, this, &SyncController::onRoomChanged);
        connect(bridge, &P2PBridge::peersChanged, this, [this] {
            if (leading())
                apply(); // someone who was buffering may have left
            emit changed();
        });
        connect(bridge, &P2PBridge::mediaReceived, this, &SyncController::onMedia);
        connect(bridge, &P2PBridge::controlRequested, this, &SyncController::onControl);
        connect(bridge, &P2PBridge::peerReady, this, [this](const QString &id, const QString &state) {
            m_ready.insert(id, state);
            if (leading())
                apply();
        });
    }
    emit bridgeChanged();
    emit changed();
}

void SyncController::setPlayer(MpvPlayer *player)
{
    if (m_player == player)
        return;
    if (m_player)
        disconnect(m_player, nullptr, this, nullptr);
    m_player = player;
    if (player) {
        auto onPlayer = [this] {
            reportReady();
            if (leading())
                apply();
            else
                follow(); // a file just opened: jump to where the room is
        };
        connect(player, &MpvPlayer::loadedChanged, this, onPlayer);
        connect(player, &MpvPlayer::bufferingChanged, this, onPlayer);
    }
    emit playerChanged();
    emit changed();
}

bool SyncController::inRoom() const
{
    // A guest is in once the room state names it, a few seconds before its own DHT announcements finish ("joined").
    return m_bridge && (m_bridge->state() == QLatin1String("inRoom")
                        || (m_bridge->state() == QLatin1String("joining") && !m_bridge->myId().isEmpty()));
}

bool SyncController::leading() const
{
    return !inRoom() || m_bridge->isHost();
}

bool SyncController::playing() const
{
    return leading() ? m_wantPlay : m_remote.value("playing").toBool() && !m_localPause;
}

bool SyncController::canControl() const
{
    return leading() || m_bridge->mediaAll();
}

QStringList SyncController::waitingIds() const
{
    if (!inRoom())
        return {};
    if (!leading()) {
        QStringList ids;
        for (const auto &v : m_remote.value("waiting").toArray())
            ids.append(v.toString());
        return ids;
    }
    QStringList ids;
    if (m_player && m_player->buffering())
        ids.append(m_bridge->myId());
    for (const QVariant &p : m_bridge->peers()) {
        const QString id = p.toMap().value("id").toString();
        if (m_ready.value(id) == QLatin1String("buffering"))
            ids.append(id); // members without a file ("none") don't hold the room
    }
    return ids;
}

QStringList SyncController::waitingFor() const
{
    QHash<QString, QString> labels;
    for (const QVariant &p : m_bridge ? m_bridge->peers() : QVariantList()) {
        const QVariantMap m = p.toMap();
        labels.insert(m.value("id").toString(), m.value("label").toString());
    }
    QStringList out;
    for (const QString &id : waitingIds())
        out.append(m_bridge && id == m_bridge->myId() ? tr("you") : labels.value(id, id.left(6)));
    return out;
}

void SyncController::play()
{
    if (leading()) {
        m_wantPlay = true;
        apply();
    } else if (m_localPause) { // back to wherever the room is now
        m_localPause = false;
        m_settleUntil = 0;
        follow();
        emit changed();
    } else if (canControl()) {
        m_bridge->control(QStringLiteral("play"));
    }
}

void SyncController::pause()
{
    if (leading()) {
        m_wantPlay = false;
        apply();
    } else if (canControl()) {
        m_bridge->control(QStringLiteral("pause"));
    } else { // no say over the room: pause just ours (the room doesn't wait for us)
        m_localPause = true;
        if (m_player)
            m_player->setPaused(true);
        emit changed();
    }
}

void SyncController::seek(double seconds)
{
    if (leading()) {
        if (m_player)
            m_player->seek(seconds);
        broadcast();
    } else if (canControl()) {
        m_bridge->control(QStringLiteral("seek"), seconds);
    }
}

void SyncController::setRate(double rate)
{
    rate = qBound(0.25, rate, 4.0); // what the sidecar accepts
    if (leading()) {
        m_rate = rate;
        apply();
    } else if (canControl()) {
        m_bridge->control(QStringLiteral("rate"), rate);
    }
}

void SyncController::apply()
{
    if (m_player) {
        m_player->setSpeed(m_rate);
        m_player->setPaused(!(m_wantPlay && m_player->loaded() && waitingIds().isEmpty()));
    }
    broadcast();
    emit changed();
}

void SyncController::broadcast()
{
    if (!inRoom() || !m_bridge->isHost() || !m_player)
        return;
    const bool loaded = m_player->loaded();
    QJsonArray waiting;
    for (const QString &id : waitingIds())
        waiting.append(id);
    m_bridge->sendMedia({
        {"playing", m_wantPlay && loaded && waiting.isEmpty()},
        {"position", m_player->position()},
        {"rate", m_rate},
        {"file", loaded ? QJsonValue(QJsonObject{{"name", m_player->fileName()}, {"size", m_player->fileSize()}}) : QJsonValue()},
        {"waiting", waiting},
    });
}

void SyncController::follow()
{
    if (!m_player || !m_player->loaded() || m_remote.isEmpty() || leading() || m_localPause)
        return;
    const bool playing = m_remote.value("playing").toBool();
    const double rate = m_remote.value("rate").toDouble(1);
    const qint64 t = now();
    if (m_player->paused() == playing)
        m_player->setPaused(!playing);
    if (t < m_settleUntil)
        return;
    const double target = Drift::target(playing, m_remote.value("position").toDouble(),
                                        // a double: the clock offset makes it fractional, and toInteger() gives 0 then
                                        qint64(m_remote.value("at").toDouble()), t, rate);
    const Drift::Step step = Drift::decide(target - m_player->position(), playing, m_nudging);
    m_nudging = step.speed != 1.0;
    if (step.seek) {
        m_player->seek(target);
        m_settleUntil = t + SettleMs;
    }
    m_player->setSpeed(rate * step.speed);
}

void SyncController::reportReady()
{
    if (!m_bridge || !m_player)
        return;
    const QString state = !m_player->loaded() ? QStringLiteral("none")
                          : m_player->buffering() ? QStringLiteral("buffering")
                                                  : QStringLiteral("ready");
    if (state == m_sentReady)
        return;
    m_sentReady = state;
    m_bridge->setReady(state);
}

void SyncController::onRoomChanged()
{
    if (!inRoom() || leading())
        m_localPause = false;
    if (!inRoom()) {
        m_remote = {};
        m_ready.clear();
        m_sentReady.clear(); // the next sidecar starts with "none"
    }
    reportReady();
    const bool lead = leading();
    if (lead && !m_wasLeading) {
        m_wantPlay = m_remote.value("playing").toBool(); // took over: carry on as the room was
        m_rate = m_remote.value("rate").toDouble(1);
        m_remote = {};
        apply();
    }
    m_wasLeading = lead;
    emit changed();
}

void SyncController::onMedia(const QJsonObject &state)
{
    if (leading())
        return;
    m_remote = state;
    follow();
    emit changed();
}

void SyncController::onControl(const QString &, const QString &action, double position) // position: speed for rate
{
    if (!leading())
        return; // the sidecar only passes these to the host of a media-'all' room
    if (action == QLatin1String("play"))
        play();
    else if (action == QLatin1String("pause"))
        pause();
    else if (action == QLatin1String("seek"))
        seek(position);
    else if (action == QLatin1String("rate"))
        setRate(position);
}
