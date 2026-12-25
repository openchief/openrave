#include "Favorites.h"
#include "AppHome.h"
#include "FavoritesData.h"
#include "LibraryDb.h"

#include <QSqlQuery>

namespace {

QString kindOf(const QVariant &v) { return v.toMap().value(QStringLiteral("kind")).toString(); }
QString idOf(const QVariant &v) { return v.toMap().value(QStringLiteral("id")).toString(); }

bool insert(const QVariantMap &e)
{
    QSqlQuery q(LibraryDb::db());
    q.prepare(QStringLiteral("INSERT OR IGNORE INTO favorites (kind, id, added, info) VALUES (?, ?, ?, ?)"));
    q.addBindValue(e.value(QStringLiteral("kind")));
    q.addBindValue(e.value(QStringLiteral("id")));
    q.addBindValue(e.value(QStringLiteral("added")));
    q.addBindValue(QString::fromUtf8(FavoritesData::write({e})));
    return q.exec();
}

} // namespace

Favorites::Favorites(QObject *parent) : QObject(parent)
{
    QSqlDatabase db = LibraryDb::db();
    QSqlQuery q(db);
    q.exec(QStringLiteral("CREATE TABLE IF NOT EXISTS favorites (kind TEXT NOT NULL, id TEXT NOT NULL, added INTEGER NOT NULL,"
                          " info TEXT NOT NULL, PRIMARY KEY (kind, id))"));
    // Once: the list from before library.db (favorites.json, left where it is).
    if (q.exec(QStringLiteral("PRAGMA user_version")) && q.next() && q.value(0).toInt() == 0) {
        db.transaction();
        if (QFile f(AppHome::path() + QStringLiteral("/favorites.json")); f.open(QIODevice::ReadOnly))
            for (const QVariant &e : FavoritesData::read(f.readAll()))
                insert(e.toMap());
        q.exec(QStringLiteral("PRAGMA user_version = 1"));
        db.commit();
    }
    if (q.exec(QStringLiteral("SELECT info FROM favorites ORDER BY added DESC")))
        while (q.next()) // read back through FavoritesData, so what's kept is checked as when it was saved
            m_items += FavoritesData::read(q.value(0).toByteArray());
}

bool Favorites::has(const QString &kind, const QString &id) const
{
    for (const QVariant &v : m_items)
        if (kindOf(v) == kind && idOf(v) == id)
            return true;
    return false;
}

void Favorites::toggle(const QString &kind, const QString &id, const QVariantMap &info)
{
    for (int i = 0; i < m_items.size(); ++i) {
        if (kindOf(m_items[i]) == kind && idOf(m_items[i]) == id) {
            QSqlQuery q(LibraryDb::db());
            q.prepare(QStringLiteral("DELETE FROM favorites WHERE kind = ? AND id = ?"));
            q.addBindValue(kind);
            q.addBindValue(id);
            if (!q.exec())
                qWarning("favorites: couldn't save");
            m_items.removeAt(i);
            emit changed();
            return;
        }
    }
    const QVariantMap e = FavoritesData::entry(kind, id, info, QDateTime::currentMSecsSinceEpoch());
    if (e.isEmpty())
        return;
    if (!insert(e))
        qWarning("favorites: couldn't save");
    m_items.prepend(e);
    emit changed();
}
