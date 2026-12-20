# OpenRave release builds.
#
#   make darwin    macOS .dmg            (run on macOS)
#   make linux     Linux .tar.gz         (run on Linux)
#   make windows   Windows .zip          (run on Windows from Git Bash/MSYS2, in an MSVC developer shell)
#   make android   Android .apk          (any host; needs QT_ANDROID, ANDROID_SDK_ROOT, ANDROID_NDK_ROOT)
#   make clean
#
# Desktop targets need Qt 6.8+, CMake 3.21+ and Ninja on PATH, and `npm install` in p2p/ (the sidecar is
# bundled into the app). Output goes to dist/.

APP     := openrave
VERSION := $(shell sed -n "s/^project.* VERSION \([0-9.]*\).*/\1/p" CMakeLists.txt)
ARCH    := $(shell uname -m)
HOST    := $(shell uname -s)
DIST    := dist
CMAKE   ?= cmake

# Android: path to a Qt for Android kit, e.g. ~/Qt/6.12.1/android_arm64_v8a
QT_ANDROID       ?=
ANDROID_SDK_ROOT ?=
ANDROID_NDK_ROOT ?=

.PHONY: help darwin linux windows android clean
help:
	@sed -n '3,7p' Makefile | sed 's/^# *//'

# $(call desktop,<name>): configure, build, and install a self-contained app into dist/<name>
define desktop
	$(CMAKE) -S . -B build/release-$(1) -G Ninja -DCMAKE_BUILD_TYPE=Release
	$(CMAKE) --build build/release-$(1)
	rm -rf $(DIST)/$(1)
	$(CMAKE) --install build/release-$(1) --prefix $(DIST)/$(1)
endef

# $(call require_host,<pattern>,<name>): stop early when run on the wrong OS
define require_host
	@case "$(HOST)" in $(1)) ;; *) echo "make $(2) must run on $(2) (this host is $(HOST))"; exit 1 ;; esac
endef

darwin:
	$(call require_host,Darwin,darwin)
	$(call desktop,darwin)
	@# Bundle Qt into the app (follows Homebrew's symlinks; see CMakeLists.txt) and ad-hoc sign it.
	macdeployqt $(DIST)/darwin/$(APP).app -qmldir=src/qml
	hdiutil create -volname OpenRave -srcfolder $(DIST)/darwin/$(APP).app -ov -format UDZO \
		$(DIST)/$(APP)-$(VERSION)-darwin-$(ARCH).dmg

linux:
	$(call require_host,Linux,linux)
	$(call desktop,linux)
	tar -C $(DIST)/linux -czf $(DIST)/$(APP)-$(VERSION)-linux-$(ARCH).tar.gz .

windows:
	$(call require_host,MINGW*|MSYS*|CYGWIN*,windows)
	$(call desktop,windows)
	cd $(DIST)/windows && $(CMAKE) -E tar cf ../$(APP)-$(VERSION)-windows-$(ARCH).zip --format=zip .

android:
	@test -n "$(QT_ANDROID)" || { echo "set QT_ANDROID to a Qt for Android kit, e.g. ~/Qt/6.12.1/android_arm64_v8a"; exit 1; }
	@test -n "$(ANDROID_SDK_ROOT)" && test -n "$(ANDROID_NDK_ROOT)" || { echo "set ANDROID_SDK_ROOT and ANDROID_NDK_ROOT"; exit 1; }
	$(QT_ANDROID)/bin/qt-cmake -S . -B build/release-android -G Ninja -DCMAKE_BUILD_TYPE=Release \
		-DANDROID_SDK_ROOT=$(ANDROID_SDK_ROOT) -DANDROID_NDK_ROOT=$(ANDROID_NDK_ROOT)
	$(CMAKE) --build build/release-android --target apk
	mkdir -p $(DIST)
	@# shortcut: release APK is unsigned; add QT_ANDROID_SIGN_APK + keystore before store upload
	@apk=$$(find build/release-android -path '*/outputs/apk/release/*.apk' | head -n 1); \
		test -n "$$apk" || { echo "no release APK found under build/release-android"; exit 1; }; \
		cp "$$apk" $(DIST)/$(APP)-$(VERSION)-android.apk && echo "$(DIST)/$(APP)-$(VERSION)-android.apk"

clean:
	rm -rf build/release-* $(DIST)
