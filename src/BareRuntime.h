#pragma once

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QString>

// Finding the Bare runtime and the p2p/ scripts it runs: the room sidecar (P2PBridge) and the video resolver
// (MpvPlayer::loadVideo).
namespace BareRuntime {

// Where p2p/ lives: shipped inside the app by `cmake --install`, else the source tree (dev builds).
inline QString scriptsDir()
{
#ifdef OPENRAVE_DEV_OVERRIDES
    // Opt-in dev override (cmake -DOPENRAVE_DEV_OVERRIDES=ON): normal builds never take the code they run from the
    // environment, debug or not.
    if (const QString env = qEnvironmentVariable("OPENRAVE_P2P_DIR"); !env.isEmpty())
        return env;
#endif
#ifdef Q_OS_MACOS
    const QString bundled = QCoreApplication::applicationDirPath() + QStringLiteral("/../Resources/p2p");
#else
    const QString bundled = QCoreApplication::applicationDirPath() + QStringLiteral("/p2p");
#endif
#ifndef NDEBUG
    if (!QFileInfo::exists(bundled + QStringLiteral("/index.js")))
        return QStringLiteral(OPENRAVE_P2P_DIR); // dev builds run it from the source tree
#endif
    return QDir(bundled).absolutePath(); // release builds never run code from outside the app
}

// The native Bare binary npm installed for this platform (node_modules/.bin/bare is a Node wrapper).
inline QString binary(const QString &dir)
{
#ifdef OPENRAVE_DEV_OVERRIDES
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

} // namespace BareRuntime
