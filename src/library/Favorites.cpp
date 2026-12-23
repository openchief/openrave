#include "Favorites.h"
#include "AppHome.h"
#include "FavoritesData.h"

#include <QSaveFile>

namespace {
QString file() { return AppHome::path() + QStringLiteral("/favorites.json"); }
}

Favorites::Favorites(QObject *parent) : QObject(parent)
{
    QFile f(file());
    if (f.open(QIODevice::ReadOnly))
        m_items = FavoritesData::read(f.readAll());
}

bool Favorites::has(const QString &kind, const QString &id) const
{
    for (const QVariant &v : m_items) {
        const QVariantMap m = v.toMap();
        if (m.value(QStringLiteral("kind")).toString() == kind && m.value(QStringLiteral("id")).toString() == id)
            return true;
    }
    return false;
}

void Favorites::toggle(const QString &kind, const QString &id, const QVariantMap &info)
{
    for (int i = 0; i < m_items.size(); ++i) {
        const QVariantMap m = m_items[i].toMap();
        if (m.value(QStringLiteral("kind")).toString() == kind && m.value(QStringLiteral("id")).toString() == id) {
            m_items.removeAt(i);
            save();
            emit changed();
            return;
        }
    }
    const QVariantMap e = FavoritesData::entry(kind, id, info, QDateTime::currentMSecsSinceEpoch());
    if (e.isEmpty())
        return;
    m_items.prepend(e);
    save();
    emit changed();
}

void Favorites::save() const
{
    QSaveFile f(file()); // all or nothing: a crash mid-write keeps the old list
    if (!AppHome::ensure() || !f.open(QIODevice::WriteOnly) || f.write(FavoritesData::write(m_items)) < 0 || !f.commit())
        qWarning("favorites: couldn't save %s", qPrintable(file()));
}
