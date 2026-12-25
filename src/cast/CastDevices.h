#pragma once

#include <QElapsedTimer>
#include <QHash>
#include <QHostAddress>
#include <QObject>
#include <QTimer>
#include <QUdpSocket>
#include <QVariantList>

// The TVs on the local network (build feature "cast", idea.md §7d): Cast devices, found by asking mDNS for
// _googlecast._tcp every few seconds while searching. Each is { id, name, model, host, port, kind: "cast" }; one not
// heard from for a while drops off. A device's address is where its answer came from, never one named in it, so a
// made-up answer can only point at the machine that sent it.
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
    void expire();

    struct Device {
        QString id, name, model;
        QHostAddress host;
        quint16 port = 0;
        qint64 seen = 0;
    };
    QUdpSocket m_socket;
    QTimer m_ask;
    QElapsedTimer m_clock;
    QHash<QString, Device> m_devices; // by id
};
