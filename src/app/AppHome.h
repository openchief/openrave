#pragma once

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QString>

// Where OpenRave keeps everything it saves: ~/.openrave, or $OPENRAVE_HOME when set.
namespace AppHome {

inline QString path()
{
    const QString env = qEnvironmentVariable("OPENRAVE_HOME");
    return env.isEmpty() ? QDir::homePath() + QStringLiteral("/.openrave") : QDir(env).absolutePath();
}

// Creates the folder if needed, private to the user: it holds the identity key (NodeKey.h).
// Created with the permissions rather than given them after, because on Windows only creation turns them into an
// owner-only ACL; setPermissions there just toggles read-only. On Unix the chmod also fixes an older, wider folder.
inline bool ensure()
{
    const QString dir = path();
    const auto ownerOnly = QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner;
    if (!QDir(dir).exists()
        && !(QDir().mkpath(QFileInfo(dir).absolutePath()) && QDir().mkdir(dir, ownerOnly)))
        return false;
    return QFile::setPermissions(dir, ownerOnly);
}

inline QString configFile() { return path() + QStringLiteral("/config.ini"); }
inline QString nodeKeyFile() { return path() + QStringLiteral("/node_priv_key.json"); } // identity (NodeKey.h)
inline QString libraryFile() { return path() + QStringLiteral("/library.db"); } // favourites, linked files (LibraryDb.h)
inline QString metadataDir() { return path() + QStringLiteral("/metadata"); } // TMDB responses and artwork (idea.md §7b)

} // namespace AppHome
