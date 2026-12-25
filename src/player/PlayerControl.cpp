#include "PlayerControl.h"
#include "VideoLink.h"
#ifdef OPENRAVE_CAST
#include "CastSession.h"
#endif

#include <QUrl>

void PlayerControl::setPlayer(MpvPlayer *player)
{
    if (m_player == player)
        return;
    if (m_player)
        disconnect(m_player, nullptr, this, nullptr);
    m_player = player;
    if (player) {
        connect(player, &MpvPlayer::loadedChanged, this, &PlayerControl::playerStateChanged);
        connect(player, &MpvPlayer::bufferingChanged, this, &PlayerControl::playerStateChanged);
    }
    emit playerChanged();
    notify();
}

void PlayerControl::playerStateChanged()
{
    apply();
}

QObject *PlayerControl::cast() const
{
#ifdef OPENRAVE_CAST
    return m_cast;
#else
    return nullptr;
#endif
}

void PlayerControl::setCast(QObject *cast)
{
#ifdef OPENRAVE_CAST
    auto *session = qobject_cast<CastSession *>(cast);
    if (session == m_cast)
        return;
    if (m_cast)
        disconnect(m_cast, nullptr, this, nullptr);
    m_cast = session;
    if (session) {
        // What we want follows the TV (its remote, its end), and our player stays paused while it plays there.
        connect(session, &CastSession::stateChanged, this, [this] {
            if (casting() && leading())
                m_wantPlay = m_cast->playing(); // the TV's own remote; a member's TV follows the host instead
            apply();
            castStateChanged();
        });
    }
    emit playerChanged();
    notify();
#else
    Q_UNUSED(cast)
#endif
}

bool PlayerControl::casting() const
{
#ifdef OPENRAVE_CAST
    return m_cast && m_cast->casting();
#else
    return false;
#endif
}

// The twelve properties share one signal (a room's states arrive every 2 s): tell QML only when one of them moved, so
// no binding runs again for nothing.
void PlayerControl::notify()
{
    const QVariantList now{playing(), rate(), canControl(), localPause(), canSyncToHost(), waitingFor(), hostFile(),
                           hostFileSize(), hostVideo(), hostChannel(), m_webVideo, casting()};
    if (now == m_notified)
        return;
    m_notified = now;
    emit changed();
}

void PlayerControl::setWebVideo(bool on)
{
    if (on == m_webVideo)
        return;
    m_webVideo = on;
    notify();
}

void PlayerControl::play()
{
    m_wantPlay = true;
#ifdef OPENRAVE_CAST
    if (casting())
        m_cast->play();
#endif
    apply();
}

void PlayerControl::pause()
{
    m_wantPlay = false;
#ifdef OPENRAVE_CAST
    if (casting())
        m_cast->pause();
#endif
    apply();
}

void PlayerControl::seek(double seconds)
{
#ifdef OPENRAVE_CAST
    if (casting())
        m_cast->seek(seconds);
#endif
    if (m_player)
        m_player->seek(seconds); // ours follows, so coming back from the TV starts near there
    broadcast(true);
}

void PlayerControl::setRate(double rate)
{
    m_rate = qBound(0.25, rate, 4.0); // what the room's sidecar accepts too
    apply();
}

void PlayerControl::openVideo(const QString &linkOrId)
{
    if (!m_player)
        return;
    const QString id = VideoLink::id(linkOrId);
    // Not one for the built-in lookup: maybe an extension's source plays it, just here (never shared with a room).
    if ((id.isEmpty() || !m_webVideo) && m_player->loadFromExtension(linkOrId))
        return;
    // Else a direct link to a stream or file (an IPTV source, say): the player opens it itself, just here too.
    if (const QUrl url(linkOrId.trimmed()); id.isEmpty() && (url.scheme() == QLatin1String("http") || url.scheme() == QLatin1String("https"))
                                            && !url.host().isEmpty()) {
        const QString path = url.path().toLower();
        // shortcut: live judged by the extension (HLS playlists and TS are nearly always live TV); a VOD .m3u8 gets no seek bar
        const bool live = path.endsWith(QLatin1String(".m3u8")) || path.endsWith(QLatin1String(".m3u")) || path.endsWith(QLatin1String(".ts"));
        m_player->loadChannelStream(url.toString(), {}, {}, url.fileName().isEmpty() ? url.host() : url.host() + QStringLiteral(" · ") + url.fileName(), live);
        // It opens paused (as a channel does): play once it's open, or give up if it fails or something else opens first.
        auto *once = new QObject(this);
        // Just here: as a room member with a say, play() would ask the host to play the room's film for everyone.
        connect(m_player, &MpvPlayer::loadedChanged, once, [this, once] {
            if (!m_player->loaded())
                return;
            if (leading())
                play();
            else
                m_player->setPaused(false);
            delete once;
        });
        connect(m_player, &MpvPlayer::errorChanged, once, [this, once] { if (!m_player->error().isEmpty()) delete once; });
        connect(m_player, &MpvPlayer::openingChanged, once, [this, once] { if (!m_player->opening() && !m_player->loaded()) delete once; });
        return;
    }
    openWebVideo(id, linkOrId);
}

void PlayerControl::openWebVideo(const QString &, const QString &linkOrId)
{
    m_player->loadVideo(linkOrId); // also reports a link with no video in it
}

void PlayerControl::openChannel(const QString &channelId, int stream)
{
    if (m_player)
        m_player->loadChannel(channelId, stream);
}

void PlayerControl::apply()
{
    if (m_player) {
        m_player->setSpeed(m_rate);
        // On a TV, ours waits paused: the picture and sound are there, not here.
        m_player->setPaused(casting() || !(m_wantPlay && m_player->loaded() && waitingIds().isEmpty()));
    }
    broadcast();
    notify();
}
