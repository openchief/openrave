cmake_minimum_required(VERSION 3.21)
project(openrave VERSION 0.0.1 LANGUAGES CXX)

# A plain `cmake -S . -B build` builds optimised; `make test` asks for Debug.
get_property(multi_config GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
if(NOT multi_config AND NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Debug, Release, RelWithDebInfo or MinSizeRel" FORCE)
endif()

# Installing on Linux: distro Qt's plugins carry no RPATH, and CMake can only change one, not add it; patchelf can.
# Qt reads this when it's found, so it's set first.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(QT_DEPLOY_USE_PATCHELF ON)
endif()
find_package(Qt6 6.8 REQUIRED COMPONENTS Quick Svg OpenGL Network)

# libmpv plays the video inside the window (MpvPlayer). macOS: brew install mpv; Debian/Ubuntu: libmpv-dev.
find_path(MPV_INCLUDE_DIR mpv/render_gl.h REQUIRED)
find_library(MPV_LIBRARY NAMES mpv libmpv REQUIRED)
# FFmpeg's libraries, the ones libmpv is built on: a stopped recording is cut to start at a keyframe (RecordingTrim).
# macOS: comes with mpv; Debian/Ubuntu: libavformat-dev.
find_path(AVFORMAT_INCLUDE_DIR libavformat/avformat.h REQUIRED)
find_library(AVFORMAT_LIBRARY NAMES avformat REQUIRED)
find_library(AVCODEC_LIBRARY NAMES avcodec REQUIRED)
find_library(AVUTIL_LIBRARY NAMES avutil REQUIRED)
set(AV_LIBRARIES ${AVFORMAT_LIBRARY} ${AVCODEC_LIBRARY} ${AVUTIL_LIBRARY})
qt_standard_project_setup(REQUIRES 6.8)

# Build features (Features.h), off unless asked for: make build FEATURES="rooms web-video ...", or -D... here.
# Rooms (p2p/) and web videos (resolver/) are separate Bare packages: a build ships only its features' folders,
# and the Bare runtime once, in bare/; with both off, none of them go into the app.
option(OPENRAVE_ROOMS "Rooms: watch together, peer to peer (ships the Bare runtime and the room core)" OFF)
option(OPENRAVE_WEB_VIDEO "Web videos: video links and trailers (ships the Bare runtime and the resolver)" OFF)
option(OPENRAVE_CAST "Cast: play on a TV (Cast and DLNA) over the home network" OFF)
option(OPENRAVE_LIBRARY "The library: a browsing screen with search and Favourites, for the sections below; off, the app opens to the player" OFF)
option(OPENRAVE_MOVIES "The library's movies and series from TMDB: Discover, Movies, Series and title pages" OFF)
option(OPENRAVE_IPTV "The library's IPTV section" OFF)
option(OPENRAVE_AVAILABLE "The library's Available section" OFF)
option(OPENRAVE_REQUESTS "The library's Requests section" OFF)
option(OPENRAVE_DOWNLOADS "The library's download client: torrents, built in (libtorrent) or through the user's qBittorrent" OFF)
option(OPENRAVE_VOA "VOA: movies and series from the user's own indexers (Prowlarr), searched and sent to the download client" OFF)
option(OPENRAVE_EXTENSIONS "Extensions from <OpenRave home>/extensions, each turned on in Settings: mpv scripts and video sources (ships the Bare runtime)" OFF)
# Testing and automation only (src/app/DevHooks.h): a local socket and environment variables that drive the app, and
# Bare code taken from the environment. Off unless asked for, so no other build runs what the environment points at.
option(OPENRAVE_HOOKS "Hooks: control the app from tests and agents (a local socket with a token, OPENRAVE_* variables)" OFF)
set(OPENRAVE_FEATURES ROOMS WEB_VIDEO CAST LIBRARY MOVIES IPTV AVAILABLE REQUESTS DOWNLOADS VOA EXTENSIONS HOOKS)
foreach(section IN ITEMS MOVIES IPTV AVAILABLE REQUESTS DOWNLOADS) # each a section of the library
    if(OPENRAVE_${section} AND NOT OPENRAVE_LIBRARY)
        message(FATAL_ERROR "OPENRAVE_${section} is a section of the library: turn on OPENRAVE_LIBRARY too")
    endif()
endforeach()

if(OPENRAVE_VOA AND NOT (OPENRAVE_MOVIES AND OPENRAVE_DOWNLOADS AND OPENRAVE_AVAILABLE))
    message(FATAL_ERROR "OPENRAVE_VOA works on TMDB's titles, hands releases to the download client and links what it imports to titles: turn on OPENRAVE_MOVIES, OPENRAVE_DOWNLOADS and OPENRAVE_AVAILABLE too")
endif()

# src/ is grouped by area; headers include each other by name, so every area is on the include path.
set(OPENRAVE_SRC_DIRS src/app src/player src/room src/library src/extensions src/cast src/downloads src/voa)

qt_add_executable(openrave src/app/main.cpp)

set_source_files_properties(src/qml/Theme.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)

# Each feature brings its own C++, QML and icons; one that's off has none of them in the app (Features.h).
set(app_qml src/qml/Main.qml src/qml/Theme.qml src/qml/settings/SettingsPage.qml
    src/qml/player/PlayerView.qml src/qml/player/OpenVideoForm.qml
    src/qml/components/IconButton.qml src/qml/components/FlatButton.qml src/qml/components/UnderlineField.qml
    src/qml/components/ThemedDialog.qml src/qml/components/BarButton.qml src/qml/components/SeekBar.qml
    src/qml/components/VolumeBar.qml src/qml/components/LoadingLogo.qml src/qml/components/SettingSwitch.qml)
set(app_sources src/app/Features.h src/app/AppHome.h src/app/BareRuntime.h src/app/CacheTrim.h src/player/VideoLink.h
    src/player/MpvPlayer.h src/player/MpvPlayer.cpp src/player/PlayerControl.h src/player/PlayerControl.cpp
    src/player/RecordingTrim.h src/player/RecordingTrim.cpp)
set(app_icons door gear check record record-fill play pause folder-open arrow-counter-clockwise rewind fast-forward
    frame-corners crop subtitles translate speaker-high speaker-x corners-out corners-in x caret-right caret-up
    chat-circle-text star star-fill magnifying-glass monitor-play warehouse list-plus arrows-down-up dots-three-vertical)
set(app_images src/assets/images/logo.svg)
if(OPENRAVE_ROOMS)
    list(APPEND app_qml src/qml/room/RoomDock.qml src/qml/room/RoomPanel.qml)
    list(APPEND app_sources src/room/P2PBridge.h src/room/P2PBridge.cpp src/room/SyncController.h
        src/room/SyncController.cpp src/room/Drift.h src/room/NodeKey.h src/room/PeerName.h)
    list(APPEND app_icons copy user-switch user-circle-minus)
endif()
if(OPENRAVE_CAST)
    list(APPEND app_qml src/qml/cast/CastMenu.qml src/qml/cast/CastCard.qml)
    list(APPEND app_icons screencast television-simple)
    list(APPEND app_sources src/cast/MdnsData.h src/cast/CastDevices.h src/cast/CastDevices.cpp src/cast/CastSession.h
        src/cast/CastSession.cpp src/cast/CastV2Data.h src/cast/CastV2Client.h src/cast/CastV2Client.cpp
        src/cast/MediaServer.h src/cast/MediaServer.cpp src/cast/CastFormats.h src/cast/CastPipeline.h
        src/cast/CastPipeline.cpp src/cast/CastTarget.h src/cast/DlnaData.h src/cast/DlnaClient.h src/cast/DlnaClient.cpp)
    # Converting for the TV: FFmpeg's resampler and scaler, beside the libraries the player links already.
    find_library(SWRESAMPLE_LIBRARY NAMES swresample REQUIRED)
    find_library(SWSCALE_LIBRARY NAMES swscale REQUIRED)
    set(CAST_LIBRARIES ${SWRESAMPLE_LIBRARY} ${SWSCALE_LIBRARY})
endif()
if(OPENRAVE_LIBRARY)
    list(APPEND app_qml src/qml/library/LibraryView.qml src/qml/library/LibraryHeader.qml
        src/qml/library/FavoritesPage.qml src/qml/library/HeroCarousel.qml src/qml/library/MediaRow.qml
        src/qml/library/MediaCard.qml src/qml/components/RoundImage.qml src/qml/components/NavArrow.qml
        src/qml/components/EmptyState.qml src/qml/player/PauseScreen.qml)
    list(APPEND app_sources src/library/ArtworkProvider.h src/library/ArtworkProvider.cpp src/library/PublicHost.h
        src/library/FavoritesData.h src/library/Favorites.h src/library/Favorites.cpp src/library/LibraryDb.h
        src/library/LibraryDb.cpp)
    find_package(Qt6 REQUIRED COMPONENTS Sql) # library.db; its SQLite driver ships with Qt
    list(APPEND app_icons arrow-left caret-left info trend-up)
endif()
if(OPENRAVE_MOVIES)
    list(APPEND app_qml src/qml/library/MoviesPages.qml src/qml/library/BrowsePage.qml src/qml/library/TitlePage.qml
        src/qml/library/SearchPage.qml src/qml/library/TmdbAttribution.qml src/qml/player/TrailerPlayer.qml)
    list(APPEND app_sources src/library/TmdbClient.h src/library/TmdbClient.cpp)
    list(APPEND app_images src/assets/images/tmdb-logo.svg)
endif()
if(OPENRAVE_IPTV)
    list(APPEND app_qml src/qml/iptv/IptvPages.qml src/qml/iptv/IptvScreen.qml src/qml/iptv/ChannelTile.qml
        src/qml/iptv/StreamPicker.qml)
    list(APPEND app_sources src/library/IptvData.h src/library/IptvClient.h src/library/IptvClient.cpp)
endif()
if(OPENRAVE_AVAILABLE)
    list(APPEND app_qml src/qml/library/AvailablePage.qml src/qml/library/LinkMenu.qml)
    list(APPEND app_sources src/library/Recordings.h src/library/Recordings.cpp src/library/MediaLinksData.h
        src/library/MediaLinks.h src/library/MediaLinks.cpp)
    list(APPEND app_icons trash film-strip link-simple)
endif()
if(OPENRAVE_DOWNLOADS)
    list(APPEND app_qml src/qml/downloads/DownloadsPage.qml src/qml/downloads/DownloadsSettings.qml)
    list(APPEND app_sources src/downloads/DownloadsData.h src/downloads/DownloadLog.h src/downloads/DownloadBackend.h src/downloads/TorrentEngine.h
        src/downloads/TorrentEngine.cpp src/downloads/QbtClient.h src/downloads/QbtClient.cpp src/downloads/Downloads.h
        src/downloads/Downloads.cpp)
    list(APPEND app_icons trash)
    # The built-in torrent client. macOS: brew install libtorrent-rasterbar; Debian/Ubuntu: libtorrent-rasterbar-dev.
    find_package(LibtorrentRasterbar REQUIRED)
    # Its target turns on TORRENT_USE_ASSERTS for our Debug builds, but packaged libtorrent is a release build, and the
    # asserts change its structs' layout: a crash in the first alert. Match the library, not our build type.
    get_target_property(libtorrent_defs LibtorrentRasterbar::torrent-rasterbar INTERFACE_COMPILE_DEFINITIONS)
    list(FILTER libtorrent_defs EXCLUDE REGEX "TORRENT_USE_ASSERTS")
    set_target_properties(LibtorrentRasterbar::torrent-rasterbar PROPERTIES INTERFACE_COMPILE_DEFINITIONS "${libtorrent_defs}")
endif()
if(OPENRAVE_VOA)
    list(APPEND app_qml src/qml/voa/VoaPage.qml src/qml/voa/VoaSettings.qml src/qml/voa/ReleaseList.qml src/qml/voa/VoaProfilesEditor.qml)
    list(APPEND app_sources src/voa/ReleaseParser.h src/voa/TorznabData.h src/voa/VoaImport.h src/voa/VoaProfiles.h src/voa/VoaAuto.h src/voa/VoaAuto.cpp src/voa/Indexers.h src/voa/Indexers.cpp)
    list(APPEND app_icons magnifying-glass film-strip television-simple)
endif()
if(OPENRAVE_EXTENSIONS)
    list(APPEND app_qml src/qml/extensions/ExtensionLoader.qml)
    list(APPEND app_sources src/extensions/ExtensionManifest.h src/extensions/Extensions.h src/extensions/Extensions.cpp)
endif()
if(OPENRAVE_HOOKS)
    list(APPEND app_sources src/app/DevHooks.h)
endif()
list(REMOVE_DUPLICATES app_icons) # two features can share one
list(TRANSFORM app_icons PREPEND src/assets/icons/)
list(TRANSFORM app_icons APPEND .svg)

qt_add_qml_module(openrave
    URI OpenRave
    QML_FILES ${app_qml}
    SOURCES ${app_sources}
    RESOURCES ${app_icons} ${app_images}
)

# Be Vietnam Pro (SIL OFL 1.1), the UI font; registered at startup in main.cpp.
qt_add_resources(openrave fonts
    PREFIX /
    FILES src/assets/fonts/BeVietnamPro-Regular.ttf src/assets/fonts/BeVietnamPro-SemiBold.ttf
)

# App icon: the window icon on every platform (main.cpp), and openrave.icns in the macOS bundle.
# The .icns is made from app-icon.svg on macOS: qlmanage -t -s 1024 app-icon.svg, sips to 16-1024 px, iconutil -c icns.
qt_add_resources(openrave appicon
    PREFIX /
    FILES src/assets/app-icon/app-icon.svg
)
set(OPENRAVE_ICNS ${CMAKE_CURRENT_SOURCE_DIR}/src/assets/app-icon/openrave.icns)
set_source_files_properties(${OPENRAVE_ICNS} PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
target_sources(openrave PRIVATE ${OPENRAVE_ICNS})

set_target_properties(openrave PROPERTIES
    MACOSX_BUNDLE TRUE
    MACOSX_BUNDLE_ICON_FILE openrave.icns
    MACOSX_BUNDLE_INFO_PLIST ${CMAKE_SOURCE_DIR}/src/app/Info.plist.in
    WIN32_EXECUTABLE TRUE
)

# Svg: the QML icons are SVG; linking it also makes the deploy tools ship the SVG image plugin.
target_link_libraries(openrave PRIVATE Qt6::Quick Qt6::Svg Qt6::OpenGL Qt6::Network ${MPV_LIBRARY} ${AV_LIBRARIES})
if(OPENRAVE_LIBRARY)
    target_link_libraries(openrave PRIVATE Qt6::Sql)
endif()
if(OPENRAVE_CAST)
    target_link_libraries(openrave PRIVATE ${CAST_LIBRARIES})
endif()
if(OPENRAVE_DOWNLOADS)
    target_link_libraries(openrave PRIVATE LibtorrentRasterbar::torrent-rasterbar)
endif()
target_include_directories(openrave PRIVATE ${MPV_INCLUDE_DIR} ${AVFORMAT_INCLUDE_DIR})

# The generated QML type registration includes P2PBridge.h by name.
target_include_directories(openrave PRIVATE ${OPENRAVE_SRC_DIRS})

# Run p2p/ and resolver/ from the source tree when the app has no copy of its own (BareRuntime.h), so a build works
# without `cmake --install`. On for Debug builds; a build meant to be handed on keeps it off and installs.
if(CMAKE_BUILD_TYPE STREQUAL "Debug")
    set(run_from_source_default ON)
else()
    set(run_from_source_default OFF)
endif()
option(OPENRAVE_RUN_FROM_SOURCE "Run the Bare packages from the source tree when the app has none (development)" ${run_from_source_default})
if(OPENRAVE_RUN_FROM_SOURCE)
    target_compile_definitions(openrave PRIVATE OPENRAVE_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
endif()

# Warnings, and the compilers' cheap guards against memory bugs being exploited.
if(MSVC)
    target_compile_options(openrave PRIVATE /W3 /guard:cf)
    target_link_options(openrave PRIVATE /guard:cf)
else()
    target_compile_options(openrave PRIVATE -Wall -Wextra -fstack-protector-strong)
    target_compile_definitions(openrave PRIVATE $<$<NOT:$<CONFIG:Debug>>:_FORTIFY_SOURCE=2> _GLIBCXX_ASSERTIONS)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        target_link_options(openrave PRIVATE -Wl,-z,relro,-z,now)
    endif()
endif()
foreach(feature IN LISTS OPENRAVE_FEATURES)
    if(OPENRAVE_${feature})
        target_compile_definitions(openrave PRIVATE OPENRAVE_${feature})
        list(APPEND features_on ${feature})
    endif()
endforeach()
message(STATUS "OpenRave features: ${features_on}") # empty: none

# macOS asks before an app looks around the local network, and only if its Info.plist says why and which services.
if(OPENRAVE_CAST)
    set(OPENRAVE_PLIST_EXTRA "	<key>NSLocalNetworkUsageDescription</key>
	<string>OpenRave looks for TVs on your network to play videos on them.</string>
	<key>NSBonjourServices</key>
	<array><string>_googlecast._tcp</string></array>")
endif()

# `make build`: tune our own code for this machine's CPU and optimise across files (LTO). The result may not start on
# an older CPU of the same kind, so it's off for plain builds. (Qt, libmpv and ffmpeg come prebuilt as they are.)
option(OPENRAVE_NATIVE "Optimise for the CPU this is built on (not portable to other machines)" OFF)
if(OPENRAVE_NATIVE)
    include(CheckCXXCompilerFlag)
    if(CMAKE_SYSTEM_PROCESSOR MATCHES "arm|aarch64")
        set(native_flag -mcpu=native) # ARM's spelling (Apple Silicon); -march there means something narrower
    else()
        set(native_flag -march=native)
    endif()
    check_cxx_compiler_flag(${native_flag} have_native_flag) # MSVC has no such flag: it gets /O2 and LTO only
    if(have_native_flag)
        target_compile_options(openrave PRIVATE ${native_flag})
    endif()
    include(CheckIPOSupported)
    check_ipo_supported(RESULT have_ipo OUTPUT ipo_error)
    if(have_ipo)
        set_property(TARGET openrave PROPERTY INTERPROCEDURAL_OPTIMIZATION TRUE)
    else()
        message(STATUS "Link-time optimisation not available: ${ipo_error}")
    endif()
endif()

# `cmake --install` produces a self-contained app with Qt bundled on Windows/Linux.
# macOS: the Makefile runs macdeployqt directly, because this script copies Homebrew
# Qt's symlinked QML files as broken links. Android packages through androiddeployqt.
include(GNUInstallDirs)
install(TARGETS openrave
    BUNDLE  DESTINATION .
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)
# Ship the Bare packages of this build's features, each with its node_modules: p2p/ for rooms, resolver/ for web
# videos (P2PBridge and MpvPlayer look there first). Only this platform's native prebuilds go in, and no test files.
# The Bare runtime both need goes in once, in bare/, so it's left out of the packages themselves.
if(NOT ANDROID AND (OPENRAVE_ROOMS OR OPENRAVE_WEB_VIDEO OR OPENRAVE_EXTENSIONS))
    if(APPLE)
        set(BARE_HOME openrave.app/Contents/Resources)
        set(BARE_FOREIGN android-* ios-* linux-* win32-*)
    elseif(WIN32)
        set(BARE_HOME ${CMAKE_INSTALL_BINDIR})
        set(BARE_FOREIGN android-* ios-* linux-* darwin-*)
    else()
        set(BARE_HOME ${CMAKE_INSTALL_BINDIR})
        set(BARE_FOREIGN android-* ios-* darwin-* win32-*)
    endif()
    set(BARE_EXCLUDES PATTERN test.js EXCLUDE PATTERN package-lock.json EXCLUDE PATTERN bare-subprocess EXCLUDE
        PATTERN bare-runtime-* EXCLUDE PATTERN .bin EXCLUDE) # .bin: CLI links into dev packages left out, dangling
    foreach(platform IN LISTS BARE_FOREIGN)
        list(APPEND BARE_EXCLUDES PATTERN ${platform} EXCLUDE)
    endforeach()
    # And what only development needs (the test runner and its helpers): npm marks those "dev" in the lock file.
    foreach(package IN ITEMS p2p resolver)
        if(EXISTS ${CMAKE_SOURCE_DIR}/${package}/package-lock.json)
            file(READ ${CMAKE_SOURCE_DIR}/${package}/package-lock.json lock)
            string(JSON count LENGTH "${lock}" packages)
            math(EXPR last "${count} - 1")
            foreach(i RANGE ${last})
                string(JSON path MEMBER "${lock}" packages ${i})
                string(JSON dev ERROR_VARIABLE no_dev GET "${lock}" packages "${path}" dev)
                if(dev STREQUAL "ON" AND NOT path STREQUAL "")
                    string(REGEX REPLACE "([][+.*()^$?|\\])" "\\\\\\1" escaped "${package}/${path}")
                    list(APPEND BARE_EXCLUDES REGEX "/${escaped}$" EXCLUDE)
                endif()
            endforeach()
        endif()
    endforeach()
    set(bare_packages)
    if(OPENRAVE_ROOMS)
        list(APPEND bare_packages p2p)
    endif()
    if(OPENRAVE_WEB_VIDEO)
        list(APPEND bare_packages resolver)
    endif()
    foreach(package IN LISTS bare_packages)
        install(DIRECTORY ${package}/ DESTINATION ${BARE_HOME}/${package} USE_SOURCE_PERMISSIONS ${BARE_EXCLUDES})
    endforeach()
    # npm installs only this platform's runtime, the same in both packages: take it from whichever is installed (a
    # build with only extensions still needs one of them installed, for extensions' sources).
    file(GLOB bare_runtime LIST_DIRECTORIES true ${CMAKE_SOURCE_DIR}/p2p/node_modules/bare-runtime-*
        ${CMAKE_SOURCE_DIR}/resolver/node_modules/bare-runtime-*)
    if(bare_runtime)
        list(GET bare_runtime 0 bare_runtime)
        install(DIRECTORY ${bare_runtime} DESTINATION ${BARE_HOME}/bare USE_SOURCE_PERMISSIONS)
    else()
        message(WARNING "No Bare runtime: run npm ci --prefix p2p (or resolver) before installing")
    endif()
endif()

# Cross builds deploy Qt themselves: its tool for Windows (windeployqt) runs only on Windows (packaging/windows/).
option(OPENRAVE_BUNDLE_QT "Copy Qt into the install (off where the system provides it, as in the Flatpak)" ON)
if(NOT ANDROID AND NOT APPLE AND NOT CMAKE_CROSSCOMPILING AND OPENRAVE_BUNDLE_QT)
    qt_generate_deploy_qml_app_script(
        TARGET openrave
        OUTPUT_SCRIPT deploy_script
        NO_UNSUPPORTED_PLATFORM_ERROR
    )
    install(SCRIPT ${deploy_script})
endif()

# Unit tests: `ctest --test-dir build` (desktop only; on Android/iOS a test executable would become an app package)
if(NOT ANDROID AND NOT IOS)
    enable_testing()
    qt_add_executable(peername_test tests/peername_test.cpp)
    set_target_properties(peername_test PROPERTIES MACOSX_BUNDLE FALSE WIN32_EXECUTABLE FALSE)
    target_include_directories(peername_test PRIVATE ${OPENRAVE_SRC_DIRS})
    target_link_libraries(peername_test PRIVATE Qt6::Core)
    add_test(NAME peername COMMAND peername_test)

    qt_add_executable(nodekey_test tests/nodekey_test.cpp)
    set_target_properties(nodekey_test PROPERTIES MACOSX_BUNDLE FALSE WIN32_EXECUTABLE FALSE)
    target_include_directories(nodekey_test PRIVATE ${OPENRAVE_SRC_DIRS})
    target_link_libraries(nodekey_test PRIVATE Qt6::Core)
    add_test(NAME nodekey COMMAND nodekey_test)

    qt_add_executable(drift_test tests/drift_test.cpp)
    set_target_properties(drift_test PROPERTIES MACOSX_BUNDLE FALSE WIN32_EXECUTABLE FALSE)
    target_include_directories(drift_test PRIVATE ${OPENRAVE_SRC_DIRS})
    target_link_libraries(drift_test PRIVATE Qt6::Core)
    add_test(NAME drift COMMAND drift_test)

    qt_add_executable(videolink_test tests/videolink_test.cpp)
    set_target_properties(videolink_test PROPERTIES MACOSX_BUNDLE FALSE WIN32_EXECUTABLE FALSE)
    target_include_directories(videolink_test PRIVATE ${OPENRAVE_SRC_DIRS})
    target_link_libraries(videolink_test PRIVATE Qt6::Core)
    add_test(NAME videolink COMMAND videolink_test)

    qt_add_executable(iptv_test tests/iptv_test.cpp)
    set_target_properties(iptv_test PROPERTIES MACOSX_BUNDLE FALSE WIN32_EXECUTABLE FALSE)
    target_include_directories(iptv_test PRIVATE ${OPENRAVE_SRC_DIRS})
    target_link_libraries(iptv_test PRIVATE Qt6::Gui Qt6::Network) # tileColor reads logos (QImage); PublicHost.h
    add_test(NAME iptv COMMAND iptv_test)

    qt_add_executable(favorites_test tests/favorites_test.cpp)
    set_target_properties(favorites_test PROPERTIES MACOSX_BUNDLE FALSE WIN32_EXECUTABLE FALSE)
    target_include_directories(favorites_test PRIVATE ${OPENRAVE_SRC_DIRS})
    target_link_libraries(favorites_test PRIVATE Qt6::Core)
    add_test(NAME favorites COMMAND favorites_test)

    qt_add_executable(medialinks_test tests/medialinks_test.cpp)
    set_target_properties(medialinks_test PROPERTIES MACOSX_BUNDLE FALSE WIN32_EXECUTABLE FALSE)
    target_include_directories(medialinks_test PRIVATE ${OPENRAVE_SRC_DIRS})
    target_link_libraries(medialinks_test PRIVATE Qt6::Core)
    add_test(NAME medialinks COMMAND medialinks_test)

    if(OPENRAVE_CAST)
        qt_add_executable(cast_test tests/cast_test.cpp)
        set_target_properties(cast_test PROPERTIES MACOSX_BUNDLE FALSE WIN32_EXECUTABLE FALSE)
        target_include_directories(cast_test PRIVATE ${OPENRAVE_SRC_DIRS})
        target_link_libraries(cast_test PRIVATE Qt6::Core Qt6::Network) # QHostAddress
        add_test(NAME cast COMMAND cast_test)
    endif()

    qt_add_executable(downloads_test tests/downloads_test.cpp)
    set_target_properties(downloads_test PROPERTIES MACOSX_BUNDLE FALSE WIN32_EXECUTABLE FALSE)
    target_include_directories(downloads_test PRIVATE ${OPENRAVE_SRC_DIRS})
    target_link_libraries(downloads_test PRIVATE Qt6::Core)
    add_test(NAME downloads COMMAND downloads_test)

    qt_add_executable(voa_test tests/voa_test.cpp)
    set_target_properties(voa_test PROPERTIES MACOSX_BUNDLE FALSE WIN32_EXECUTABLE FALSE)
    target_include_directories(voa_test PRIVATE ${OPENRAVE_SRC_DIRS})
    target_link_libraries(voa_test PRIVATE Qt6::Core)
    add_test(NAME voa COMMAND voa_test)

    qt_add_executable(cachetrim_test tests/cachetrim_test.cpp)
    set_target_properties(cachetrim_test PROPERTIES MACOSX_BUNDLE FALSE WIN32_EXECUTABLE FALSE)
    target_include_directories(cachetrim_test PRIVATE ${OPENRAVE_SRC_DIRS})
    target_link_libraries(cachetrim_test PRIVATE Qt6::Core)
    add_test(NAME cachetrim COMMAND cachetrim_test)

    qt_add_executable(recordings_test tests/recordings_test.cpp src/library/Recordings.cpp)
    set_target_properties(recordings_test PROPERTIES MACOSX_BUNDLE FALSE WIN32_EXECUTABLE FALSE AUTOMOC ON)
    target_include_directories(recordings_test PRIVATE ${OPENRAVE_SRC_DIRS})
    target_compile_definitions(recordings_test PRIVATE OPENRAVE_AVAILABLE) # the section that lists them
    target_link_libraries(recordings_test PRIVATE Qt6::Core Qt6::Qml)
    add_test(NAME recordings COMMAND recordings_test)

    qt_add_executable(recordingtrim_test tests/recordingtrim_test.cpp src/player/RecordingTrim.cpp)
    set_target_properties(recordingtrim_test PROPERTIES MACOSX_BUNDLE FALSE WIN32_EXECUTABLE FALSE)
    target_include_directories(recordingtrim_test PRIVATE ${OPENRAVE_SRC_DIRS} ${AVFORMAT_INCLUDE_DIR})
    target_link_libraries(recordingtrim_test PRIVATE Qt6::Core ${AV_LIBRARIES})
    add_test(NAME recordingtrim COMMAND recordingtrim_test)

    qt_add_executable(extensions_test tests/extensions_test.cpp)
    set_target_properties(extensions_test PROPERTIES MACOSX_BUNDLE FALSE WIN32_EXECUTABLE FALSE)
    target_include_directories(extensions_test PRIVATE ${OPENRAVE_SRC_DIRS})
    target_link_libraries(extensions_test PRIVATE Qt6::Core)
    add_test(NAME extensions COMMAND extensions_test)

    # The build's feature menu and requirement checks (scripts/choose_features.py, setup.py), where Python is around.
    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        add_test(NAME choose_features COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tests/choose_features_test.py)
        add_test(NAME setup COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tests/setup_test.py) # scripts/setup.py's rules
        # Casting end to end against a pretend TV on this computer (skipped without ffmpeg, ffprobe or openssl).
        if(OPENRAVE_CAST AND OPENRAVE_HOOKS)
            add_test(NAME cast_fake_tv COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tests/cast_fake_tv.py $<TARGET_FILE:openrave>)
            set_tests_properties(cast_fake_tv PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 240)
        endif()
        # The built-in download client end to end, on this computer only (skipped without libtorrent's Python bindings).
        if(OPENRAVE_DOWNLOADS AND OPENRAVE_HOOKS)
            add_test(NAME downloads_local COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tests/downloads_local.py $<TARGET_FILE:openrave>)
            set_tests_properties(downloads_local PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 240)
        endif()
        # VOA end to end: a pretend Prowlarr, a local seeder, import into the library (skipped without libtorrent's bindings).
        if(OPENRAVE_VOA AND OPENRAVE_HOOKS)
            add_test(NAME voa_local COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tests/voa_local.py $<TARGET_FILE:openrave>)
            set_tests_properties(voa_local PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 300)
            add_test(NAME voa_auto_local COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tests/voa_auto_local.py $<TARGET_FILE:openrave>)
            set_tests_properties(voa_auto_local PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 300)
        endif()
        # A few feature sets built side by side (kept in feature-builds/, so later runs are quick): each holds only its
        # own parts, and starts with no QML errors.
        add_test(NAME feature_builds COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tests/feature_builds.py
            ${CMAKE_SOURCE_DIR} ${CMAKE_BINARY_DIR}/feature-builds -G ${CMAKE_GENERATOR} -DQt6_DIR=${Qt6_DIR})
        set_tests_properties(feature_builds PROPERTIES TIMEOUT 3600)
    endif()
endif()
