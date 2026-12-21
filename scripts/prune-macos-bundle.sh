#!/bin/bash
# After macdeployqt: remove plugins that can't load, and the QML modules that use them.
#
# macdeployqt copies every plugin and every QML module under the folders we use (all of qml/QtQuick, for instance),
# including add-ons the app never imports whose Qt libraries Homebrew keeps elsewhere (3D, PDF, virtual keyboard,
# timeline, state machine). It can't find those libraries, so these plugins would fail if anything tried to load
# them. Each plugin that links an @rpath library missing from Contents/Frameworks is removed, then every QML module
# folder whose plugin link now points nowhere. What goes is printed, so a plugin the app needs can't vanish quietly.
#   scripts/prune-macos-bundle.sh <app>
set -euo pipefail
cd "$1/Contents"
removed=0
while IFS= read -r -d '' f; do
    while IFS= read -r dep; do
        if [ ! -e "Frameworks/${dep#@rpath/}" ]; then
            echo "pruned $f (needs ${dep#@rpath/}, not packaged)"
            rm -f "$f"
            removed=$((removed + 1))
            break
        fi
    done < <(otool -L "$f" | awk 'NR > 1 { print $1 }' | grep '^@rpath/' || true)
done < <(find PlugIns -name '*.dylib' -type f -print0)
# A QML module whose plugin was pruned: its folder holds a link to the deleted file.
while IFS= read -r -d '' link; do
    if [ ! -e "$link" ]; then
        echo "pruned $(dirname "$link")/ (its plugin was pruned)"
        rm -rf "$(dirname "$link")"
    fi
done < <(find Resources/qml -type l -name '*.dylib' -print0)
echo "prune-macos-bundle: removed $removed plugin(s) that couldn't load"
