#!/bin/sh
# Builds the Flatpak inside the openrave-flatpak container (`make docker-flatpak`): the source is at /src (read-only),
# the bundle goes to /out, and built modules are kept in /cache between runs. FEATURES as in make build; OWNER is
# uid:gid to give the bundle to.
set -e
mkdir -p /work && cd /src && tar --exclude=./.git --exclude=./build --exclude=./dist --exclude=./dist-css \
    --exclude=./handover --exclude='./*/node_modules' -cf - . | tar -xf - -C /work
cd /work
# Bare packages as the features need them: the sandboxed build has no network.
case " $FEATURES " in *" rooms "*|*" extensions "*) npm ci --prefix p2p --no-audit --no-fund ;; esac
case " $FEATURES " in *" web-video "*|*" extensions "*) npm ci --prefix resolver --no-audit --no-fund ;; esac
flags=$(make -s feature-flags FEATURES="$FEATURES" | sed 's/ /, /g')
sed "s|@FEATURES@|$flags|" packaging/linux/openrave.flatpak.yml > packaging/linux/build.flatpak.yml
flatpak-builder --disable-rofiles-fuse --state-dir=/cache --force-clean --repo=/cache/repo /cache/app \
    packaging/linux/build.flatpak.yml
version=$(sed -n "s/^project.* VERSION \([0-9.]*\).*/\1/p" CMakeLists.txt)
bundle=/out/openrave-$version-$(uname -m).flatpak
flatpak build-bundle --runtime-repo=https://dl.flathub.org/repo/flathub.flatpakrepo /cache/repo "$bundle" \
    io.github.openchief.OpenRave
[ -n "$OWNER" ] && chown "$OWNER" "$bundle"
echo "Built $bundle"
