# OpenRave for Windows (x86_64), cross-built in a Linux container: `make windows FEATURES="..."`
# (docs/build.md). Leaves a zip in dist/: a folder with openrave.exe and everything it needs, for Windows 10 and 11.
# The compiler is llvm-mingw; the Windows libraries (Qt, libmpv, FFmpeg) are MSYS2's clang64 builds, which match it;
# Qt's build tools (moc, rcc, qmlcachegen) run here, from a Linux Qt of the same version.
FROM debian:trixie AS deps
RUN apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
        make cmake ninja-build python3 python3-venv curl ca-certificates xz-utils libarchive-tools nodejs npm \
        libglib2.0-0t64 libgl1 libegl1 libfontconfig1 libxkbcommon0 \
    && rm -rf /var/lib/apt/lists/*
ARG LLVM_MINGW=20261215
RUN curl -fsSL "https://github.com/mstorsjo/llvm-mingw/releases/download/$LLVM_MINGW/llvm-mingw-$LLVM_MINGW-ucrt-ubuntu-22.04-$(uname -m).tar.xz" \
        | tar -xJ -C /opt && mv /opt/llvm-mingw-* /opt/llvm-mingw
ENV PATH=/opt/llvm-mingw/bin:$PATH
COPY packaging/windows/msys2.py /tmp/
RUN python3 /tmp/msys2.py /sysroot qt6-base qt6-declarative qt6-svg mpv ffmpeg libtorrent-rasterbar boost
# The host Qt, for the build tools: the same version as the Windows one.
RUN python3 -m venv /opt/aqt && /opt/aqt/bin/pip install -q aqtinstall \
    && v=$(cat /sysroot/qt-version) \
    && if [ "$(uname -m)" = aarch64 ]; then host=linux_arm64 arch=linux_gcc_arm64; else host=linux arch=linux_gcc_64; fi \
    && /opt/aqt/bin/aqt install-qt -O /opt/qt $host desktop $v $arch \
    && ln -s /opt/qt/$v/* /opt/qt/host

FROM deps AS build
ARG FEATURES=""
WORKDIR /src
COPY . .
# Bare packages as the features need them, with Windows' Bare runtime in place of this machine's (npm installs only
# the one for where it runs; the native addons carry prebuilds for every system).
RUN for p in p2p resolver; do \
        case "$p: $FEATURES " in p2p:*" rooms "*|p2p:*" extensions "*|resolver:*" web-video "*|resolver:*" extensions "*) ;; *) continue ;; esac; \
        npm ci --prefix $p --no-audit --no-fund \
        && v=$(node -p "require('./$p/node_modules/bare-runtime/package.json').version") \
        && rm -rf $p/node_modules/bare-runtime-*-* && mkdir -p $p/node_modules/bare-runtime-win32-x64 \
        && (cd /tmp && npm pack -q bare-runtime-win32-x64@$v) \
        && tar -xzf /tmp/bare-runtime-win32-x64-$v.tgz -C $p/node_modules/bare-runtime-win32-x64 --strip-components=1 || exit 1; \
    done
RUN flags=$(make -s feature-flags FEATURES="$FEATURES") \
    && cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE=packaging/windows/toolchain.cmake $flags \
    && cmake --build build \
    && cmake --install build --prefix /out \
    && python3 packaging/windows/deploy.py /out/bin /sysroot/clang64 \
    && v=$(sed -n "s/^project.* VERSION \([0-9.]*\).*/\1/p" CMakeLists.txt) \
    && mv /out/bin /out/OpenRave && mkdir /dist && cd /out && bsdtar -a -cf /dist/openrave-$v-windows-x86_64.zip OpenRave

FROM scratch
COPY --from=build /dist/ /
