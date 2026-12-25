#pragma once

#include <QSqlDatabase>

// <home>/library.db (SQLite, idea.md §7b): favourites, and in builds with Available the files linked to titles.
namespace LibraryDb {
// Opened on first use, owner-only; not open (and every query fails) if SQLite isn't there or the file can't be made.
QSqlDatabase db();
}
