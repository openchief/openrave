#pragma once

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QString>

// Finding the Bare runtime and the packages it runs, each its own folder with its own node_modules: p2p/ (rooms,
// P2PBridge) and resolver/ (web videos, MpvPlayer::loadVideo); also extensions' sources (MpvPlayer::loadFromExtension).
// A build ships only the folders of its features, and the runtime once, in bare/ (CMakeLists.txt).
namespace BareRuntime {

// Where the app keeps what `cmake --install` put next to it.
inline QString appDir()
{
#ifdef Q_OS_MACOS
    return QDir(QCoreApplication::applicationDirPath() + QStringLiteral("/../Resources")).absolutePath();
#else
    return QCoreApplication::applicationDirPath();
#endif
}

// A package's folder ("p2p" or "resolver"): inside the app, else the source tree (dev builds).
inline QString scriptsDir(const QString &name)
{
#ifdef OPENRAVE_HOOKS
    // Hooks build only (build feature "hooks"): OPENRAVE_P2P_DIR, OPENRAVE_RESOLVER_DIR. Normal builds
    // never take the code they run from the environment, debug or not.
    if (const QString env = qEnvironmentVariable(qPrintable(QStringLiteral("OPENRAVE_%1_DIR").arg(name.toUpper())));
        !env.isEmpty())
        return env;
#endif
    const QString bundled = appDir() + QLatin1Char('/') + name;
#ifdef OPENRAVE_SOURCE_DIR
    if (!QFileInfo::exists(bundled))
        return QStringLiteral(OPENRAVE_SOURCE_DIR "/") + name; // OPENRAVE_RUN_FROM_SOURCE builds: from the source tree
#endif
    return bundled; // other builds never run code from outside the app
}

// The native Bare binary: the app's one copy in bare/, else the one npm installed in the package (dev builds;
// node_modules/.bin/bare is a Node wrapper, not this). dir: the package or extension folder being run.
inline QString binary(const QString &dir)
{
#ifdef OPENRAVE_HOOKS
    if (const QString env = qEnvironmentVariable("OPENRAVE_BARE"); !env.isEmpty())
        return env;
#endif
    QStringList places{appDir() + QStringLiteral("/bare"), dir + QStringLiteral("/node_modules")};
#ifdef OPENRAVE_SOURCE_DIR
    // OPENRAVE_RUN_FROM_SOURCE builds: an extension's folder has no runtime of its own; use the one in the source tree.
    places << QStringLiteral(OPENRAVE_SOURCE_DIR "/p2p/node_modules") << QStringLiteral(OPENRAVE_SOURCE_DIR "/resolver/node_modules");
#endif
    for (const QString &where : places) {
        const QDir modules(where);
        for (const QString &pkg : modules.entryList({QStringLiteral("bare-runtime-*")}, QDir::Dirs)) {
            for (const char *name : {"bare", "bare.exe"}) {
                const QFileInfo bin(modules.filePath(pkg + QStringLiteral("/bin/") + QLatin1String(name)));
                if (bin.isExecutable())
                    return bin.absoluteFilePath();
            }
        }
    }
    return {};
}

} // namespace BareRuntime
