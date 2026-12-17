#!/usr/bin/env bash
# Builds a .deb for Debian/Ubuntu/Mint/Pop!_OS etc. -- without needing
# dpkg-deb on the build host: a .deb is just an ar archive of three tarballs,
# so this works from any Linux with ar + tar (both everywhere).
#
# Needs: cmake, g++, libcurl-dev (libcurl4-openssl-dev), zlib1g-dev on the
# build host (only if the binary still has to be compiled).
#
# Output: dist/mousiki_<version>_<arch>.deb
# Usage:  ./packaging/linux/build-deb.sh   (override: VERSION=1.2.3 ./...)

set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
source "$HERE/common.sh"

command -v ar  > /dev/null || die "ar not found (binutils)"
command -v tar > /dev/null || die "tar not found"

VERSION="$(resolve_version)"
[ -n "$VERSION" ] || die "could not resolve a version (set VERSION=x.y.z)"
ARCH="$(deb_arch)"

log "version: $VERSION  arch: $ARCH"

STAGE="$HERE/.deb-stage"
stage_tree "$STAGE" > /dev/null

# --- control metadata -----------------------------------------------------
# Runtime deps declared by hand (no dpkg-shlibdeps here): the binary needs
# ffmpeg (stream decoding), libcurl + zlib (linked in), libstdc++ (C++ runtime).
# libcurl's package name changed across releases (libcurl3 -> libcurl4 ->
# libcurl4t64 on the 64-bit time_t transition), so accept any of them.
CTRL="$HERE/.deb-ctrl"
rm -rf "$CTRL"
mkdir -p "$CTRL/DEBIAN"

SIZE_KB=$(du -sk "$STAGE" | cut -f1)  # Installed-Size is in KiB

cat > "$CTRL/DEBIAN/control" <<CTLF
Package: mousiki
Version: $VERSION
Section: sound
Priority: optional
Architecture: $ARCH
Depends: ffmpeg, libc6, libstdc++6, libcurl4t64 | libcurl4 | libcurl3, zlib1g
Maintainer: Basheer <basheer.io@users.noreply.github.com>
Installed-Size: $SIZE_KB
Description: Terminal music player with streaming, synced lyrics and visualizers
 Mousiki is a fast, keyboard-driven terminal music player: local library
 browsing, online search + streaming via a bundled yt-dlp, synced lyrics,
 and real-time spectrum/waveform visualizers. Ships with a desktop launcher
 that opens it in your terminal -- no command line knowledge needed.
CTLF

cat > "$CTRL/DEBIAN/postinst" <<'POST'
#!/bin/sh
# best-effort desktop/icon cache refresh; never fail the install over it
set -e
if command -v update-desktop-database >/dev/null 2>&1; then
    update-desktop-database -q /usr/share/applications || true
fi
if command -v gtk-update-icon-cache >/dev/null 2>&1; then
    gtk-update-icon-cache -q -t -f /usr/share/icons/hicolor || true
fi
exit 0
POST
chmod 755 "$CTRL/DEBIAN/postinst"

# --- assemble the ar archive ------------------------------------------------
WORK="$HERE/.deb-work"
rm -rf "$WORK"; mkdir -p "$WORK"

# data.tar.* : everything under / (strip the staging root)
tar -czf "$WORK/data.tar.gz" -C "$STAGE" usr
# control.tar.* : DEBIAN/ metadata
tar -czf "$WORK/control.tar.gz" -C "$CTRL" DEBIAN
# debian-binary: format version marker
printf '2.0\n' > "$WORK/debian-binary"

mkdir -p "$REPO_ROOT/dist"
OUT="$REPO_ROOT/dist/mousiki_${VERSION}_${ARCH}.deb"
# member order matters to some tools: debian-binary first
rm -f "$OUT"
(cd "$WORK" && ar rcs "$OUT" debian-binary control.tar.gz data.tar.gz)

log "built: $OUT"
