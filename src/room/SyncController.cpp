#include "SyncController.h"
#include "Features.h"
#include "Drift.h"

#ifdef OPENRAVE_AVAILABLE
#include "MediaLinks.h"
#endif
#ifdef OPENRAVE_CAST
#include "CastSession.h"
#endif

#include <QDateTime>
#include <QFileInfo>
#include <QJsonDocument>
#include <cmath>
#include <QJsonArray>

namespace {
constexpr int HeartbeatMs = 2000; // the host resends its state this often (idea.md §8)
constexpr int FollowMs = 500; // a member checks its drift this often
constexpr int SettleMs = 1000;
constexpr qint64 OpenGapMs = 2000; // a member opens what the host plays at most this often (followHostMedia)
qint64 now() { return QDateTime::currentMSecsSinceEpoch(); }
} // namespace

SyncController::SyncController(QObject *parent) : PlayerControl(parent)
{
    m_heartbeat.setInterval(FollowMs);
    connect(&m_heartbeat, &QTimer::timeout, this, [this] {
        if (!inRoom())
            return;
        if (leading()) {
            if (++m_ticks % (HeartbeatMs / FollowMs) == 0) // the timer runs at the follow rate
                broadcast(true);
        } else {
            follow();
        }
        if (m_catchUpUntil && now() > m_catchUpUntil) { // free play: caught up after a sync; back on our own
            m_catchUpUntil = 0;
            apply();
        } else if (m_catchUpUntil) {
            m_wantPlay = m_remote.value("playing").toBool(); // the host paused meanwhile: so do we, after too
            follow(true);
        }
    }); // started on entering a room (onRoomChanged)
    m_openLater.setSingleShot(true);
    connect(&m_openLater, &QTimer::timeout, this, &SyncController::followHostMedia);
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
            notify();
        });
        connect(bridge, &P2PBridge::mediaReceived, this, &SyncController::onMedia);
        connect(bridge, &P2PBridge::controlRequested, this, &SyncController::onControl);
        connect(bridge, &P2PBridge::videoRequested, this, &SyncController::onVideoRequest);
        connect(bridge, &P2PBridge::channelRequested, this, &SyncController::onChannelRequest);
        connect(bridge, &P2PBridge::peerReady, this, [this](const QString &id, const QString &state, bool casting) {
            m_ready.insert(id, state);
            casting ? void(m_castingPeers.insert(id)) : void(m_castingPeers.remove(id));
            if (leading())
                apply();
        });
    }
    emit bridgeChanged();
    notify();
}

// The player opened, closed or buffers: the room hears of it, and a member's new file jumps to where the room is.
void SyncController::playerStateChanged()
{
    reportReady();
    if (leading())
        apply();
    else
        follow();
}

bool SyncController::inRoom() const
{
    // A guest is in once the room state names it, a few seconds before its own DHT announcements finish ("joined").
    return m_bridge && (m_bridge->state() == QLatin1String("inRoom")
                        || (m_bridge->state() == QLatin1String("joining") && !m_bridge->myId().isEmpty()));
}

bool SyncController::leading() const
{
    return !inRoom() || m_bridge->isHost() || m_bridge->freePlay();
}

bool SyncController::freePlay() const
{
    return inRoom() && m_bridge->freePlay();
}

bool SyncController::canSyncToHost() const
{
    return freePlay() && !m_bridge->isHost() && !m_remote.isEmpty();
}

void SyncController::syncToHost()
{
    if (!canSyncToHost() || !m_player || !m_player->loaded())
        return;
    m_wantPlay = m_remote.value("playing").toBool(); // from here on, we carry on as the host was
    m_rate = m_remote.value("rate").toDouble(1);
    m_settleUntil = 0;
    m_nudging = false;
    m_catchUpUntil = now() + 6000; // a jump lands a little late while the decoder catches up; play that away too
    follow(true);
    notify();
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
    if (!inRoom() || freePlay())
        return {}; // free play: nobody waits for anyone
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
    m_catchUpUntil = 0; // our own click ends a sync's catching up
    if (leading()) {
        PlayerControl::play();
    } else if (m_localPause) { // back to wherever the room is now
        m_localPause = false;
        m_settleUntil = 0;
        follow();
        notify();
    } else if (canControl()) {
        m_bridge->control(QStringLiteral("play"));
    }
}

void SyncController::pause()
{
    m_catchUpUntil = 0;
    if (leading()) {
        PlayerControl::pause();
    } else if (canControl()) {
        m_bridge->control(QStringLiteral("pause"));
    } else { // no say over the room: pause just ours (the room doesn't wait for us)
        m_localPause = true;
        if (m_player)
            m_player->setPaused(true);
        notify();
    }
}

void SyncController::seek(double seconds)
{
    m_catchUpUntil = 0;
    if (leading()) {
        PlayerControl::seek(seconds);
    } else if (canControl()) {
        m_bridge->control(QStringLiteral("seek"), seconds);
    }
}

void SyncController::setRate(double rate)
{
    rate = qBound(0.25, rate, 4.0); // what the sidecar accepts
    m_catchUpUntil = 0;
    if (leading()) {
        PlayerControl::setRate(rate);
    } else if (canControl()) {
        m_bridge->control(QStringLiteral("rate"), rate);
    }
}

void SyncController::setWebVideo(bool on)
{
    const bool was = webVideo();
    PlayerControl::setWebVideo(on);
    if (on && !was && !m_remote.isEmpty())
        onMedia(m_remote); // turned on in a room where the host plays a web video: open it now
}

void SyncController::openWebVideo(const QString &id, const QString &linkOrId)
{
    if (!id.isEmpty() && inRoom() && !leading() && canControl())
        m_bridge->controlVideo(id); // comes back with the host's state, which opens it here too
    else
        PlayerControl::openWebVideo(id, linkOrId);
}

void SyncController::broadcast(bool force)
{
    if (!inRoom() || !m_bridge->isHost() || !m_player) {
        m_lastSent = {}; // whoever leads next starts with a full state
        return;
    }
    const bool loaded = m_player->loaded();
    QJsonArray waiting;
    for (const QString &id : waitingIds())
        waiting.append(id);
    QJsonObject file{{"name", m_player->fileName()}, {"size", m_player->fileSize()}};
    if (!m_player->videoId().isEmpty())
        file.insert("video", m_player->videoId()); // a web video: members open it themselves (onMedia)
    if (!m_player->channelId().isEmpty()) { // an IPTV channel: by ID, never its address; members tune in (onMedia)
        file.insert("channel", m_player->channelId());
        file.insert("stream", m_player->channelStream());
    }
#ifdef OPENRAVE_AVAILABLE
    // A file linked to a title: which title and episode, and the hash that proves the copy (idea.md §7b), never its
    // path. Members with the same file linked open theirs (followHostMedia).
    if (const QVariantMap link = MediaLinks::linkOf(m_player->filePath()); !link.isEmpty())
        file.insert("title", QJsonObject::fromVariantMap(link));
#endif
    QJsonObject state{
        {"playing", m_wantPlay && loaded && waiting.isEmpty()},
        {"rate", m_rate},
        {"file", loaded ? QJsonValue(file) : QJsonValue()},
        {"waiting", waiting},
        {"casting", QJsonArray::fromStringList(castingIds())},
    };
    m_bridge->setCastingIds(castingIds()); // our own panel's marks
    if (!force && state == m_lastSent)
        return;
    m_lastSent = state;
    state.insert("position", playPosition()); // the host's TV, when it casts: the room follows what's on it
    m_bridge->sendMedia(state);
}

double SyncController::playPosition() const
{
#ifdef OPENRAVE_CAST
    if (casting())
        return m_cast->position();
#endif
    return m_player ? m_player->position() : 0;
}

QStringList SyncController::castingIds() const
{
    QStringList ids(m_castingPeers.begin(), m_castingPeers.end());
    if (casting() && m_bridge && !m_bridge->myId().isEmpty())
        ids << m_bridge->myId();
    ids.sort();
    return ids;
}

void SyncController::castStateChanged()
{
    reportReady(); // buffering on the TV holds the room as buffering here would
    if (inRoom() && m_bridge->isHost())
        broadcast(true);
    else
        follow();
}

void SyncController::follow(bool force)
{
    if (!m_player || !m_player->loaded() || m_remote.isEmpty() || (leading() && !force) || m_localPause)
        return;
#ifdef OPENRAVE_CAST
    // Our TV follows the host: play and pause as the room, and a seek when it drifts more than a second (TVs can't
    // play a little faster to catch up, and report where they are about once a second).
    if (casting()) {
        const bool playing = m_remote.value("playing").toBool();
        if (playing != m_cast->playing())
            playing ? m_cast->play() : m_cast->pause();
        const qint64 t = now();
        if (m_player->live() || t < m_settleUntil || m_cast->state() == QLatin1String("loading"))
            return;
        const double target = Drift::target(playing, m_remote.value("position").toDouble(), qint64(m_remote.value("at").toDouble()), t,
                                            m_remote.value("rate").toDouble(1));
        if (std::abs(target - m_cast->position()) > 1.2) {
            m_cast->seek(target);
            m_settleUntil = t + 4000; // the TV needs a moment to land and say where it is
        }
        return;
    }
#endif
    const bool playing = m_remote.value("playing").toBool();
    const double rate = m_remote.value("rate").toDouble(1);
    const qint64 t = now();
    if (m_player->paused() == playing)
        m_player->setPaused(!playing);
    if (m_player->live())
        return; // live TV: each viewer's stream has its own timeline, so only play and pause are the room's
    if (t < m_settleUntil)
        return;
    double target = Drift::target(playing, m_remote.value("position").toDouble(),
                                        // a double: the clock offset makes it fractional, and toInteger() gives 0 then
                                        qint64(m_remote.value("at").toDouble()), t, rate);
    // Our copy may be shorter than the host's: stop at its end rather than seek past it again on every check.
    if (const double end = m_player->duration(); end > 0 && target > end - 0.5) {
        if (m_player->position() >= end - 1.5)
            return;
        target = end - 0.5;
    }
    const Drift::Step step = Drift::decide(target - m_player->position(), playing, m_nudging);
    m_nudging = step.speed != 1.0;
    if (step.seek) {
        // Far off on a stream: the nearest keyframe is enough (an exact seek decodes from the one before and can
        // rebuffer, which pauses the room); the speed nudge closes what's left. A file of our own seeks exactly.
        m_player->seek(target, m_player->fileSize() > 0 || std::abs(target - m_player->position()) < 5);
        m_settleUntil = t + SettleMs;
    }
    m_player->setSpeed(rate * step.speed);
}

void SyncController::reportReady()
{
    if (!m_bridge || !m_player || !inRoom()) // outside a room there's nobody to tell; entering one sends it
        return;
    QString state = !m_player->loaded() ? QStringLiteral("none")
                    : m_player->buffering() ? QStringLiteral("buffering")
                                            : QStringLiteral("ready");
#ifdef OPENRAVE_CAST
    if (casting()) // the TV's: loading or buffering on it holds the room
        state = m_cast->state() == QLatin1String("loading") || m_cast->state() == QLatin1String("buffering") ? QStringLiteral("buffering")
                                                                                                        : QStringLiteral("ready");
#endif
    const QString sent = state + (casting() ? QStringLiteral("+tv") : QString());
    if (sent == m_sentReady)
        return;
    m_sentReady = sent;
    m_bridge->setReady(state, casting());
}

void SyncController::onRoomChanged()
{
    const QJsonObject room = m_remote; // what the room was doing, for carrying on as it was below
    if (inRoom() != m_heartbeat.isActive())
        inRoom() ? m_heartbeat.start() : m_heartbeat.stop();
    if (!inRoom() || leading())
        m_localPause = false;
    if (!inRoom()) {
        m_openLater.stop();
        m_remote = {};
        m_hostVideoSeen.clear();
        m_hostChannelSeen.clear();
        m_hostTitleSeen.clear();
        m_ready.clear();
        m_castingPeers.clear();
        m_sentReady.clear(); // the next sidecar starts with "none"
    }
    if (!inRoom() || !m_bridge->isHost())
        m_lastSent = {}; // host again later: the first state goes out in full, not skipped as unchanged
    reportReady();
    const bool lead = leading();
    if (lead && !m_wasLeading) {
        if (!room.isEmpty()) { // took over, left, or free play: carry on as the room was
            m_wantPlay = room.value("playing").toBool();
            m_rate = room.value("rate").toDouble(1);
        }
        if (!freePlay() || m_bridge->isHost())
            m_remote = {}; // a free-play member keeps the host's state for syncToHost
        apply();
    }
    if (!inRoom() || m_bridge->isHost())
        m_catchUpUntil = 0;
    m_wasLeading = lead;
    notify();
}

void SyncController::onMedia(const QJsonObject &state)
{
    if (inRoom() && m_bridge->isHost())
        return;
    m_remote = state; // in free play, kept for syncToHost and the host's file name; not followed
    // The host started a web video: everyone can open the same stream, so do it for the member (a file needs their
    // own copy). Only when it changes, so a free-play member's own pick isn't undone every 2 s, nor a failed one
    // retried. The ID was checked by the sidecar (cleanMedia) and is checked again by loadVideo.
    // The host moved off a video or channel: forget it, so coming back to the same one tunes us in again.
    if (hostVideo().isEmpty())
        m_hostVideoSeen.clear();
    if (hostChannel().isEmpty())
        m_hostChannelSeen.clear();
    if (!hostLinked())
        m_hostTitleSeen.clear();
    // At most one open per OpenGapMs: a host flipping videos or channels fast would make every member start a lookup
    // or a stream each time. The latest wins once the gap is over.
    if (const qint64 wait = m_lastHostOpen + OpenGapMs - now(); wait > 0)
        m_openLater.start(int(wait));
    else
        followHostMedia();
    follow();
    notify();
}

void SyncController::followHostMedia()
{
    if (inRoom() && m_bridge->isHost())
        return;
    if (const QString video = hostVideo(); m_webVideo && m_player && !video.isEmpty() && video != m_hostVideoSeen) {
        m_hostVideoSeen = video;
        if (video != m_player->videoId() && video != m_player->pendingVideoId()) {
            m_lastHostOpen = now();
            m_player->loadVideo(video);
        }
    }
    // The same for an IPTV channel, when this build has IPTV: from our own copy of iptv-org's list.
    if (const QString channel = hostChannel(); BuildFeatures::Library && BuildFeatures::Iptv && m_player && !channel.isEmpty()) {
        const int stream = m_remote.value("file").toObject().value("stream").toInt();
        const QString key = channel + QLatin1Char('#') + QString::number(stream);
        if (key != m_hostChannelSeen) {
            m_hostChannelSeen = key;
            const bool open = m_player->channelId() == channel && m_player->channelStream() == stream;
            const bool pending = m_player->pendingChannel() == channel && m_player->pendingStream() == stream; // the stream too: a switch to the same channel's other one must open
            if (!open && !pending) {
                m_lastHostOpen = now();
                m_player->loadChannel(channel, stream);
            }
        }
    }
#ifdef OPENRAVE_AVAILABLE
    // A linked title: our own copy of it, if we've linked the very same file (title, episode, size and hash).
    if (const QJsonObject title = m_remote.value("file").toObject().value("title").toObject(); m_player && !title.isEmpty()) {
        const QString key = QString::fromUtf8(QJsonDocument(title).toJson(QJsonDocument::Compact));
        if (key != m_hostTitleSeen) {
            m_hostTitleSeen = key;
            const QString path = MediaLinks::match(title.value("kind").toString(), title.value("id").toInteger(),
                                                   title.value("season").toInt(-1), title.value("episode").toInt(-1),
                                                   hostFileSize(), title.value("hash").toString());
            if (!path.isEmpty() && path != QFileInfo(m_player->filePath()).canonicalFilePath()) {
                m_lastHostOpen = now();
                m_player->load(QUrl::fromLocalFile(path));
            }
        }
    }
#endif
}

void SyncController::openChannel(const QString &channelId, int stream)
{
    if (m_player && inRoom() && !leading() && canControl())
        m_bridge->controlChannel(channelId, stream); // comes back with the host's state, which tunes us in too
    else
        PlayerControl::openChannel(channelId, stream);
}

void SyncController::onChannelRequest(const QString &, const QString &channelId, int stream)
{
    if (leading() && m_player && BuildFeatures::Library && BuildFeatures::Iptv) // only to the host of a media-'all' room
        m_player->loadChannel(channelId, stream);
}

void SyncController::onVideoRequest(const QString &, const QString &videoId)
{
    if (leading() && m_player && m_webVideo) // the sidecar only passes these to the host of a media-'all' room
        m_player->loadVideo(videoId);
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
