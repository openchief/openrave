#pragma once

#include "IptvData.h"

#include <QColor>
#include <QNetworkAccessManager>
#include <QMutex>
#include <QObject>
#include <QSet>
#include <QtQml/qqmlregistration.h>

#include <memory>

class QJSEngine;
class QQmlEngine;

// IPTV's channels (build feature "iptv"): iptv-org's catalogue (IptvData.h), downloaded at most once a day into
// <home>/iptv/ and used from there, also offline. Shaped for the TV screen (qml/iptv/): a country's channels in rows by
// category, search across every country, the streams on screen checked, and each logo's tile colour.
class IptvClient : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    Q_PROPERTY(QString status READ status NOTIFY statusChanged) // "", "loading", "ready" or "error"
    Q_PROPERTY(QString error READ error NOTIFY statusChanged)
    Q_PROPERTY(QVariantList categories READ categories NOTIFY statusChanged) // [{ id, name }]: those channels use
    // The country whose channels the TV screen shows: the system's region at first, then the last one picked.
    Q_PROPERTY(QString country READ country WRITE setCountry NOTIFY countryChanged)
    // Goes up whenever a check comes back or a logo's colour is known: bindings on stateOf/logoColor read it to update.
    Q_PROPERTY(int revision READ revision NOTIFY revisionChanged)

public:
    static IptvClient *instance();
    static IptvClient *create(QQmlEngine *, QJSEngine *);

    QString status() const { return m_status; }
    QString error() const { return m_error; }
    QVariantList categories() const;
    QString country() const { return m_country; }
    void setCountry(const QString &code);
    int revision() const { return m_revision; }

    Q_INVOKABLE void load(); // download what's stale, then read it all; once per run, unless it failed
    // Countries that have channels: [{ code, name, flag, count }] by name (count: channels with a stream).
    Q_INVOKABLE QVariantList countries() const;
    // A country's channels in rows by category, biggest first ("Other" for none): [{ id, name, channels: [{ id, name,
    // altName }] }]. all false: only channels with a stream that isn't known to be dead.
    Q_INVOKABLE QVariantList rows(const QString &country, bool all) const;
    // Channels anywhere whose name or ID has this text: [{ id, name, altName, flag, countryName }], at most limit.
    Q_INVOKABLE QVariantList find(const QString &text, bool all, int limit = 150) const;
    // A channel's state from its checks (IptvCatalog::channelState): "online", "limited", "offline", "none" or "".
    Q_INVOKABLE QString stateOf(const QString &channelId) const;
    Q_INVOKABLE int bestStream(const QString &channelId) const; // the first working stream's index, else 0
    // A channel's streams, working ones first: [{ title, url, referrer, userAgent, quality, labels, state, index }]
    Q_INVOKABLE QVariantList streams(const QString &channelId) const;
    // One channel as on a tile: { id, name, altName, flag, countryName }; empty if it isn't in the list.
    Q_INVOKABLE QVariantMap channel(const QString &channelId) const;
    // Check this channel's streams (a tile on screen asks): those not checked in the last few hours, a few at a time,
    // the latest asked first. Each check reads the start of the stream, never the video itself.
    Q_INVOKABLE void check(const QString &channelId);
    // The tile colour for a channel's logo (IptvCatalog::tileColor), once the logo has been decoded; "" before that.
    Q_INVOKABLE QString logoColor(const QString &channelId) const;
    void setLogoColor(const QString &channelId, const QColor &color); // from ArtworkProvider, on the main thread
    QString logoUrl(const QString &channelId) const; // for image://art/iptv/<id> (ArtworkProvider)
    // One stream of a channel by its index in iptv-org's list (what rooms share: MpvPlayer::loadChannel); the first if
    // the index is out of range. False if the channel isn't known or has no streams.
    bool stream(const QString &channelId, int index, IptvStream *out, QString *channelName) const;

signals:
    void statusChanged();
    void countryChanged();
    void revisionChanged();

private:
    explicit IptvClient(QObject *parent = nullptr);
    void setStatus(const QString &status, const QString &error = {});
    void fetched(); // a download finished: when all have, read the files (off the main thread)
    QStringList streamStates(const IptvChannel &c) const; // per stream: "online", "offline" or ""
    bool shown(const IptvChannel &c, bool all) const; // listed: has a stream, and (unless all) one not known to be dead
    QVariantMap tile(const IptvChannel &c) const;
    void bump(); // revision + 1, once per event loop pass
    void pump(); // start queued checks while there's room
    void startCheck(const IptvStream &s); // its host is public: read the start of the stream
    void checked(const QString &url, bool online);
    void saveChecks(bool now = false); // now: on this thread (at exit), else on a worker

    QNetworkAccessManager m_net;
    std::shared_ptr<const IptvCatalog> m_catalog; // replaced whole, never changed: a copy stays valid on any thread
    mutable QMutex m_catalogLock; // around m_catalog for logoUrl, the one reader off the main thread
    QHash<QString, QString> m_colors; // channel id -> tile colour "#rrggbb"
    QString m_status, m_error, m_country;
    int m_pending = 0;
    int m_revision = 0;
    bool m_bumpQueued = false;
    struct Check { bool online; qint64 at; };
    QHash<QString, Check> m_checks; // stream url -> last check (kept in <home>/iptv/checks.json)
    QList<int> m_queue; // channels to check, latest asked last
    QSet<QString> m_running; // stream urls being checked
    bool m_saveQueued = false;
};
