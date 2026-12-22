cmake_minimum_required(VERSION 3.21)
project(openrave VERSION 0.0.1 LANGUAGES CXX)

find_package(Qt6 6.8 REQUIRED COMPONENTS Quick Svg OpenGL Network)

# libmpv plays the video inside the window (MpvPlayer). macOS: brew install mpv; Debian/Ubuntu: libmpv-dev.
find_path(MPV_INCLUDE_DIR mpv/render_gl.h REQUIRED)
find_library(MPV_LIBRARY NAMES mpv libmpv REQUIRED)
qt_standard_project_setup(REQUIRES 6.8)

qt_add_executable(openrave src/main.cpp)

set_source_files_properties(src/qml/Theme.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)

qt_add_qml_module(openrave
    URI OpenRave
    QML_FILES
        src/qml/Main.qml
        src/qml/Theme.qml
        src/qml/IconButton.qml
        src/qml/FlatButton.qml
        src/qml/UnderlineField.qml
        src/qml/ThemedDialog.qml
        src/qml/SettingsPage.qml
        src/qml/RoomPanel.qml
        src/qml/PlayerView.qml
        src/qml/LibraryView.qml
        src/qml/BrowsePage.qml
        src/qml/TitlePage.qml
        src/qml/SearchPage.qml
        src/qml/HeroCarousel.qml
        src/qml/MediaRow.qml
        src/qml/MediaCard.qml
        src/qml/RoundImage.qml
        src/qml/EmptyState.qml
        src/qml/TmdbAttribution.qml
        src/qml/BarButton.qml
        src/qml/SeekBar.qml
        src/qml/VolumeBar.qml
        src/qml/OpenVideoForm.qml
        src/qml/NavArrow.qml
        src/qml/SettingSwitch.qml
        src/qml/TrailerPlayer.qml
    SOURCES src/P2PBridge.h src/P2PBridge.cpp src/AppHome.h src/NodeKey.h src/BareRuntime.h src/VideoLink.h
        src/MpvPlayer.h src/MpvPlayer.cpp src/SyncController.h src/SyncController.cpp src/Drift.h src/DevHooks.h
        src/TmdbClient.h src/TmdbClient.cpp src/ArtworkProvider.h src/ArtworkProvider.cpp
    RESOURCES src/qml/icons/door.svg src/qml/icons/gear.svg src/qml/icons/copy.svg src/qml/icons/check.svg
        src/qml/icons/user-switch.svg src/qml/icons/user-circle-minus.svg src/qml/icons/dots-three-vertical.svg src/qml/logo.svg src/qml/tmdb-logo.svg
        src/qml/icons/chat-circle-text.svg
        src/qml/icons/play.svg src/qml/icons/pause.svg src/qml/icons/folder-open.svg
        src/qml/icons/arrow-counter-clockwise.svg src/qml/icons/rewind.svg src/qml/icons/fast-forward.svg src/qml/icons/frame-corners.svg src/qml/icons/crop.svg src/qml/icons/subtitles.svg
        src/qml/icons/translate.svg src/qml/icons/speaker-high.svg src/qml/icons/speaker-x.svg
        src/qml/icons/corners-out.svg src/qml/icons/corners-in.svg
        src/qml/icons/trend-up.svg src/qml/icons/info.svg src/qml/icons/magnifying-glass.svg src/qml/icons/monitor-play.svg
        src/qml/icons/x.svg src/qml/icons/caret-left.svg src/qml/icons/caret-right.svg src/qml/icons/arrow-left.svg
        src/qml/icons/star-fill.svg
)

# Be Vietnam Pro (SIL OFL 1.1), the UI font; registered at startup in main.cpp.
qt_add_resources(openrave fonts
    PREFIX /
    FILES src/fonts/BeVietnamPro-Regular.ttf src/fonts/BeVietnamPro-SemiBold.ttf
)

# App icon: the window icon on every platform (main.cpp), and openrave.icns in the macOS bundle.
# The .icns is made from app-icon.svg on macOS: qlmanage -t -s 1024 app-icon.svg, sips to 16-1024 px, iconutil -c icns.
qt_add_resources(openrave appicon
    PREFIX /
    FILES src/icons/app-icon.svg
)
set(OPENRAVE_ICNS ${CMAKE_CURRENT_SOURCE_DIR}/src/icons/openrave.icns)
set_source_files_properties(${OPENRAVE_ICNS} PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
target_sources(openrave PRIVATE ${OPENRAVE_ICNS})

set_target_properties(openrave PROPERTIES
    MACOSX_BUNDLE TRUE
    MACOSX_BUNDLE_ICON_FILE openrave.icns
    WIN32_EXECUTABLE TRUE
)

# Svg: the QML icons are SVG; linking it also makes the deploy tools ship the SVG image plugin.
target_link_libraries(openrave PRIVATE Qt6::Quick Qt6::Svg Qt6::OpenGL Qt6::Network ${MPV_LIBRARY})
target_include_directories(openrave PRIVATE ${MPV_INCLUDE_DIR})

# The generated QML type registration includes P2PBridge.h by name.
target_include_directories(openrave PRIVATE src)

# Where the Bare P2P sidecar lives (dev builds run it from the source tree).
target_compile_definitions(openrave PRIVATE OPENRAVE_P2P_DIR="${CMAKE_SOURCE_DIR}/p2p")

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

# Dev only: lets OPENRAVE_BARE / OPENRAVE_P2P_DIR pick the sidecar and OPENRAVE_GRAB save a screenshot. Off by default,
# so no build (debug or not) runs code the environment points it at unless asked for.
option(OPENRAVE_DEV_OVERRIDES "Honour the OPENRAVE_BARE, OPENRAVE_P2P_DIR and OPENRAVE_GRAB dev overrides" OFF)
if(OPENRAVE_DEV_OVERRIDES)
    target_compile_definitions(openrave PRIVATE OPENRAVE_DEV_OVERRIDES)
endif()

# `cmake --install` produces a self-contained app with Qt bundled on Windows/Linux.
# macOS: the Makefile runs macdeployqt directly, because this script copies Homebrew
# Qt's symlinked QML files as broken links. Android packages through androiddeployqt.
include(GNUInstallDirs)
install(TARGETS openrave
    BUNDLE  DESTINATION .
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)
# Ship the Bare sidecar (p2p/ with its node_modules) inside the app; P2PBridge looks there first.
# Only this platform's native prebuilds are copied, and test-only files are left out.
if(NOT ANDROID)
    if(APPLE)
        set(P2P_DEST openrave.app/Contents/Resources/p2p)
        set(P2P_FOREIGN android-* ios-* linux-* win32-*)
    elseif(WIN32)
        set(P2P_DEST ${CMAKE_INSTALL_BINDIR}/p2p)
        set(P2P_FOREIGN android-* ios-* linux-* darwin-*)
    else()
        set(P2P_DEST ${CMAKE_INSTALL_BINDIR}/p2p)
        set(P2P_FOREIGN android-* ios-* darwin-* win32-*)
    endif()
    set(P2P_EXCLUDES PATTERN test.js EXCLUDE PATTERN package-lock.json EXCLUDE PATTERN bare-subprocess EXCLUDE)
    foreach(platform IN LISTS P2P_FOREIGN)
        list(APPEND P2P_EXCLUDES PATTERN ${platform} EXCLUDE)
    endforeach()
    install(DIRECTORY p2p/ DESTINATION ${P2P_DEST} USE_SOURCE_PERMISSIONS ${P2P_EXCLUDES})
endif()

if(NOT ANDROID AND NOT APPLE)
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
    target_include_directories(peername_test PRIVATE src)
    target_link_libraries(peername_test PRIVATE Qt6::Core)
    add_test(NAME peername COMMAND peername_test)

    qt_add_executable(nodekey_test tests/nodekey_test.cpp)
    set_target_properties(nodekey_test PROPERTIES MACOSX_BUNDLE FALSE WIN32_EXECUTABLE FALSE)
    target_include_directories(nodekey_test PRIVATE src)
    target_link_libraries(nodekey_test PRIVATE Qt6::Core)
    add_test(NAME nodekey COMMAND nodekey_test)

    qt_add_executable(drift_test tests/drift_test.cpp)
    set_target_properties(drift_test PROPERTIES MACOSX_BUNDLE FALSE WIN32_EXECUTABLE FALSE)
    target_include_directories(drift_test PRIVATE src)
    target_link_libraries(drift_test PRIVATE Qt6::Core)
    add_test(NAME drift COMMAND drift_test)

    qt_add_executable(videolink_test tests/videolink_test.cpp)
    set_target_properties(videolink_test PROPERTIES MACOSX_BUNDLE FALSE WIN32_EXECUTABLE FALSE)
    target_include_directories(videolink_test PRIVATE src)
    target_link_libraries(videolink_test PRIVATE Qt6::Core)
    add_test(NAME videolink COMMAND videolink_test)
endif()
