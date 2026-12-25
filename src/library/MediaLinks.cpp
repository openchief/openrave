#include "MediaLinks.h"
#include "FavoritesData.h"
#include "LibraryDb.h"
#include "MediaLinksData.h"

#include <QDateTime>
#include <QDirIterator>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSqlQuery>

namespace {

constexpr int MaxFolderFiles = 5000; // a folder scan stops here: a series, not a whole disk

// library.db with the tables for linking, made on first use.
QSqlDatabase db()
{
    QSqlDatabase d = LibraryDb::db();
    static bool made = false;
    if (!made && d.isOpen()) {
        QSqlQuery q(d);
        made = q.exec(QStringLiteral("CREATE TABLE IF NOT EXISTS titles (media_type TEXT NOT NULL CHECK (media_type IN ('movie', 'tv')),"
                                     " tmdb_id INTEGER NOT NULL, info TEXT NOT NULL, added INTEGER NOT NULL,"
                                     " last_season INTEGER, last_episode INTEGER, PRIMARY KEY (media_type, tmdb_id))"))
               && q.exec(QStringLiteral("CREATE TABLE IF NOT EXISTS files (id INTEGER PRIMARY KEY, media_type TEXT NOT NULL,"
                                        " tmdb_id INTEGER NOT NULL, season INTEGER, episode INTEGER, path TEXT NOT NULL UNIQUE,"
                                        " size INTEGER NOT NULL, hash TEXT NOT NULL, added INTEGER NOT NULL,"
                                        " FOREIGN KEY (media_type, tmdb_id) REFERENCES titles ON DELETE CASCADE)"));
    }
    return d;
}

QVariant numberOrNull(int n) { return n >= 0 ? QVariant(n) : QVariant(QMetaType::fromType<int>()); }

} // namespace

MediaLinks::MediaLinks(QObject *parent) : QObject(parent) {}

void MediaLinks::bump()
{
    ++m_revision;
    emit changed();
}

QVariantList MediaLinks::titles() const
{
    QVariantList out;
    QSqlQuery q(db());
    if (!q.exec(QStringLiteral("SELECT media_type, tmdb_id, info FROM titles ORDER BY added DESC")))
        return out;
    while (q.next()) {
        const QString kind = q.value(0).toString();
        const int id = q.value(1).toInt();
        QVariantMap t = QJsonDocument::fromJson(q.value(2).toByteArray()).object().toVariantMap();
        t = FavoritesData::entry(kind, QString::number(id), t, t.value(QStringLiteral("added")).toLongLong()); // checked again
        const QVariantList f = files(kind, id);
        if (t.isEmpty() || f.isEmpty())
            continue;
        t.insert(QStringLiteral("media_type"), kind);
        t.insert(QStringLiteral("id"), id);
        t.insert(QStringLiteral("missing"), std::all_of(f.begin(), f.end(), [](const QVariant &v) {
                     return v.toMap().value(QStringLiteral("missing")).toBool();
                 }));
        out << t;
    }
    return out;
}

QVariantList MediaLinks::files(const QString &kind, int tmdbId) const
{
    QVariantList out;
    QSqlQuery q(db());
    q.prepare(QStringLiteral("SELECT id, path, size, season, episode FROM files WHERE media_type = ? AND tmdb_id = ?"
                             " ORDER BY season, episode, path"));
    q.addBindValue(kind);
    q.addBindValue(tmdbId);
    if (!q.exec())
        return out;
    while (q.next()) {
        const QString path = q.value(1).toString();
        out << QVariantMap{{"id", q.value(0).toInt()},
                           {"path", path},
                           {"url", QUrl::fromLocalFile(path)},
                           {"name", QFileInfo(path).fileName()},
                           {"size", q.value(2).toLongLong()},
                           {"season", q.value(3).isNull() ? -1 : q.value(3).toInt()},
                           {"episode", q.value(4).isNull() ? -1 : q.value(4).toInt()},
                           {"missing", !QFileInfo(path).isFile()}}; // checked as it's shown (idea.md §7b)
    }
    return out;
}

bool MediaLinks::keepTitle(const QString &kind, int tmdbId, const QVariantMap &info)
{
    const QVariantMap e = FavoritesData::entry(kind, QString::number(tmdbId), info, QDateTime::currentMSecsSinceEpoch());
    if (e.isEmpty())
        return false;
    QSqlQuery q(db()); // a new title, or what its page shows now; its last episode stays
    q.prepare(QStringLiteral("INSERT INTO titles (media_type, tmdb_id, info, added) VALUES (?, ?, ?, ?)"
                             " ON CONFLICT (media_type, tmdb_id) DO UPDATE SET info = excluded.info"));
    q.addBindValue(kind);
    q.addBindValue(tmdbId);
    q.addBindValue(QString::fromUtf8(QJsonDocument(QJsonObject::fromVariantMap(e)).toJson(QJsonDocument::Compact)));
    q.addBindValue(e.value(QStringLiteral("added")));
    return q.exec();
}

bool MediaLinks::addFile(const QString &kind, int tmdbId, const QString &path, int season, int episode)
{
    qint64 size = 0;
    const QString hash = MediaLinksData::fileHash(path, &size);
    if (hash.isEmpty())
        return false;
    QSqlQuery q(db()); // the same file linked again: moved to this title and episode
    q.prepare(QStringLiteral("INSERT OR REPLACE INTO files (media_type, tmdb_id, season, episode, path, size, hash, added)"
                             " VALUES (?, ?, ?, ?, ?, ?, ?, ?)"));
    q.addBindValue(kind);
    q.addBindValue(tmdbId);
    q.addBindValue(numberOrNull(season));
    q.addBindValue(numberOrNull(episode));
    q.addBindValue(path);
    q.addBindValue(size);
    q.addBindValue(hash);
    q.addBindValue(QDateTime::currentMSecsSinceEpoch());
    return q.exec();
}

QString MediaLinks::link(const QString &kind, int tmdbId, const QUrl &file, const QVariantMap &info, int season, int episode)
{
    const QFileInfo f(file.toLocalFile());
    if (!MediaLinksData::validKind(kind) || !MediaLinksData::validId(tmdbId))
        return tr("This title can't be linked.");
    if (!f.isFile())
        return tr("That isn't a file on this computer.");
    if (kind == QLatin1String("movie"))
        season = episode = -1;
    else if (season < 0 || episode < 0)
        std::tie(season, episode) = MediaLinksData::episodeOf(f.fileName());
    if (kind == QLatin1String("tv") && !(MediaLinksData::validNumber(season) && MediaLinksData::validNumber(episode)))
        return tr("Couldn't tell the episode from \"%1\". Link it from its episode instead.").arg(f.fileName());
    if (!db().isOpen())
        return tr("Couldn't open the library.");
    db().transaction();
    const bool ok = keepTitle(kind, tmdbId, info) && addFile(kind, tmdbId, f.canonicalFilePath(), season, episode);
    ok ? db().commit() : db().rollback();
    bump();
    return ok ? QString() : tr("Couldn't read \"%1\".").arg(f.fileName());
}

QVariantMap MediaLinks::linkFolder(int tmdbId, const QUrl &folder, const QVariantMap &info)
{
    int linked = 0, unmatched = 0, seen = 0;
    if (MediaLinksData::validId(tmdbId) && db().isOpen()) {
        db().transaction();
        if (keepTitle(QStringLiteral("tv"), tmdbId, info)) {
            QDirIterator it(folder.toLocalFile(), QDir::Files, QDirIterator::Subdirectories);
            while (it.hasNext() && ++seen <= MaxFolderFiles) {
                const QFileInfo f(it.next());
                if (!MediaLinksData::isVideo(f.fileName()))
                    continue;
                const auto [season, episode] = MediaLinksData::episodeOf(f.fileName());
                const bool named = MediaLinksData::validNumber(season) && MediaLinksData::validNumber(episode);
                if (named && addFile(QStringLiteral("tv"), tmdbId, f.canonicalFilePath(), season, episode))
                    ++linked;
                else
                    ++unmatched;
            }
        }
        if (linked > 0)
            db().commit();
        else
            db().rollback(); // nothing found: no empty title left behind
        bump();
    }
    return {{"linked", linked}, {"unmatched", unmatched}};
}

void MediaLinks::unlink(int fileId)
{
    QSqlQuery q(db());
    q.prepare(QStringLiteral("DELETE FROM files WHERE id = ?"));
    q.addBindValue(fileId);
    q.exec();
    q.exec(QStringLiteral("DELETE FROM titles WHERE NOT EXISTS (SELECT 1 FROM files"
                          " WHERE files.media_type = titles.media_type AND files.tmdb_id = titles.tmdb_id)"));
    bump();
}

QVariantMap MediaLinks::lastPlayed(int tmdbId) const
{
    QSqlQuery q(db());
    q.prepare(QStringLiteral("SELECT last_season, last_episode FROM titles WHERE media_type = 'tv' AND tmdb_id = ?"
                             " AND last_season IS NOT NULL"));
    q.addBindValue(tmdbId);
    if (!q.exec() || !q.next())
        return {};
    return {{"season", q.value(0).toInt()}, {"episode", q.value(1).toInt()}};
}

void MediaLinks::played(int tmdbId, int season, int episode)
{
    QSqlQuery q(db());
    q.prepare(QStringLiteral("UPDATE titles SET last_season = ?, last_episode = ? WHERE media_type = 'tv' AND tmdb_id = ?"));
    q.addBindValue(season);
    q.addBindValue(episode);
    q.addBindValue(tmdbId);
    if (q.exec() && q.numRowsAffected() > 0)
        bump();
}

QVariantMap MediaLinks::linkedTitle(const QString &path) const
{
    QVariantMap link = linkOf(path);
    if (link.isEmpty())
        return {};
    QSqlQuery q(db());
    q.prepare(QStringLiteral("SELECT info FROM titles WHERE media_type = ? AND tmdb_id = ?"));
    q.addBindValue(link.value(QStringLiteral("kind")));
    q.addBindValue(link.value(QStringLiteral("id")));
    if (q.exec() && q.next()) { // checked again, as titles() does
        const QString kind = link.value(QStringLiteral("kind")).toString(), id = link.value(QStringLiteral("id")).toString();
        const QVariantMap saved = QJsonDocument::fromJson(q.value(0).toByteArray()).object().toVariantMap();
        link.insert(QStringLiteral("info"), FavoritesData::entry(kind, id, saved, saved.value(QStringLiteral("added")).toLongLong()));
    }
    return link;
}

QVariantMap MediaLinks::linkOf(const QString &path)
{
    QSqlQuery q(db());
    q.prepare(QStringLiteral("SELECT media_type, tmdb_id, season, episode, hash FROM files WHERE path = ?"));
    q.addBindValue(QFileInfo(path).canonicalFilePath());
    if (path.isEmpty() || !q.exec() || !q.next())
        return {};
    return {{"kind", q.value(0).toString()},
            {"id", q.value(1).toLongLong()},
            {"season", q.value(2).isNull() ? -1 : q.value(2).toInt()},
            {"episode", q.value(3).isNull() ? -1 : q.value(3).toInt()},
            {"hash", q.value(4).toString()}};
}

QString MediaLinks::match(const QString &kind, qint64 tmdbId, int season, int episode, qint64 size, const QString &hash)
{
    QSqlQuery q(db());
    q.prepare(QStringLiteral("SELECT path FROM files WHERE media_type = ? AND tmdb_id = ? AND season IS ? AND episode IS ?"
                             " AND size = ? AND hash = ?"));
    q.addBindValue(kind);
    q.addBindValue(tmdbId);
    q.addBindValue(numberOrNull(season));
    q.addBindValue(numberOrNull(episode));
    q.addBindValue(size);
    q.addBindValue(hash);
    if (!q.exec())
        return {};
    while (q.next()) // the first copy still on disk
        if (const QString path = q.value(0).toString(); QFileInfo(path).isFile())
            return path;
    return {};
}
