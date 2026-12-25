#pragma once

#include <QElapsedTimer>
#include <QHash>
#include <QHostAddress>
#include <QNetworkAccessManager>
#include <QObject>
#include <QSet>
#include <QUrl>
#include <QTimer>
#include <QUdpSocket>
#include <QVariantList>

// The TVs on the local network (build feature "cast", idea.md §7d): Cast devices, found by asking mDNS for
// _googlecast._tcp, and DLNA renderers, by asking SSDP for MediaRenderers and reading each one's description, every few
// seconds while searching. Each is { id, name, model, host, port, kind: "cast" | "dlna" } (DLNA adds its control links);
// one not heard from for a while drops off. A device's address is where its answer came from, never one named in it,
// and a DLNA description is only read from that address, so a made-up answer can only point at the machine that sent it.
class CastDevices : public QObject
{
    Q_OBJECT

public:
    explicit CastDevices(QObject *parent = nullptr);

    QVariantList devices() const;
    bool searching() const { return m_ask.isActive(); }
    void setSearching(bool on);
    QVariantMap find(const QString &id) const; // {} if not known

signals:
    void changed();

private:
    void ask();
    void read();
    void readSsdp();
    void describe(const QUrl &location, const QHostAddress &from); // fetch and read a renderer's description
    void expire();

    struct Device {
        QString id, name, model;
        QHostAddress host;
        quint16 port = 0;
        qint64 seen = 0;
        QString kind = QStringLiteral("cast");
        QUrl avTransport, renderingControl, connectionManager; // DLNA
        QUrl location; // DLNA: its description, to know it again
    };
    QUdpSocket m_socket, m_ssdp;
    QNetworkAccessManager m_net;
    QSet<QString> m_describing; // descriptions on their way
    QTimer m_ask;
    QElapsedTimer m_clock;
    QHash<QString, Device> m_devices; // by id
};
