#pragma once

#include <QObject>
#include <QtQml/qqmlregistration.h>

// What this build includes, chosen at build time: make build FEATURES="rooms web-video library ..." (Makefile,
// CMakeLists.txt). An off feature's code isn't in the app at all: CMakeLists.txt leaves out its C++ and QML files, and
// what's shared checks these (BuildFeatures in C++, the Features singleton in QML) where it reaches into one.
namespace BuildFeatures {
#ifdef OPENRAVE_ROOMS
constexpr bool Rooms = true;
#else
constexpr bool Rooms = false;
#endif
#ifdef OPENRAVE_WEB_VIDEO
constexpr bool WebVideo = true;
#else
constexpr bool WebVideo = false;
#endif
#ifdef OPENRAVE_CAST
constexpr bool Cast = true;
#else
constexpr bool Cast = false;
#endif
#ifdef OPENRAVE_LIBRARY
constexpr bool Library = true;
#else
constexpr bool Library = false;
#endif
#ifdef OPENRAVE_MOVIES
constexpr bool Movies = true;
#else
constexpr bool Movies = false;
#endif
#ifdef OPENRAVE_IPTV
constexpr bool Iptv = true;
#else
constexpr bool Iptv = false;
#endif
#ifdef OPENRAVE_AVAILABLE
constexpr bool Available = true;
#else
constexpr bool Available = false;
#endif
#ifdef OPENRAVE_REQUESTS
constexpr bool Requests = true;
#else
constexpr bool Requests = false;
#endif
#ifdef OPENRAVE_DOWNLOADS
constexpr bool Downloads = true;
#else
constexpr bool Downloads = false;
#endif
#ifdef OPENRAVE_VOA
constexpr bool Voa = true;
#else
constexpr bool Voa = false;
#endif
#ifdef OPENRAVE_EXTENSIONS
constexpr bool Extensions = true;
#else
constexpr bool Extensions = false;
#endif
#ifdef OPENRAVE_HOOKS
constexpr bool Hooks = true;
#else
constexpr bool Hooks = false;
#endif
} // namespace BuildFeatures

// The same to QML, as the Features singleton. The section flags are named like the library's section keys (Main.qml).
class Features : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    Q_PROPERTY(bool rooms READ rooms CONSTANT)
    Q_PROPERTY(bool webVideo READ webVideo CONSTANT)
    Q_PROPERTY(bool cast READ cast CONSTANT) // play on a TV: Cast and DLNA (src/cast/)
    Q_PROPERTY(bool library READ library CONSTANT)
    Q_PROPERTY(bool movies READ movies CONSTANT) // TMDB's Discover, Movies and Series, and title pages
    Q_PROPERTY(bool iptv READ iptv CONSTANT)
    Q_PROPERTY(bool available READ available CONSTANT)
    Q_PROPERTY(bool requests READ requests CONSTANT)
    Q_PROPERTY(bool downloads READ downloads CONSTANT) // the download client: torrents, built in (libtorrent) or the user's qBittorrent
    Q_PROPERTY(bool voa READ voa CONSTANT) // VOA: indexer search for movies and series, sent to the download client
    Q_PROPERTY(bool extensions READ extensions CONSTANT)
    Q_PROPERTY(bool hooks READ hooks CONSTANT) // Settings shows the "Allow hooks" switch

public:
    using QObject::QObject;
    bool rooms() const { return BuildFeatures::Rooms; }
    bool webVideo() const { return BuildFeatures::WebVideo; }
    bool cast() const { return BuildFeatures::Cast; }
    bool library() const { return BuildFeatures::Library; }
    bool movies() const { return BuildFeatures::Library && BuildFeatures::Movies; } // sections of the library
    bool iptv() const { return BuildFeatures::Library && BuildFeatures::Iptv; }
    bool available() const { return BuildFeatures::Library && BuildFeatures::Available; }
    bool requests() const { return BuildFeatures::Library && BuildFeatures::Requests; }
    bool downloads() const { return BuildFeatures::Library && BuildFeatures::Downloads; }
    bool voa() const { return BuildFeatures::Library && BuildFeatures::Movies && BuildFeatures::Downloads && BuildFeatures::Available && BuildFeatures::Voa; }
    bool extensions() const { return BuildFeatures::Extensions; }
    bool hooks() const { return BuildFeatures::Hooks; }
};
