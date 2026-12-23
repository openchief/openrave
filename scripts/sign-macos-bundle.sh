#!/bin/bash
# Sign the whole app, inside out. Called by `make build` after the bundle is complete.
#
# codesign --deep only reaches code in the standard places (Frameworks, PlugIns, MacOS). The P2P core lives in
# Resources/bare, p2p and resolver: the bare runtime and the native add-ons (*.bare, *.node) are signed one by one first, or
# notarisation rejects the app. With a real identity everything gets the hardened runtime, and the two JavaScript
# engines that compile code at run time (Qt's QML engine in the app, V8 in bare) get the JIT entitlement they need
# under it (scripts/macos.entitlements). The ad-hoc identity "-" is for your own machine: no hardened runtime.
# HARDENED=1 turns it on for "-" too, to try the hardened app locally before a real release. Ad-hoc signatures have
# no team, so that test mode also turns off library validation (which only lets a program load libraries from its own
# team); a real identity signs everything with one team and never needs that.
#   scripts/sign-macos-bundle.sh <app> <identity>
set -euo pipefail
app=$1
id=$2
entitlements="$(cd "$(dirname "$0")" && pwd)/macos.entitlements"
opts=(--force --sign "$id")
if [ "$id" != "-" ]; then
    opts+=(--options runtime --timestamp)
elif [ -n "${HARDENED:-}" ]; then
    opts+=(--options runtime)
    test_entitlements=$(mktemp)
    trap 'rm -f "$test_entitlements"' EXIT
    sed 's#<dict>#<dict><key>com.apple.security.cs.disable-library-validation</key><true/>#' "$entitlements" > "$test_entitlements"
    entitlements=$test_entitlements
fi

while IFS= read -r -d '' f; do
    file -b "$f" | grep -q '^Mach-O' || continue
    if [ -x "$f" ] && [ "${f##*.}" != "bare" ] && [ "${f##*.}" != "node" ]; then
        codesign "${opts[@]}" --entitlements "$entitlements" "$f" # an executable: the bare runtime
    else
        codesign "${opts[@]}" "$f" # a native add-on it loads
    fi
done < <(for d in bare p2p resolver; do # each only there with its feature (rooms, web videos)
    [ ! -d "$app/Contents/Resources/$d" ] || find "$app/Contents/Resources/$d" -type f -print0
done)

codesign "${opts[@]}" --deep --entitlements "$entitlements" "$app"
codesign --verify --deep --strict "$app"
