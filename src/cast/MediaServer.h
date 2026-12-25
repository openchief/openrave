#pragma once

#include <QHash>
#include <QHostAddress>
#include <QObject>
#include <QPointer>
#include <QTcpServer>
#include <functional>

class QIODevice;
class QTcpSocket;

// The files a TV fetches while casting (idea.md §7d): a small HTTP server on a random port, serving only what's been
// shared, each under a random token, and only to the TV's address. Byte ranges, so the TV can seek. Sent in chunks as
// the connection drains, so a film is never read into memory.
class MediaServer : public QObject
{
    Q_OBJECT

public:
    explicit MediaServer(QObject *parent = nullptr);

    // Share a file with one address: its link, http://<local>:<port>/<token>/<name>, or "" if the server can't start.
    // local: our address as the TV sees it (CastV2Client::localAddress).
    QString share(const QString &path, const QString &contentType, const QHostAddress &allowed, const QHostAddress &local);
    // A stream made fresh for each request (a repackaged or converted film: CastStream), sent as it comes, no ranges.
    QString shareStream(std::function<QIODevice *()> make, const QString &name, const QString &contentType,
                        const QHostAddress &allowed, const QHostAddress &local);
    // Something small held here (subtitles as WebVTT).
    QString shareData(const QByteArray &data, const QString &name, const QString &contentType, const QHostAddress &allowed,
                      const QHostAddress &local);
    void clear(); // nothing shared any more; open transfers end

private:
    void onConnection();
    void onRequest(QTcpSocket *socket);
    void pump(QTcpSocket *socket);

    struct Shared {
        QString path, contentType;
        QHostAddress allowed;
        std::function<QIODevice *()> make; // a stream
        QByteArray data; // held here
    };
    struct Transfer {
        QPointer<QIODevice> file;
        qint64 left = 0; // -1: until the stream ends
    };
    QString add(const QString &name, Shared shared, const QHostAddress &local);

    QTcpServer m_server;
    QHash<QString, Shared> m_shared; // by "/<token>/<name>"
    QHash<QTcpSocket *, Transfer> m_transfers;
};
