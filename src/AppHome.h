#pragma once

#include <QDir>
#include <QFile>
#include <QString>

// Where OpenRave keeps everything it saves: ~/.openrave, or $OPENRAVE_HOME when set.
namespace AppHome {

inline QString path()
{
    const QString env = qEnvironmentVariable("OPENRAVE_HOME");
    return env.isEmpty() ? QDir::homePath() + QStringLiteral("/.openrave") : QDir(env).absolutePath();
}

// Creates the folder if needed, private to the user (it will hold the library and, later, keys).
inline bool ensure()
{
    const QString dir = path();
    if (!QDir().mkpath(dir))
        return false;
    return QFile::setPermissions(dir, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
}

inline QString configFile() { return path() + QStringLiteral("/config.ini"); }
inline QString nodeKeyFile() { return path() + QStringLiteral("/node_priv_key.json"); } // identity (NodeKey.h)
inline QString libraryFile() { return path() + QStringLiteral("/library.db"); } // SQLite media library (idea.md §7b)

} // namespace AppHome
