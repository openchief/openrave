#pragma once

#include "AppHome.h"

#include <QDateTime>
#include <QFile>
#include <QString>

// The download client's debug log (Settings → Downloads → Write a log; config.ini's debugLog): one timestamped line
// per event in <home>/downloads/client.log, which becomes client.log.1 at 10 MB. Off, nothing is written. Never
// passwords, API keys or session cookies. An append-only log, so not QSaveFile: a crash loses at most the last line.
namespace DownloadLog {

inline bool &enabled()
{
    static bool on = false;
    return on;
}

inline QString file() { return AppHome::path() + QStringLiteral("/downloads/client.log"); }

inline void write(const QString &line)
{
    if (!enabled())
        return;
    QFile f(file());
    if (f.size() > 10 * 1024 * 1024) {
        QFile::remove(file() + QStringLiteral(".1"));
        QFile::rename(file(), file() + QStringLiteral(".1"));
    }
    if (f.open(QIODevice::Append | QIODevice::Text)) {
        f.setPermissions(QFile::ReadOwner | QFile::WriteOwner);
        f.write((QDateTime::currentDateTime().toString(Qt::ISODateWithMs) + QLatin1Char(' ')
                 + QString(line).replace(QLatin1Char('\n'), QLatin1Char(' ')) + QLatin1Char('\n')).toUtf8());
    }
}

} // namespace DownloadLog
