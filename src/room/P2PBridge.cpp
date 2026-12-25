#include "P2PBridge.h"
#include "AppHome.h"
#include "BareRuntime.h"
#include "Features.h"
#include "NodeKey.h"
#include "PeerName.h"
#include "VideoLink.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QTimer>

namespace {

constexpr qint64 MaxUnterminatedOutput = 4 * 1024 * 1024; // the sidecar caps its own lines far below this

} // namespace

P2PBridge::P2PBridge(QObject *parent)
    : QObject(parent)
{
    connect(&m_proc, &QProcess::readyReadStandardOutput, this, [this] {
        while (m_proc.canReadLine()) {
            const QJsonDocument doc = QJsonDocument::fromJson(m_proc.readLine());
            if (doc.isObject())
                handle(doc.object());
        }
        if (m_proc.bytesAvailable() > MaxUnterminatedOutput) {
            qWarning("p2p: dropping oversized output with no newline");
            m_proc.readAllStandardOutput();
        }
    });
    connect(&m_proc, &QProcess::readyReadStandardError, this, [this] {
        qWarning().noquote() << "p2p:" << m_proc.readAllStandardError().trimmed();
    });
    connect(&m_proc, &QProcess::started, this, [this] {
        // The identity goes first, over stdin: it never shows up in the process list or environment.
        if (!m_seed.isEmpty())
            m_proc.write(QJsonDocument(QJsonObject{{"type", "identity"}, {"seed", m_seed}}).toJson(QJsonDocument::Compact) + '\n');
        m_proc.write(std::exchange(m_outbox, {})); // commands sent while the sidecar was starting
    });
    // Only a failed start is reported here; crashes and exits are reported once, by finished().
    connect(&m_proc, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart)
            return;
        m_outbox.clear();
        setState(QStringLiteral("idle"));
        emit errorOccurred(tr("P2P core failed to start: %1").arg(m_proc.errorString()));
    });
    // All bookkeeping first, signals last: a handler may send a command, and that must find this finished.
    connect(&m_proc, &QProcess::finished, this, [this] {
        m_leaveKill.stop();
        const bool left = std::exchange(m_leaving, false);
        const QString notice = std::exchange(m_leaveNotice, {});
        if (!left)
            m_outbox.clear(); // crashed or exited on its own: the next Create or Join starts a new one
        const bool queued = !m_outbox.isEmpty(); // a Create or Join clicked while we were leaving
        if (queued)
            startSidecar();
        else
            setState(QStringLiteral("idle")); // also clears the room
        if (!left)
            emit errorOccurred(tr("P2P core stopped; create or join to start it again"));
        else if (!notice.isEmpty()) // after going idle, which clears old errors
            emit errorOccurred(notice);
    });

    m_leaveKill.setSingleShot(true);
    m_leaveKill.setInterval(4000); // the sidecar gives up on a clean leave after 3 s
    connect(&m_leaveKill, &QTimer::timeout, this, [this] {
        if (m_leaving)
            m_proc.kill(); // still not gone: stop it so the UI never hangs
    });

    if (!BuildFeatures::Rooms)
        return; // built without rooms: no identity file, no Bare process
    m_seed = NodeKey::loadOrCreate(AppHome::nodeKeyFile(), &m_identityError);
    if (m_seed.isEmpty())
        qWarning().noquote() << "identity:" << m_identityError; // shown again on Create/Join
    // Not started yet: the first Create or Join starts it, so sessions without rooms run no P2P process.
}

void P2PBridge::startSidecar()
{
    const QString dir = BareRuntime::scriptsDir(QStringLiteral("p2p"));
    const QString bare = BareRuntime::binary(dir);
    if (bare.isEmpty()) {
        // Deferred so QML has connected its handlers by the time this fires.
        QTimer::singleShot(0, this, [this, dir] {
            m_outbox.clear();
            setState(QStringLiteral("idle"));
            emit errorOccurred(tr("Bare runtime not found for %1 (run npm ci --prefix p2p)").arg(dir));
        });
        return;
    }
    m_proc.setWorkingDirectory(dir);
    m_proc.start(bare, {dir + QStringLiteral("/index.js")});
}

bool P2PBridge::hasIdentity()
{
    if (!BuildFeatures::Rooms) {
        emit errorOccurred(tr("This build has no rooms (build it with FEATURES=rooms)"));
        return false;
    }
    if (!m_seed.isEmpty())
        return true;
    emit errorOccurred(tr("No identity: %1").arg(m_identityError));
    return false;
}

P2PBridge::~P2PBridge()
{
    // No handlers during teardown: nothing may restart the sidecar or signal a half-destroyed object.
    disconnect(&m_proc, nullptr, this, nullptr);
    if (m_proc.state() == QProcess::NotRunning)
        return;
    m_proc.closeWriteChannel(); // sidecar leaves the swarm cleanly on stdin EOF
    // Short, so quitting never freezes the window; peers see the link drop either way.
    if (!m_proc.waitForFinished(1000)) {
        m_proc.kill();
        m_proc.waitForFinished(500);
    }
}

void P2PBridge::create(bool inviteAll, const QString &media)
{
    if (!hasIdentity())
        return;
    setState(QStringLiteral("creating"));
    send({{"type", "create"}, {"name", m_username},
          {"invite", inviteAll ? "all" : "host"}, {"media", media}}); // the sidecar takes anything else as "host"
}

void P2PBridge::join(const QString &code)
{
    if (!hasIdentity())
        return;
    setState(QStringLiteral("joining"));
    send({{"type", "join"}, {"code", code}, {"name", m_username}});
}

void P2PBridge::leave()
{
    if (m_proc.state() == QProcess::NotRunning || m_leaving)
        return;
    m_leaving = true;
    m_outbox.clear();
    // Written directly: send() holds commands back while leaving. The sidecar exits; the next Create or Join starts a
    // new one.
    m_proc.write(QJsonDocument(QJsonObject{{"type", "leave"}}).toJson(QJsonDocument::Compact) + '\n');
    m_leaveKill.start();
    setState(QStringLiteral("idle")); // out of the room now, not once the old sidecar has finished closing its links
}

void P2PBridge::approve(const QString &id, bool allow)
{
    for (Request &r : m_requests) {
        if (r.id != id)
            continue;
        if (r.answering)
            return; // a second click while the first is on its way
        r.answering = true;
        emit requestsChanged();
        send({{"type", "approve"}, {"id", id}, {"allow", allow}}); // the core answers join-closed, or an error and keeps it
        return;
    }
}

QVariantList P2PBridge::requests() const
{
    QVariantList out;
    for (const Request &r : m_requests)
        out.append(QVariantMap{{"id", r.id}, {"label", r.label}, {"answering", r.answering}});
    return out;
}

void P2PBridge::setMuted(const QString &id, bool muted)
{
    if (muted == m_muted.contains(id))
        return;
    if (muted)
        m_muted.insert(id);
    else
        m_muted.remove(id);
    m_peerList.clear();
        emit peersChanged();
}

void P2PBridge::sendChat(const QString &text)
{
    send({{"type", "send"}, {"data", QJsonObject{{"type", "chat"}, {"text", text}}}}); // peers name us from our link
}

void P2PBridge::kick(const QString &id)
{
    send({{"type", "kick"}, {"id", id}});
}

void P2PBridge::makeHost(const QString &id)
{
    send({{"type", "handover"}, {"id", id}});
}

void P2PBridge::endRoom()
{
    send({{"type", "end"}});
}

void P2PBridge::newCode()
{
    send({{"type", "new-code"}});
}

void P2PBridge::closeInvites()
{
    send({{"type", "close-invites"}});
}

void P2PBridge::sendMedia(const QJsonObject &state)
{
    QJsonObject msg = state;
    msg.insert("type", "media");
    send(msg);
}

void P2PBridge::control(const QString &action, double value)
{
    send({{"type", "control"}, {"action", action}, {action == "rate" ? "rate" : "position", value}});
}

void P2PBridge::controlVideo(const QString &videoId)
{
    send({{"type", "control"}, {"action", "video"}, {"video", videoId}});
}

void P2PBridge::controlChannel(const QString &channelId, int stream)
{
    send({{"type", "control"}, {"action", "channel"}, {"channel", channelId}, {"stream", stream}});
}

void P2PBridge::setCastingIds(const QStringList &ids)
{
    if (ids == m_castingIds)
        return;
    m_castingIds = ids;
    emit castingChanged();
}

void P2PBridge::setReady(const QString &state, bool casting)
{
    send({{"type", "ready"}, {"state", state}, {"casting", casting}});
}

QVariantList P2PBridge::peers() const
{
    if (!m_peerList.isEmpty() || m_peers.isEmpty())
        return m_peerList; // made once per change (cleared where peersChanged is emitted), not per binding
    for (auto it = m_peers.cbegin(); it != m_peers.cend(); ++it)
        m_peerList.append(QVariantMap{{"id", it.key()}, {"label", it.value()}, {"host", it.key() == m_hostId}});
    std::sort(m_peerList.begin(), m_peerList.end(), [](const QVariant &a, const QVariant &b) {
        return a.toMap().value("label").toString().localeAwareCompare(b.toMap().value("label").toString()) < 0;
    });
    return m_peerList;
}

void P2PBridge::send(const QJsonObject &msg)
{
    if (!BuildFeatures::Rooms)
        return;
    const QByteArray line = QJsonDocument(msg).toJson(QJsonDocument::Compact) + '\n';
    // Only Create and Join start a sidecar or wait for the next one; anything else belongs to a room that's gone.
    const QString type = msg.value("type").toString();
    const bool starts = type == QLatin1String("create") || type == QLatin1String("join");
    if (m_leaving) { // the old sidecar is on its way out
        if (starts)
            m_outbox += line;
        return;
    }
    switch (m_proc.state()) {
    case QProcess::Running:
        m_proc.write(line);
        break;
    case QProcess::Starting:
        m_outbox += line;
        break;
    case QProcess::NotRunning:
        if (starts) {
            m_outbox += line;
            startSidecar();
        }
        break;
    }
}

void P2PBridge::handle(const QJsonObject &msg)
{
    const QString type = msg.value("type").toString();
    if (type == "created" || type == "joined") {
        m_code = msg.value("code").toString(); // guests can share the code too
        if (m_state == "inRoom")
            emit stateChanged(); // only the code changed
        else
            setState(QStringLiteral("inRoom"));
    } else if (type == "room") {
        m_myId = msg.value("me").toString();
        m_hostId = msg.value("host").toString();
        m_inviteAll = msg.value("invite").toString() == "all";
        m_mediaAll = msg.value("media").toString() == "all";
        m_freePlay = msg.value("media").toString() == "free";
        m_invitesOpen = msg.value("open").toBool(true);
        emit roomChanged();
        m_peerList.clear();
        emit peersChanged(); // the host mark may have moved
    } else if (type == "code") {
        m_code = msg.value("code").toString();
        emit stateChanged();
    } else if (type == "closed") {
        m_leaveNotice = msg.value("reason").toString() == "kicked" ? tr("You were removed from the room")
                                                                    : tr("The host ended the room");
        leave();
    } else if (type == "join-closed") {
        const QString id = msg.value("id").toString();
        if (m_requests.removeIf([&id](const Request &r) { return r.id == id; }) > 0)
            emit requestsChanged();
        emit joinRequestClosed(id);
    } else if (type == "join-request") {
        const QString id = msg.value("id").toString();
        if (id.isEmpty() || std::any_of(m_requests.cbegin(), m_requests.cend(), [&id](const Request &r) { return r.id == id; }))
            return;
        const QString label = PeerName::label(msg.value("name").toString(), id);
        m_requests.append({id, label});
        emit requestsChanged();
        emit joinRequest(id, label);
    } else if (type == "peer") {
        const QString id = msg.value("id").toString();
        if (id.isEmpty() || m_peers.contains(id))
            return;
        QString label = PeerName::label(msg.value("name").toString(), id);
        // Someone already looked exactly like this in this room (same name, same 6-char id), even if they've left:
        // a matching 6-char prefix takes seconds to grind, so show more of the key.
        const QString owner = m_labelOwners.value(label);
        if (!owner.isEmpty() && owner != id)
            label = PeerName::label(msg.value("name").toString(), id, 12);
        else
            m_labelOwners.insert(label, id);
        m_peers.insert(id, label);
        m_peerList.clear();
        emit peersChanged();
        emit peerJoined(label);
    } else if (type == "peer-left") {
        const QString label = m_peers.take(msg.value("id").toString());
        if (label.isEmpty())
            return;
        m_peerList.clear();
        emit peersChanged();
        emit peerLeft(label);
    } else if (type == "message") {
        const QJsonObject data = msg.value("data").toObject();
        const QString from = msg.value("from").toString();
        if (data.value("type").toString() != "chat")
            return;
        // Same cleaning as names (no RTL overrides, control or invisible characters, capped marks); nothing left: skip.
        const QString text = PeerName::clean(data.value("text").toString(), MaxChatLength);
        if (!text.isEmpty() && !m_muted.contains(from))
            emit chatReceived(m_peers.value(from, PeerName::label(msg.value("name").toString(), from)), text);
    } else if (type == "media") {
        // The core checked its time too; a day off can only be nonsense, and would overflow SyncController's clock maths.
        if (const double at = msg.value("at").toDouble(); !std::isfinite(at) || std::abs(at - double(QDateTime::currentMSecsSinceEpoch())) > 86400000.0)
            return;
        // The file name is the host's to choose: cleaned like names and chat (no direction overrides or invisibles).
        QJsonObject state = msg;
        if (QJsonObject file = state.value("file").toObject(); !file.isEmpty()) {
            file.insert("name", PeerName::clean(file.value("name").toString(), MaxFileNameLength));
            // A linked title (MediaLinks.h): TMDB IDs, episode and hash only, each checked (the sidecar did too).
            if (file.contains("title")) {
                static const QRegularExpression hash(QStringLiteral("^[0-9a-f]{40}$"));
                const QJsonObject t = file.value("title").toObject();
                const qint64 id = t.value("id").toInteger();
                const auto number = [&t](const char *key) {
                    return t.value(key).isDouble() && t.value(key).toInt(-2) >= -1 && t.value(key).toInt(-2) <= 9999;
                };
                const bool ok = (t.value("kind") == QLatin1String("movie") || t.value("kind") == QLatin1String("tv"))
                                && id > 0 && id < 1000000000000 && number("season") && number("episode")
                                && hash.match(t.value("hash").toString()).hasMatch();
                if (ok)
                    file.insert("title", QJsonObject{{"kind", t.value("kind")}, {"id", id}, {"season", t.value("season")},
                                                     {"episode", t.value("episode")}, {"hash", t.value("hash")}});
                else
                    file.remove("title");
            }
            state.insert("file", file);
        }
        // Who plays on a TV: members' keys only (the sidecar checked them too), for the room panel's mark.
        static const QRegularExpression key(QStringLiteral("^[0-9a-f]{64}$"));
        QStringList casting;
        for (const QJsonValue &v : state.value("casting").toArray())
            if (const QString id = v.toString(); key.match(id).hasMatch() && casting.size() < 64)
                casting << id;
        setCastingIds(casting);
        emit mediaReceived(state);
    } else if (type == "control") {
        const QString action = msg.value("action").toString();
        if (action == QLatin1String("video")) {
            if (const QString id = msg.value("video").toString(); VideoLink::isId(id)) // the sidecar checked it too
                emit videoRequested(msg.value("from").toString(), id);
            return;
        }
        if (action == QLatin1String("channel")) { // the sidecar checked it too
            static const QRegularExpression channelId(QStringLiteral("^[A-Za-z0-9][A-Za-z0-9_.-]{0,99}$"));
            const QString id = msg.value("channel").toString();
            const int stream = msg.value("stream").toInt(-1);
            if (channelId.match(id).hasMatch() && stream >= 0 && stream <= 999)
                emit channelRequested(msg.value("from").toString(), id, stream);
            return;
        }
        emit controlRequested(msg.value("from").toString(), action, msg.value(action == "rate" ? "rate" : "position").toDouble());
    } else if (type == "ready") {
        emit peerReady(msg.value("id").toString(), msg.value("state").toString(), msg.value("casting").toBool());
    } else if (type == "error") {
        // An answer the core refused (e.g. a full room): its request stays, to answer again.
        bool changed = false;
        for (Request &r : m_requests)
            changed |= std::exchange(r.answering, false);
        if (changed)
            emit requestsChanged();
        if (m_state != "inRoom")
            setState(QStringLiteral("idle")); // a failed create/join leaves us able to try again
        emit errorOccurred(msg.value("message").toString());
    } else if (type == "notice") { // shown like an error, but we keep waiting
        emit errorOccurred(msg.value("message").toString());
    }
}

void P2PBridge::setState(const QString &state)
{
    if (m_state == state)
        return;
    m_state = state;
    const bool cleared = state == QLatin1String("idle") && (!m_myId.isEmpty() || !m_peers.isEmpty() || !m_code.isEmpty());
    if (state == QLatin1String("idle")) { // out of any room: nothing of the last one may count (a failed create, a leave)
        m_code.clear();
        m_invitesOpen = true;
        m_peers.clear();
        m_labelOwners.clear();
        m_myId.clear();
        m_hostId.clear();
        m_muted.clear();
        setCastingIds({});
    }
    const bool hadRequests = state == QLatin1String("idle") && !m_requests.isEmpty();
    if (hadRequests)
        m_requests.clear(); // for a room we're no longer in
    emit stateChanged();
    if (hadRequests)
        emit requestsChanged();
    if (cleared) {
        m_peerList.clear();
        emit peersChanged();
        emit roomChanged();
    }
}
