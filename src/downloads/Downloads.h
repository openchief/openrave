#pragma once

#include <QObject>
#include <QPointer>
#include <QUrl>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

class DownloadBackend;

// The download client (build feature "downloads"): the built-in one (TorrentEngine, libtorrent) or the user's own
// qBittorrent (QbtClient), picked in Settings → Downloads. Its settings live in config.ini's [downloads].
class Downloads : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    Q_PROPERTY(QVariantList items READ items NOTIFY changed) // DownloadBackend::items
    Q_PROPERTY(QString client READ client NOTIFY settingsChanged) // "builtin" or "qbittorrent"
    Q_PROPERTY(QString folder READ folder NOTIFY settingsChanged) // where the built-in client saves
    Q_PROPERTY(double ratioLimit READ ratioLimit NOTIFY settingsChanged) // stop seeding here; 0 none
    Q_PROPERTY(int seedDays READ seedDays NOTIFY settingsChanged) // or after this many days of it; 0 none
    Q_PROPERTY(QString qbtUrl READ qbtUrl NOTIFY settingsChanged)
    Q_PROPERTY(QString qbtUser READ qbtUser NOTIFY settingsChanged)
    Q_PROPERTY(QString problem READ problem NOTIFY problemChanged) // why the client can't work; "" when it can

public:
    explicit Downloads(QObject *parent = nullptr);
    ~Downloads() override;

    QVariantList items() const;
    QString client() const { return m_client; }
    QString folder() const { return m_folder; }
    double ratioLimit() const { return m_ratioLimit; }
    int seedDays() const { return m_seedDays; }
    QString qbtUrl() const { return m_qbtUrl; }
    QString qbtUser() const { return m_qbtUser; }
    QString problem() const { return m_problem; }

    // A magnet link, or a .torrent file's path or file:// URL. "" when added, else why not.
    Q_INVOKABLE QString add(const QString &text);
    Q_INVOKABLE void pause(const QString &id);
    Q_INVOKABLE void resume(const QString &id);
    Q_INVOKABLE void remove(const QString &id, bool deleteFiles);
    Q_INVOKABLE void useBuiltin();
    Q_INVOKABLE void setFolder(const QUrl &folder);
    Q_INVOKABLE void setLimits(double ratio, int days);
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
    double m_ratioLimit = 1;
    int m_seedDays = 7;
};
