#include "LibraryDb.h"
#include "AppHome.h"

#include <QSqlQuery>

QSqlDatabase LibraryDb::db()
{
    static const QString name = QStringLiteral("library");
    if (QSqlDatabase::contains(name))
        return QSqlDatabase::database(name);
    QSqlDatabase d = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), name);
    d.setDatabaseName(AppHome::libraryFile());
    if (!AppHome::ensure() || !d.open()) {
        qWarning("library: couldn't open %s", qPrintable(AppHome::libraryFile()));
        return d;
    }
    QFile::setPermissions(AppHome::libraryFile(), QFile::ReadOwner | QFile::WriteOwner);
    QSqlQuery(d).exec(QStringLiteral("PRAGMA foreign_keys = ON"));
    return d;
}
