#pragma once

#include <QObject>
#include <QUrl>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

// Files on this computer linked to movies and series (build feature "available", idea.md §7b), in library.db: a
// title page plays them, Available lists them, and a room's members open their own copy of what the host plays.
class MediaLinks : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    Q_PROPERTY(int revision READ revision NOTIFY changed) // bind through it: MediaLinks.revision >= 0 ? MediaLinks.files(...) : []
    // Linked titles, newest first: [{ media_type, id, ...what the title page showed (FavoritesData::entry), missing }]
    Q_PROPERTY(QVariantList titles READ titles NOTIFY changed)

public:
    explicit MediaLinks(QObject *parent = nullptr);

    int revision() const { return m_revision; }
    QVariantList titles() const;
    // A title's files: [{ id, path, url, name, size, season, episode, missing }], by season, episode and name.
    Q_INVOKABLE QVariantList files(const QString &kind, int tmdbId) const;
    // Link one file. A series' episode is season/episode, or (both -1) read from the file name. "" when linked, else why not.
    Q_INVOKABLE QString link(const QString &kind, int tmdbId, const QUrl &file, const QVariantMap &info, int season = -1,
                             int episode = -1);
    // A series' folder: every video in it (and below) named with its episode. { linked, unmatched }
    Q_INVOKABLE QVariantMap linkFolder(int tmdbId, const QUrl &folder, const QVariantMap &info);
    Q_INVOKABLE void unlink(int fileId);
    // The episode last played of a series, to play again: { season, episode }, or {} if none yet.
    Q_INVOKABLE QVariantMap lastPlayed(int tmdbId) const;
    Q_INVOKABLE void played(int tmdbId, int season, int episode);
    // What a file is linked to, for the pause screen: linkOf(path) plus info, what was saved of the title; or {}.
    Q_INVOKABLE QVariantMap linkedTitle(const QString &path) const;

    // For rooms (SyncController): what a file is linked to { kind, id, season, episode, hash }, or {}; and our own
    // file with that title, episode, size and hash, or "".
    static QVariantMap linkOf(const QString &path);
    static QString match(const QString &kind, qint64 tmdbId, int season, int episode, qint64 size, const QString &hash);

signals:
    void changed();

private:
    bool addFile(const QString &kind, int tmdbId, const QString &path, int season, int episode);
    bool keepTitle(const QString &kind, int tmdbId, const QVariantMap &info);
    void bump();

    int m_revision = 0;
};
