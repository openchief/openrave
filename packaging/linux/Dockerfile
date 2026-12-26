# OpenRave for Linux, built in a container: `make linux FEATURES="..."` (docs/build.md). Leaves an AppImage,
# one file that runs without installing anything, in dist/. Built for the machine's own architecture (x86_64 or
# aarch64); the AppImage needs glibc 2.41 or newer (Debian 13, Ubuntu 25.04, Fedora 42 and later).
FROM debian:trixie AS build
ARG FEATURES=""
# What scripts/setup.py names for apt, plus what bundling the AppImage needs.
RUN apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
        build-essential cmake ninja-build python3 ca-certificates curl file patchelf \
        qt6-base-dev qt6-declarative-dev qt6-svg-dev qml6-module-qtquick qml6-module-qtquick-controls \
        qml6-module-qtquick-layouts qml6-module-qtquick-dialogs qml6-module-qtquick-window qml6-module-qtcore \
        qml6-module-qtqml-workerscript libqt6sql6-sqlite qt6-qpa-plugins qt6-svg-plugins qt6-wayland librsvg2-bin \
        libmpv-dev libavformat-dev libswresample-dev libswscale-dev nodejs npm libtorrent-rasterbar-dev \
    && rm -rf /var/lib/apt/lists/*
# linuxdeploy gathers the libraries the app links (mpv, FFmpeg, Qt) into the AppImage, and its Qt plugin Qt's own
# plugins (X11 and Wayland windows, SVG, SQLite, TLS). Run unpacked: there's no FUSE in a container.
RUN arch=$(uname -m) && cd /usr/local/bin \
    && curl -fsSLo linuxdeploy "https://github.com/linuxdeploy/linuxdeploy/releases/download/continuous/linuxdeploy-$arch.AppImage" \
    && curl -fsSLo linuxdeploy-plugin-qt "https://github.com/linuxdeploy/linuxdeploy-plugin-qt/releases/download/continuous/linuxdeploy-plugin-qt-$arch.AppImage" \
    && chmod +x linuxdeploy linuxdeploy-plugin-qt
ENV APPIMAGE_EXTRACT_AND_RUN=1 QMAKE=/usr/lib/qt6/bin/qmake \
    EXTRA_PLATFORM_PLUGINS=libqwayland-egl.so;libqwayland-generic.so
WORKDIR /src
COPY . .
# Bare packages only when a feature needs them (setup.py would offer to install them; here nobody's there to answer).
RUN case " $FEATURES " in *" rooms "*|*" extensions "*) npm ci --prefix p2p --no-audit --no-fund ;; esac \
    && case " $FEATURES " in *" web-video "*|*" extensions "*) npm ci --prefix resolver --no-audit --no-fund ;; esac
# NATIVE=OFF: tuned for no particular CPU, so it runs on other machines.
RUN make build FEATURES="$FEATURES" NATIVE=OFF DIST=/out
RUN mkdir -p AppDir/usr && cp -a /out/linux/. AppDir/usr/ \
    && rsvg-convert -w 256 -h 256 src/assets/app-icon/app-icon.svg -o openrave.png \
    && QML_SOURCES_PATHS=/src/src/qml linuxdeploy --appdir AppDir -e AppDir/usr/bin/openrave \
        -d packaging/linux/openrave.desktop -i openrave.png --plugin qt --output appimage \
    && mkdir -p /dist && mv OpenRave*.AppImage /dist/

FROM scratch
COPY --from=build /dist/ /
