# OpenRave builds.
#
#   make build    a fully packaged app for this machine, optimised for its CPU (in dist/)
#   make test     a quick dev build (dev hooks on, not packaged): runs the unit tests, then opens the app
#   make mobile   coming soon
#   make clean
#
# build packages for the system it runs on: macOS gives a .dmg, Linux a .tar.gz, Windows a .zip (from Git Bash/MSYS2
# in an MSVC developer shell). Everything the app needs is inside it: Qt, libmpv and ffmpeg, and the P2P core.
# Needs Qt 6.8+, CMake 3.21+, Ninja, libmpv, and `npm ci --prefix p2p` once.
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

# What we're building on: darwin, linux or windows.
UNAME := $(shell uname -s)
OS := $(if $(filter Darwin,$(UNAME)),darwin,$(if $(filter Linux,$(UNAME)),linux,$(if $(filter MINGW% MSYS% CYGWIN%,$(UNAME)),windows,)))
PACKAGE := $(DIST)/$(APP)-$(VERSION)-$(OS)-$(ARCH)

# macOS signing. Default '-' is ad-hoc: fine for your own machine, but Gatekeeper warns everyone else.
# For a release: CODESIGN_ID='Developer ID Application: Name (TEAMID)' signs with the hardened runtime, and
# NOTARY_PROFILE=<name> (made once with `xcrun notarytool store-credentials`) notarises and staples the .dmg.
CODESIGN_ID    ?= -
NOTARY_PROFILE ?=

.PHONY: help build test mobile clean
help:
	@sed -n '3,6p' Makefile | sed 's/^# *//'

build:
	@test -n "$(OS)" || { echo "make build: don't know how to package for $(UNAME)"; exit 1; }
	@test -d p2p/node_modules || { echo "make build: run 'npm ci --prefix p2p' first (the P2P core goes inside the app)"; exit 1; }
	$(CMAKE) -S . -B $(BUILD) -G Ninja -DCMAKE_BUILD_TYPE=Release -DOPENRAVE_NATIVE=ON
	$(CMAKE) --build $(BUILD)
	rm -rf $(DIST)/$(OS)
	$(CMAKE) --install $(BUILD) --prefix $(DIST)/$(OS)
	@$(MAKE) --no-print-directory package-$(OS)
	@echo "Built $$(ls $(PACKAGE).*)"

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

# Dev build for trying features by hand. OPENRAVE_HOME=/some/dir make test keeps your real ~/.openrave out of it.
TEST_BUILD := build/test
test:
	@test -d p2p/node_modules || { echo "make test: run 'npm ci --prefix p2p' first (the app starts the P2P core)"; exit 1; }
	$(CMAKE) -S . -B $(TEST_BUILD) -G Ninja -DCMAKE_BUILD_TYPE=Debug -DOPENRAVE_DEV_OVERRIDES=ON
	$(CMAKE) --build $(TEST_BUILD)
	ctest --test-dir $(TEST_BUILD) --output-on-failure
	$(if $(filter darwin,$(OS)),$(TEST_BUILD)/$(APP).app/Contents/MacOS/$(APP),$(TEST_BUILD)/$(APP))

mobile:
	@echo "make mobile: coming soon"

clean:
	rm -rf build/release build/release-* build/test $(DIST)
