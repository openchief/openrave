#pragma once

#include "DownloadBackend.h"

#include <QHash>
#include <QSet>
#include <QStringList>
#include <QTimer>
#include <QVariantMap>
#include <memory>

namespace libtorrent {
struct session;
struct torrent_handle;
struct add_torrent_params;
} // namespace libtorrent

// The built-in torrent client (build feature "downloads"): a libtorrent session, polled once a second on the GUI
// thread (libtorrent does its work on its own threads, so nothing here blocks). Torrents and the session's state are
// saved in <home>/downloads/ (<id>.resume, session.dat), so downloads carry on after a restart; files go to the folder.
class TorrentEngine : public DownloadBackend
{
    Q_OBJECT

public:
    TorrentEngine(const QString &folder, const DownloadsData::Options &options, QObject *parent = nullptr);
    ~TorrentEngine() override; // saves what changed, waiting a few seconds at most

    QVariantList items() const override { return m_items; }
    QString addMagnet(const QString &magnet) override;
    QString addTorrentFile(const QByteArray &data) override;
    void pause(const QString &id) override;
    void resume(const QString &id) override;
    void remove(const QString &id, bool deleteFiles) override;
    void apply(const DownloadsData::Options &options) override;
    void setFolder(const QString &folder) { m_folder = folder; } // for torrents added after

private:
    QString add(libtorrent::add_torrent_params &params);
    void poll();
    void saveResume(bool all);
    void handleAlerts();
    void rebuild(); // m_items from m_status, in m_order
    static QString stateDir();

    void applyLocalLimits();

    std::unique_ptr<libtorrent::session> m_session;
    QHash<QString, libtorrent::torrent_handle> m_handles; // by id
    QHash<QString, QVariantMap> m_status; // by id: its item (libtorrent reports only what changed)
    QStringList m_order; // ids, newest first
    QSet<QString> m_stopped; // paused here for reaching a seeding limit: "done"
    QVariantList m_items;
    QString m_folder;
    DownloadsData::Options m_options;
    int m_pendingSaves = 0; // resume data asked for and not in yet
    QTimer m_poll;
    int m_ticks = 0;
};
