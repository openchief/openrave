#pragma once

#include <QObject>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

// Favourites (the header's star, build feature "library"): movies, series and IPTV channels you starred, newest first,
// kept in <home>/library.db (LibraryDb.h), each as FavoritesData.h writes it.
class Favorites : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    Q_PROPERTY(QVariantList items READ items NOTIFY changed) // [{ kind, id, added, ...what it was saved with }]

public:
    explicit Favorites(QObject *parent = nullptr);

    QVariantList items() const { return m_items; }
    // Bind through items (Favorites.items.length >= 0 && Favorites.has(...)) to update as it changes.
    Q_INVOKABLE bool has(const QString &kind, const QString &id) const;
    // Star or unstar: kind "movie", "tv" or "channel"; info is what the page shows of it (a TMDB result, or a channel's
    // name, countryName and flag), kept so the Favourites page needs nothing else.
    Q_INVOKABLE void toggle(const QString &kind, const QString &id, const QVariantMap &info);

signals:
    void changed();

private:
    QVariantList m_items;
};
