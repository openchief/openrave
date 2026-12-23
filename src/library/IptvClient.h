#pragma once

#include "IptvData.h"

#include <QAbstractListModel>
#include <QNetworkAccessManager>
#include <QSet>
#include <QtQml/qqmlregistration.h>

#include <memory>

class QJSEngine;
class QQmlEngine;

// The IPTV page's channels (build feature "iptv"): iptv-org's catalogue (IptvData.h), downloaded at most once a day
// into <home>/iptv/ and used from there, also offline. As a list model it holds one row per country (a header, which
// can be collapsed) followed by that country's channels, narrowed by the search text and the category.
class IptvClient : public QAbstractListModel
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    Q_PROPERTY(QString status READ status NOTIFY statusChanged) // "", "loading", "ready" or "error"
    Q_PROPERTY(QString error READ error NOTIFY statusChanged)
    Q_PROPERTY(QString search MEMBER m_search WRITE setSearch NOTIFY filterChanged)
    Q_PROPERTY(QString category MEMBER m_category WRITE setCategory NOTIFY filterChanged) // "" for all
    Q_PROPERTY(int matches READ matches NOTIFY filterChanged) // channels that match, collapsed or not
    Q_PROPERTY(QVariantList categories READ categories NOTIFY statusChanged) // [{ id, name }]

public:
    enum Role { Kind = Qt::UserRole + 1, Id, Name, AltName, Country, CountryName, Flag, Feeds, HasStreams, Collapsed, Count };

    static IptvClient *instance();
    static IptvClient *create(QQmlEngine *, QJSEngine *);

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    QString status() const { return m_status; }
    QString error() const { return m_error; }
    int matches() const { return m_matches; }
    QVariantList categories() const;
    void setSearch(const QString &text);
    void setCategory(const QString &id);

    Q_INVOKABLE void load(); // download what's stale, then read it all; once per run, unless it failed
    Q_INVOKABLE void toggleCountry(const QString &country);
    // A channel's streams: [{ title, url, referrer, userAgent, quality, labels }]
    Q_INVOKABLE QVariantList streams(const QString &channelId) const;
    QString logoUrl(const QString &channelId) const; // for image://art/iptv/<id> (ArtworkProvider)

signals:
    void statusChanged();
    void filterChanged();

private:
    explicit IptvClient(QObject *parent = nullptr);
    void setStatus(const QString &status, const QString &error = {});
    void fetched(); // a download finished: when all have, read the files (off the main thread)
    void rebuild(); // the rows, from the catalogue, filters and collapsed countries

    struct Row { int channel; QString country; int count; int first; }; // channel -1: the country's header
    QNetworkAccessManager m_net;
    std::shared_ptr<const IptvCatalog> m_catalog;
    QHash<QString, int> m_byId; // channel id -> index in the catalogue
    QList<Row> m_rows;
    QSet<QString> m_collapsed;
    QString m_status, m_error, m_search, m_category;
    int m_matches = 0;
    int m_pending = 0;
};
