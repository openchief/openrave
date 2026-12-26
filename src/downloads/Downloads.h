#pragma once

#include "DownloadsData.h"

#include <QObject>
#include <QPointer>
#include <QUrl>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

class DownloadBackend;

// The download client (build feature "downloads"): the built-in one (TorrentEngine, libtorrent) or the user's own
// qBittorrent (QbtClient), picked in Settings → Downloads. Its settings live in config.ini's [downloads], where they
// can be edited by hand too (read at start): client, folder, qbtUrl/qbtUser/qbtPassword, and the options
// (DownloadsData::Options), each checked as it's read.
class Downloads : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    Q_PROPERTY(QVariantList items READ items NOTIFY changed) // DownloadBackend::items
    Q_PROPERTY(QString client READ client NOTIFY settingsChanged) // "builtin" or "qbittorrent"
    Q_PROPERTY(QString folder READ folder NOTIFY settingsChanged) // where the built-in client saves
    // DownloadsData::Options as a map: { downloadLimit, uploadLimit, seeding, ratioLimit, seedDays, ... }; setOption changes one
    Q_PROPERTY(QVariantMap options READ options NOTIFY settingsChanged)
    Q_PROPERTY(QUrl logFolder READ logFolder CONSTANT) // where the debug log is written
    Q_PROPERTY(QString qbtUrl READ qbtUrl NOTIFY settingsChanged)
    Q_PROPERTY(QString qbtUser READ qbtUser NOTIFY settingsChanged)
    Q_PROPERTY(QString problem READ problem NOTIFY problemChanged) // why the client can't work; "" when it can

public:
    explicit Downloads(QObject *parent = nullptr);
    ~Downloads() override;

    QVariantList items() const;
    QString client() const { return m_client; }
    QString folder() const { return m_folder; }
    QVariantMap options() const { return DownloadsData::toMap(m_options); }
    QUrl logFolder() const;
    QString qbtUrl() const { return m_qbtUrl; }
    QString qbtUser() const { return m_qbtUser; }
    QString problem() const { return m_problem; }

    // A magnet link, or a .torrent file's path or file:// URL. "" when added, else why not.
    Q_INVOKABLE QString add(const QString &text);
    QString addTorrentData(const QByteArray &torrent); // a .torrent's bytes (VOA, from an indexer); "" when added
    Q_INVOKABLE void pause(const QString &id);
    Q_INVOKABLE void resume(const QString &id);
    Q_INVOKABLE void remove(const QString &id, bool deleteFiles);
    Q_INVOKABLE void useBuiltin();
    Q_INVOKABLE void setFolder(const QUrl &folder);
    // One option (a key of options), saved and applied at once; a value that doesn't check out keeps the old one.
    Q_INVOKABLE void setOption(const QString &key, const QVariant &value);
    // Switch to qBittorrent at this address. password "" keeps the saved one. "" when it can try, else why not.
    Q_INVOKABLE QString useQbittorrent(const QString &url, const QString &user, const QString &password);

signals:
    void changed();
    void settingsChanged();
    void problemChanged();
    void failed(const QString &message); // an add or other action didn't work: say so

private:
    void start(); // the client m_client names
    void save();
    void setProblem(const QString &message);

    QPointer<DownloadBackend> m_backend;
    QString m_client, m_folder, m_qbtUrl, m_qbtUser, m_qbtPassword, m_problem;
    DownloadsData::Options m_options;
};
