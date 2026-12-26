#pragma once

#include "DownloadsData.h"

#include <QObject>
#include <QVariantList>

// What downloads torrents for the Downloads singleton: the built-in client (TorrentEngine) or the user's qBittorrent
// (QbtClient). IDs are info hashes in hex (DownloadsData::isTorrentId).
class DownloadBackend : public QObject
{
    Q_OBJECT

public:
    using QObject::QObject;

    // [{ id, name, state (DownloadsData::qbtState's names), progress 0-1, size, done, down, up (bytes/s),
    //    eta (s, -1 unknown), seeds, peers, ratio, path (where it's saved; "" if unknown), error }]
    virtual QVariantList items() const = 0;
    virtual QString addMagnet(const QString &magnet) = 0; // "" when added, else why not
    virtual QString addTorrentFile(const QByteArray &data) = 0;
    virtual void pause(const QString &id) = 0;
    virtual void resume(const QString &id) = 0;
    virtual void remove(const QString &id, bool deleteFiles) = 0;
    // The options (speed, seeding, queue, network...), for torrents already added too. A client uses those it can.
    virtual void apply(const DownloadsData::Options &options) = 0;

signals:
    void changed(); // items
    void problem(const QString &message); // the client can't work, and why; "" once it can again
    void failed(const QString &message); // one action didn't work (e.g. a torrent couldn't be added), to tell the user
};
