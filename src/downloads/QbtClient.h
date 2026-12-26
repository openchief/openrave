#pragma once

#include "DownloadBackend.h"

#include <QHash>
#include <QNetworkAccessManager>
#include <QTimer>
#include <QUrl>

class QNetworkReply;

// The user's own qBittorrent, over its Web API (v2), instead of the built-in client. Only torrents in its "openrave"
// category are listed and touched, so the rest of the user's torrents stay theirs. Polled every 2 s.
class QbtClient : public DownloadBackend
{
    Q_OBJECT

public:
    QbtClient(const QUrl &base, const QString &user, const QString &password, QObject *parent = nullptr);

    QVariantList items() const override { return m_items; }
    QString addMagnet(const QString &magnet) override;
    QString addTorrentFile(const QByteArray &data) override;
    void pause(const QString &id) override;
    void resume(const QString &id) override;
    void remove(const QString &id, bool deleteFiles) override;
    void apply(const DownloadsData::Options &options) override;

    static bool validBase(const QUrl &base) { return (base.scheme() == "http" || base.scheme() == "https") && !base.host().isEmpty(); }

private:
    QNetworkReply *post(const QString &path, const QList<std::pair<QString, QString>> &fields);
    void login();
    void poll();
    void readList(QNetworkReply *reply);
    void action(const QString &path, const QString &id, const QList<std::pair<QString, QString>> &more = {});
    QString addForm(const QString &magnet, const QByteArray &file);

    QNetworkAccessManager m_net;
    QUrl m_base;
    QString m_user, m_password;
    bool m_loggedIn = false, m_loggingIn = false, m_polling = false;
    bool m_refused = false; // the login was refused: no more tries with these settings
    bool m_stopStart = true; // Web API 2.11+ (qBittorrent 5) says stop/start; older ones pause/resume
    DownloadsData::Options m_options;
    QHash<QString, bool> m_sequential; // ours, by id: downloading in order (qBittorrent's seq_dl)
    QVariantList m_items;
    QList<std::pair<QString, QByteArray>> m_waiting; // adds made before the login: a magnet, or a .torrent's bytes
    QTimer m_poll;
};
