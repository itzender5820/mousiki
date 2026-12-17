#!/usr/bin/env bash
# Builds Mousiki.app for macOS -- a real double-clickable Mac app.
#
# What you get: a Mousiki.app bundle. Double-clicking it opens Terminal
# (or iTerm, whichever is set as the system terminal for .command files)
# and runs the player inside it, with the bundled yt-dlp wired up.
#
# Run this on a Mac (or let the GitHub Action do it). Needs: cmake,
# clang (Xcode CLT), curl/wget. Output: dist/Mousiki.app + dist/Mousiki-macos-<ver>-<arch>.zip
#
# Usage: ./packaging/macos/build-mac-app.sh   (override: VERSION=1.2.3 ./...)

set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$HERE/../.." && pwd)"

log() { echo "==> $*" >&2; }
die() { echo "Error: $*" >&2; exit 1; }

[ "$(uname -s)" = "Darwin" ] || die "this script builds a macOS .app -- run it on a Mac (or in the macOS CI job)"

# --- version ---------------------------------------------------------
if [ -n "${VERSION:-}" ]; then
    VER="$(echo "$VERSION" | sed 's/^v//')"
elif VER_TAG="$(git -C "$REPO_ROOT" describe --tags --abbrev=0 2>/dev/null)" && [ -n "$VER_TAG" ]; then
    VER="$(echo "$VER_TAG" | sed 's/^v//')"
else
    VER="$(sed -n 's/^project(mousiki VERSION \([0-9.]*\).*/\1/p' "$REPO_ROOT/CMakeLists.txt" | head -1)"
fi
[ -n "$VER" ] || die "could not resolve version"
ARCH="$(uname -m)"   # arm64 or x86_64

# --- build the binary if needed --------------------------------------
BIN="$REPO_ROOT/build/mousiki"
if [ ! -x "$BIN" ]; then
    log "building mousiki ..."
    cmake -S "$REPO_ROOT" -B "$REPO_ROOT/build" -DCMAKE_BUILD_TYPE=Release > /dev/null
    cmake --build "$REPO_ROOT/build" -j"$(sysctl -n hw.ncpu)" > /dev/null
fi
[ -x "$BIN" ] || die "build/mousiki missing"

# --- fetch yt-dlp (standalone, no Python) -----------------------------
CACHE="$REPO_ROOT/packaging/.cache"
mkdir -p "$CACHE"
YTDLP="$CACHE/yt-dlp"
if [ ! -x "$YTDLP" ]; then
    URL="https://github.com/yt-dlp/yt-dlp/releases/latest/download/yt-dlp_macos"
    log "downloading yt-dlp ..."
    if command -v curl > /dev/null; then curl -fsSL "$URL" -o "$YTDLP"; else wget -q "$URL" -O "$YTDLP"; fi
    chmod +x "$YTDLP"
    "$YTDLP" --version > /dev/null 2>&1 || die "yt-dlp binary does not run"
fi

# --- assemble the .app -------------------------------------------------
APP="$REPO_ROOT/dist/Mousiki.app"
log "assembling $APP"
rm -rf "$APP"
mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Resources"

cat > "$APP/Contents/Info.plist" <<PLIST
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
    <key>CFBundleName</key>            <string>Mousiki</string>
    <key>CFBundleDisplayName</key>     <string>Mousiki</string>
    <key>CFBundleIdentifier</key>      <string>io.basheer.mousiki</string>
    <key>CFBundleExecutable</key>      <string>Mousiki</string>
    <key>CFBundlePackageType</key>     <string>APPL</string>
    <key>CFBundleShortVersionString</key> <string>$VER</string>
    <key>CFBundleVersion</key>         <string>$VER</string>
    <key>CFBundleInfoDictionaryVersion</key> <string>6.0</string>
    <key>LSMinimumSystemVersion</key>  <string>10.15</string>
    <key>NSHighResolutionCapable</key> <true/>
    <key>LSApplicationCategoryType</key> <string>public.app-category.music</string>
PLIST
if [ -f "$APP/Contents/Resources/mousiki.icns" ]; then
    echo '    <key>CFBundleIconFile</key> <string>mousiki</string>' >> "$APP/Contents/Info.plist"
fi
cat >> "$APP/Contents/Info.plist" <<PLIST
</dict>
</plist>
PLIST

# the actual player + its streaming backend live in Resources/
install -m755 "$BIN"  "$APP/Contents/Resources/mousiki"
install -m755 "$YTDLP" "$APP/Contents/Resources/yt-dlp"

# runner: lives in Resources/, finds its own folder, runs the player.
# This is what Terminal actually executes (opened as a .command file).
cat > "$APP/Contents/Resources/run-mousiki.command" <<'RUNNER'
#!/bin/bash
# Mousiki runner -- started by Mousiki.app inside Terminal.
# Self-locating: works no matter where the .app was moved to.
RES="$(cd "$(dirname "${BASH_SOURCE[0]:-$0}")" && pwd)"
export MOUSIKI_YTDLP_PATH="$RES/yt-dlp"
export PATH="$RES:$PATH"
cd "$HOME" || cd /
exec "$RES/mousiki" "$@"
RUNNER
chmod 755 "$APP/Contents/Resources/run-mousiki.command"

# the app's executable: opens the runner inside Terminal.
cat > "$APP/Contents/MacOS/Mousiki" <<'LAUNCHER'
#!/bin/bash
# Mousiki.app entry point -- opens the player inside Terminal.
RES="$(cd "$(dirname "${BASH_SOURCE[0]:-$0}")/../Resources" && pwd)"
exec open -a Terminal "$RES/run-mousiki.command"
LAUNCHER
chmod 755 "$APP/Contents/MacOS/Mousiki"

printf 'APPL????' > "$APP/Contents/PkgInfo"

# icon: only iconutil exists on macOS; build the .icns from the 1024 png
if command -v iconutil > /dev/null && command -v sips > /dev/null; then
    log "building app icon ..."
    ICONSET="$(mktemp -d)/mousiki.iconset"
    mkdir -p "$ICONSET"
    SRC="$REPO_ROOT/packaging/icons/mousiki-1024.png"
    sips -z 16 16     "$SRC" --out "$ICONSET/icon_16x16.png"      > /dev/null
    sips -z 32 32     "$SRC" --out "$ICONSET/icon_16x16@2x.png"   > /dev/null
    sips -z 32 32     "$SRC" --out "$ICONSET/icon_32x32.png"      > /dev/null
    sips -z 64 64     "$SRC" --out "$ICONSET/icon_32x32@2x.png"   > /dev/null
    sips -z 128 128   "$SRC" --out "$ICONSET/icon_128x128.png"    > /dev/null
    sips -z 256 256   "$SRC" --out "$ICONSET/icon_128x128@2x.png" > /dev/null
    sips -z 256 256   "$SRC" --out "$ICONSET/icon_256x256.png"    > /dev/null
    sips -z 512 512   "$SRC" --out "$ICONSET/icon_256x256@2x.png" > /dev/null
    sips -z 512 512   "$SRC" --out "$ICONSET/icon_512x512.png"    > /dev/null
    sips -z 1024 1024 "$SRC" --out "$ICONSET/icon_512x512@2x.png" > /dev/null
    iconutil -c icns "$ICONSET" -o "$APP/Contents/Resources/mousiki.icns"
    # now that the icns exists, add the Info.plist key
    plutil -insert CFBundleIconFile -string mousiki "$APP/Contents/Info.plist" 2>/dev/null || :
fi

# --- package ------------------------------------------------------------
ZIP="$REPO_ROOT/dist/Mousiki-macos-$VER-$ARCH.zip"
log "zipping -> $ZIP"
rm -f "$ZIP"
ditto -c -k --keepParent "$APP" "$ZIP" 2> /dev/null || (cd "$REPO_ROOT/dist" && zip -qry "$(basename "$ZIP")" Mousiki.app)

log "built: $APP"
log "built: $ZIP"
echo
echo "NOTE (Gatekeeper): the app is not notarized, so the first launch"
echo "may say it can't be verified. Fix: right-click Mousiki.app ->"
echo "Open -> Open. (Or once: xattr -dr com.apple.quarantine /Applications/Mousiki.app)"
