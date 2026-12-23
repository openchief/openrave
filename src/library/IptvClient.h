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
    enum Role { Kind = Qt::UserRole + 1, Id, Name, AltName, Country, CountryName, Flag, Feeds, HasStreams, Collapsed, Count, State };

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
    // A channel's streams, working ones first: [{ title, url, referrer, userAgent, quality, labels, state }]
    Q_INVOKABLE QVariantList streams(const QString &channelId) const;
    // Check this channel's streams (a row on screen asks): those not checked in the last few hours, a few at a time,
    // the latest asked first. Each check reads the start of the stream, never the video itself.
    Q_INVOKABLE void check(const QString &channelId);
    QString logoUrl(const QString &channelId) const; // for image://art/iptv/<id> (ArtworkProvider)
    // One stream of a channel by its index in iptv-org's list (what rooms share: MpvPlayer::loadChannel); the first if
    // the index is out of range. False if the channel isn't known or has no streams.
    bool stream(const QString &channelId, int index, IptvStream *out, QString *channelName) const;

signals:
    void statusChanged();
    void filterChanged();

private:
    explicit IptvClient(QObject *parent = nullptr);
    void setStatus(const QString &status, const QString &error = {});
    void fetched(); // a download finished: when all have, read the files (off the main thread)
    void rebuild(); // the rows, from the catalogue, filters and collapsed countries
    QStringList streamStates(const IptvChannel &c) const; // per stream: "online", "offline" or ""
    void pump(); // start queued checks while there's room
    void checked(const QString &url, bool online);
    void saveChecks();

    struct Row { int channel; QString country; int count; int first; }; // channel -1: the country's header
    QNetworkAccessManager m_net;
    std::shared_ptr<const IptvCatalog> m_catalog;
    QHash<QString, int> m_byId; // channel id -> index in the catalogue
    QList<Row> m_rows;
    QSet<QString> m_collapsed;
    QString m_status, m_error, m_search, m_category;
    int m_matches = 0;
    int m_pending = 0;
    QHash<int, int> m_rowOf; // channel index -> its row, while shown
    struct Check { bool online; qint64 at; };
    QHash<QString, Check> m_checks; // stream url -> last check (kept in <home>/iptv/checks.json)
    QList<int> m_queue; // channels to check, latest asked last
    QSet<QString> m_running; // stream urls being checked
    bool m_saveQueued = false;
};
