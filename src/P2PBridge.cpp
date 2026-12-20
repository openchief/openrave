#include "P2PBridge.h"
#include "PeerName.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QTimer>

namespace {

constexpr qint64 MaxUnterminatedOutput = 4 * 1024 * 1024; // the sidecar caps its own lines far below this

// Where p2p/index.js lives: shipped inside the app by `cmake --install`, else the source tree (dev builds).
QString p2pDir()
{
#ifndef NDEBUG
    // Dev override only; release builds never take the code they run from the environment.
    if (const QString env = qEnvironmentVariable("OPENRAVE_P2P_DIR"); !env.isEmpty())
        return env;
#endif
#ifdef Q_OS_MACOS
    const QString bundled = QCoreApplication::applicationDirPath() + QStringLiteral("/../Resources/p2p");
#else
    const QString bundled = QCoreApplication::applicationDirPath() + QStringLiteral("/p2p");
#endif
    if (QFileInfo::exists(bundled + QStringLiteral("/index.js")))
        return QDir(bundled).absolutePath();
    return QStringLiteral(OPENRAVE_P2P_DIR);
}

// The native Bare binary npm installed for this platform (node_modules/.bin/bare is a Node wrapper).
QString bareBinary(const QString &dir)
{
#ifndef NDEBUG
    if (const QString env = qEnvironmentVariable("OPENRAVE_BARE"); !env.isEmpty())
        return env;
#endif
    const QDir modules(dir + QStringLiteral("/node_modules"));
    for (const QString &pkg : modules.entryList({QStringLiteral("bare-runtime-*")}, QDir::Dirs)) {
        for (const char *name : {"bare", "bare.exe"}) {
            const QFileInfo bin(modules.filePath(pkg + QStringLiteral("/bin/") + QLatin1String(name)));
            if (bin.isExecutable())
                return bin.absoluteFilePath();
        }
    }
    return {};
}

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
        m_proc.write(m_outbox); // commands sent while the sidecar was starting
        m_outbox.clear();
    });
    // Only a failed start is reported here; crashes and exits are reported once, by finished().
    connect(&m_proc, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart)
            return;
        m_outbox.clear();
        setState(QStringLiteral("idle"));
        emit errorOccurred(tr("P2P core failed to start: %1").arg(m_proc.errorString()));
    });
    connect(&m_proc, &QProcess::finished, this, [this] {
        m_code.clear();
        m_peers.clear();
        m_outbox.clear();
        setState(QStringLiteral("idle"));
        emit peersChanged();
        if (m_leaving) {
            // Leaving a room = a fresh sidecar: no room state, a new identity, ready to create or join again.
            m_leaving = false;
            startSidecar();
        } else {
            emit errorOccurred(tr("P2P core stopped"));
        }
    });

    startSidecar();
}

void P2PBridge::startSidecar()
{
    const QString dir = p2pDir();
    const QString bare = bareBinary(dir);
    if (bare.isEmpty()) {
        // Deferred so QML has connected its handlers by the time this fires.
        QTimer::singleShot(0, this, [this, dir] {
            emit errorOccurred(tr("Bare runtime not found in %1/node_modules (run npm install in p2p/)").arg(dir));
        });
        return;
    }
    m_proc.setWorkingDirectory(dir);
    m_proc.start(bare, {dir + QStringLiteral("/index.js")});
}

P2PBridge::~P2PBridge()
{
    // No handlers during teardown: nothing may restart the sidecar or signal a half-destroyed object.
    disconnect(&m_proc, nullptr, this, nullptr);
    if (m_proc.state() == QProcess::NotRunning)
        return;
    m_proc.closeWriteChannel(); // sidecar leaves the swarm cleanly on stdin EOF
    if (!m_proc.waitForFinished(3000)) {
        m_proc.kill();
        m_proc.waitForFinished(1000);
    }
}

void P2PBridge::create()
{
    setState(QStringLiteral("creating"));
    send({{"type", "create"}, {"name", m_username}});
}

void P2PBridge::join(const QString &code)
{
    setState(QStringLiteral("joining"));
    send({{"type", "join"}, {"code", code}, {"name", m_username}});
}

void P2PBridge::leave()
{
    if (m_proc.state() == QProcess::NotRunning || m_leaving)
        return;
    m_leaving = true;
    send({{"type", "leave"}}); // the sidecar leaves the swarm and exits; finished() starts a new one
    // The sidecar gives up on a clean leave after 3 s; if it still hasn't exited, stop it so the UI never hangs.
    QTimer::singleShot(4000, this, [this] {
        if (m_leaving)
            m_proc.kill();
    });
}

void P2PBridge::approve(const QString &id, bool allow)
{
    send({{"type", "approve"}, {"id", id}, {"allow", allow}});
}

void P2PBridge::sendChat(const QString &text)
{
    send({{"type", "send"}, {"data", QJsonObject{{"type", "chat"}, {"text", text}}}}); // peers name us from our link
}

void P2PBridge::send(const QJsonObject &msg)
{
    const QByteArray line = QJsonDocument(msg).toJson(QJsonDocument::Compact) + '\n';
    switch (m_proc.state()) {
    case QProcess::Running:
        m_proc.write(line);
        break;
    case QProcess::Starting: // e.g. a quick Create right after Disconnect
        m_outbox += line;
        break;
    case QProcess::NotRunning:
        setState(QStringLiteral("idle"));
        emit errorOccurred(tr("P2P core is not running"));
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
    } else if (type == "join-closed") {
        emit joinRequestClosed(msg.value("id").toString());
    } else if (type == "join-request") {
        const QString id = msg.value("id").toString();
        emit joinRequest(id, PeerName::label(msg.value("name").toString(), id));
    } else if (type == "peer") {
        const QString id = msg.value("id").toString();
        if (id.isEmpty() || m_peers.contains(id))
            return;
        const QString label = PeerName::label(msg.value("name").toString(), id);
        m_peers.insert(id, label);
        emit peersChanged();
        emit peerJoined(label);
    } else if (type == "peer-left") {
        const QString label = m_peers.take(msg.value("id").toString());
        if (label.isEmpty())
            return;
        emit peersChanged();
        emit peerLeft(label);
    } else if (type == "message") {
        const QJsonObject data = msg.value("data").toObject();
        if (data.value("type").toString() == "chat")
            emit chatReceived(PeerName::label(msg.value("name").toString(), msg.value("from").toString()),
                              data.value("text").toString().left(MaxChatLength));
    } else if (type == "error") {
        if (m_state != "inRoom")
            setState(QStringLiteral("idle")); // a failed create/join leaves us able to try again
        emit errorOccurred(msg.value("message").toString());
    }
}

void P2PBridge::setState(const QString &state)
{
    if (m_state == state)
        return;
    m_state = state;
    emit stateChanged();
}
