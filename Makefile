# OpenRave builds.
#
#   make build    a fully packaged app for this machine, optimised for its CPU (in dist/). One command does it all:
#                 asks which optional parts to include (or FEATURES="rooms web-video library ..." skips the menu),
#                 checks what they need, offers to install what's missing, installs the Bare packages, and builds
#   make linux    a Linux AppImage, built in Docker (nothing else to install); also asks which parts to include
#   make flatpak  a Linux Flatpak bundle, built in Docker
#   make windows  a Windows zip, cross-built in Docker
#   make test     a quick dev build (hooks on, not packaged, every feature unless FEATURES says otherwise)
#   make mobile   coming soon
#   make clean
#
# build packages for the system it runs on: macOS gives a .dmg, Linux a .tar.gz, Windows a .zip (from Git Bash/MSYS2
# in an MSVC developer shell). Everything the app needs is inside it: Qt, libmpv and ffmpeg, and the P2P core.
# Needs Qt 6.8+, CMake 3.21+, Ninja, libmpv and python3 (and Node.js for the Bare-based features): scripts/setup.py
# checks them before each build, installs what's missing with this system's package manager if you say yes, and runs
# `npm ci` in p2p/ and resolver/ as the features need.
#
# The build is tuned for this exact CPU (-mcpu/-march=native) with link-time optimisation, so it may not start on an
# older CPU of the same kind: build on the machine, or the oldest kind of machine, you'll run it on.

# bash, for `set -o pipefail` in recipes (macOS ships GNU Make 3.81, which has no .SHELLFLAGS).
SHELL := bash

APP     := openrave
VERSION := $(shell sed -n "s/^project.* VERSION \([0-9.]*\).*/\1/p" CMakeLists.txt)
ARCH    := $(shell uname -m)
DIST    := dist
BUILD   := build/release
CMAKE   ?= cmake
# NATIVE=OFF builds for any CPU of this kind instead of this exact one (the container builds use it).
NATIVE  ?= ON

# What we're building on: darwin, linux or windows.
UNAME := $(shell uname -s)
OS := $(if $(filter Darwin,$(UNAME)),darwin,$(if $(filter Linux,$(UNAME)),linux,$(if $(filter MINGW% MSYS% CYGWIN%,$(UNAME)),windows,)))
PACKAGE := $(DIST)/$(APP)-$(VERSION)-$(OS)-$(ARCH)

# macOS signing. Default '-' is ad-hoc: fine for your own machine, but Gatekeeper warns everyone else.
# For a release: CODESIGN_ID='Developer ID Application: Name (TEAMID)' signs with the hardened runtime, and
# NOTARY_PROFILE=<name> (made once with `xcrun notarytool store-credentials`) notarises and staples the .dmg.
CODESIGN_ID    ?= -
NOTARY_PROFILE ?=

# Optional parts, compiled in only when named (src/app/Features.h): make build FEATURES="rooms web-video library".
#   rooms      watch together, peer to peer
#   web-video  video links and trailers
#   library    a browsing screen with search and Favourites, for the sections below; without it the app opens to
#              the player
#   movies     the library's movies and series from TMDB: Discover, Movies, Series and title pages (need library)
#   iptv, available, requests   the library's sections of those names (need library)
#   downloads  the library's download client: torrents, built in or through qBittorrent (need library)
#   voa        find movies and series on your own indexers (Prowlarr) and download them (need movies, downloads, available)
#   extensions mpv scripts and video sources from ~/.openrave/extensions, each turned on in Settings (ships Bare)
# rooms (p2p/) and web-video (resolver/) run on the Bare runtime; with neither, the app has no Bare inside.
# make build asks with a checkbox menu (scripts/choose_features.py) when FEATURES isn't given and it runs in a
# terminal; otherwise it builds with none. make test defaults to all of them.
KNOWN_FEATURES := rooms web-video cast library movies iptv available requests downloads voa extensions hooks
$(if $(filter-out $(KNOWN_FEATURES),$(FEATURES)),$(error unknown FEATURES: $(filter-out $(KNOWN_FEATURES),$(FEATURES)) (known: $(KNOWN_FEATURES))))
# -DOPENRAVE_<NAME>=ON|OFF for every known feature, ON for those in $(1); web-video -> OPENRAVE_WEB_VIDEO
feature_flags = $(foreach f,$(KNOWN_FEATURES),-DOPENRAVE_$(shell echo $(f) | tr a-z- A-Z_)=$(if $(filter $(f),$(1)),ON,OFF))
# What these features need, checked (and, if you say yes, installed) before building: $(call setup,<features>)
setup = command -v python3 >/dev/null || { echo "make: python3 is needed to check what the build needs: install it (macOS: xcode-select --install; Linux: your package manager's python3)"; exit 1; }; python3 scripts/setup.py $(1)
TEST_FEATURES := $(if $(filter undefined,$(origin FEATURES)),$(KNOWN_FEATURES),$(FEATURES))

.PHONY: help build test mobile clean
help:
	@sed -n '3,10p' Makefile | sed 's/^# *//'

# No FEATURES given: ask with the menu, then run make $(1) again with the answer (before any building starts, Docker
# included). FEATURES given (even empty) or no terminal: build with that.
ask_features = if [ -t 0 ] && [ -t 1 ] && command -v python3 >/dev/null; then \
		choice=$$(mktemp) && trap 'rm -f "$$choice"' EXIT && \
		python3 scripts/choose_features.py "$$choice" $(KNOWN_FEATURES) && \
		$(MAKE) --no-print-directory $(1) FEATURES="$$(cat "$$choice")"; \
	else \
		echo "make $(1): no terminal or python3 to ask, so building with no features (set FEATURES=... to choose)"; \
		$(MAKE) --no-print-directory $(1) FEATURES=; \
	fi

build:
ifeq ($(origin FEATURES),undefined)
	+@$(call ask_features,build)
else
	@test -n "$(OS)" || { echo "make build: don't know how to package for $(UNAME)"; exit 1; }
	@$(call setup,$(FEATURES))
	$(CMAKE) -S . -B $(BUILD) -G Ninja -DCMAKE_BUILD_TYPE=Release -DOPENRAVE_NATIVE=$(NATIVE) $(call feature_flags,$(FEATURES))
	$(CMAKE) --build $(BUILD)
	rm -rf $(DIST)/$(OS)
	$(CMAKE) --install $(BUILD) --prefix $(DIST)/$(OS)
	@$(MAKE) --no-print-directory package-$(OS)
	@echo "Built $$(ls $(PACKAGE).*)"
endif

# Per system: put Qt and the other libraries inside, then pack it up. Called by build.
.PHONY: package-darwin package-linux package-windows
package-darwin:
	@# Qt, libmpv and ffmpeg into the app (follows Homebrew's symlinks; see CMakeLists.txt). macdeployqt also copies
	@# add-ons we never use whose libraries Homebrew keeps elsewhere, and reports each one it can't find; the prune
	@# script removes those add-ons and lists them, so its report replaces macdeployqt's.
	@# pipefail: if macdeployqt itself fails, the build stops here instead of hiding behind the filter.
	set -o pipefail; macdeployqt $(DIST)/darwin/$(APP).app -qmldir=src/qml 2>&1 \
		| { grep -vE 'Cannot resolve rpath|^ERROR:  using QList' || true; }
	scripts/prune-macos-bundle.sh $(DIST)/darwin/$(APP).app
	@# Signed after the clean-up, or the deletions would break the signature; the P2P core's binaries too.
	scripts/sign-macos-bundle.sh $(DIST)/darwin/$(APP).app "$(CODESIGN_ID)"
	@# The disk image holds the app and an Applications shortcut to drag it onto.
	rm -rf $(DIST)/dmg && mkdir -p $(DIST)/dmg && cp -R $(DIST)/darwin/$(APP).app $(DIST)/dmg/ && ln -s /Applications $(DIST)/dmg/Applications
	hdiutil create -volname OpenRave -srcfolder $(DIST)/dmg -ov -format UDZO $(PACKAGE).dmg
	rm -rf $(DIST)/dmg
	$(if $(NOTARY_PROFILE),xcrun notarytool submit $(PACKAGE).dmg --keychain-profile "$(NOTARY_PROFILE)" --wait \
		&& xcrun stapler staple $(PACKAGE).dmg)

# shortcut: Linux and Windows rely on Qt's deploy script (CMakeLists.txt) and are untested; check libmpv is inside
package-linux:
	tar -C $(DIST)/linux -czf $(PACKAGE).tar.gz .

package-windows:
	cd $(DIST)/windows && $(CMAKE) -E tar cf ../$(notdir $(PACKAGE)).zip --format=zip .

# Linux in a container (packaging/linux/Dockerfile): needs only Docker, and leaves an AppImage in dist/. Built for
# this machine's architecture; on Apple Silicon, ARCH=amd64 builds for x86_64 PCs (slow: emulated).
.PHONY: linux
linux:
ifeq ($(origin FEATURES),undefined)
	+@$(call ask_features,linux)
else
	docker build -f packaging/linux/Dockerfile --build-arg FEATURES="$(FEATURES)" $(if $(filter amd64 arm64,$(ARCH)),--platform linux/$(ARCH)) --output $(DIST) .
	@echo "Built $$(ls -t $(DIST)/*.AppImage | head -1)"
endif

# Linux as a Flatpak, built in a container (packaging/linux/): needs only Docker, leaves a .flatpak bundle in dist/.
# Flatpak builds in a sandbox of its own, so the container runs --privileged; built modules stay in a Docker volume.
.PHONY: flatpak
flatpak:
ifeq ($(origin FEATURES),undefined)
	+@$(call ask_features,flatpak)
else
	docker build -f packaging/linux/flatpak.Dockerfile -t openrave-flatpak packaging/linux
	mkdir -p $(DIST)
	docker run --rm --privileged -v "$(CURDIR)":/src:ro -v "$(abspath $(DIST))":/out -v openrave-flatpak-cache:/cache \
		-e FEATURES="$(FEATURES)" -e OWNER="$$(id -u):$$(id -g)" openrave-flatpak sh /src/packaging/linux/flatpak-build.sh
endif

# Windows x86_64, cross-built in a container (packaging/windows/Dockerfile): needs only Docker, leaves a zip in dist/.
.PHONY: windows feature-flags
windows:
ifeq ($(origin FEATURES),undefined)
	+@$(call ask_features,windows)
else
	docker build -f packaging/windows/Dockerfile --build-arg FEATURES="$(FEATURES)" --output $(DIST) .
	@echo "Built $$(ls -t $(DIST)/*windows*.zip | head -1)"
endif

# The CMake flags for FEATURES, for builds that run CMake themselves (the Windows container).
feature-flags:
	@echo $(call feature_flags,$(FEATURES))

# Dev build for trying features by hand. OPENRAVE_HOME=/some/dir make test keeps your real ~/.openrave out of it.
TEST_BUILD := build/test
test:
	@$(call setup,$(TEST_FEATURES) hooks)
	$(CMAKE) -S . -B $(TEST_BUILD) -G Ninja -DCMAKE_BUILD_TYPE=Debug $(call feature_flags,$(TEST_FEATURES) hooks)
	$(CMAKE) --build $(TEST_BUILD)
	ctest --test-dir $(TEST_BUILD) --output-on-failure
	$(if $(filter darwin,$(OS)),$(TEST_BUILD)/$(APP).app/Contents/MacOS/$(APP),$(TEST_BUILD)/$(APP))

mobile:
	@echo "make mobile: coming soon"

clean:
	rm -rf build/release build/release-* build/test $(DIST)
