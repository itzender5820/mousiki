#!/usr/bin/env bash
# Generic per-user installer for distros without .deb/.rpm (Arch, Void,
# Gentoo, NixOS-managed /usr, ...) -- and for anyone who'd rather not use
# sudo at all. Installs into ~/.local, needs nothing beyond curl/wget.
#
# Usage:  ./packaging/linux/install.sh          (from a source checkout)
#         or: curl -fsSL <raw-url>/install.sh | bash   (CI builds also ship
#               this inside the .deb/.rpm, but it works standalone)
#
# What it does:
#   ~/.local/bin/mousiki                        the player
#   ~/.local/share/mousiki/bin/yt-dlp           bundled streaming backend
#   ~/.local/share/applications/mousiki.desktop terminal launcher entry
#   ~/.local/share/icons/hicolor/...            icons
#
# ~/.local/share/mousiki/bin/yt-dlp is the exact path process_util.cpp
# already checks, so the app finds the bundled yt-dlp with zero config.

set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

# Allow running standalone (piped from curl): fetch what we need into a temp dir.
if [ ! -d "$HERE/../icons" ] || [ ! -f "$HERE/common.sh" ]; then
    echo "==> staging files standalone mode not supported yet -- run from a checkout or use the .deb/.rpm" >&2
    exit 1
fi
source "$HERE/common.sh"

VERSION="$(resolve_version)"
PREFIX="${MOUSIKI_PREFIX:-$HOME/.local}"

log "installing mousiki $VERSION into $PREFIX (per-user, no sudo)"

BIN="$(ensure_built)"
YTDLP="$(fetch_ytdlp "$PACKAGING_DIR/.cache/yt-dlp")"

mkdir -p "$PREFIX/bin" "$PREFIX/share/applications" "$PREFIX/share/pixmaps" \
         "$HOME/.local/share/mousiki/bin"
install -m755 "$BIN"   "$PREFIX/bin/mousiki"
install -m755 "$YTDLP" "$HOME/.local/share/mousiki/bin/yt-dlp"

# desktop entry: point Exec at the per-user binary (absolute path)
sed "s|^Exec=mousiki$|Exec=$PREFIX/bin/mousiki|" \
    "$PACKAGING_DIR/linux/mousiki.desktop" > "$PREFIX/share/applications/mousiki.desktop"
chmod 644 "$PREFIX/share/applications/mousiki.desktop"

install -m644 "$PACKAGING_DIR/icons/mousiki-512.png" "$PREFIX/share/pixmaps/mousiki.png"
for sz in 64 128 256 512; do
    install -Dm644 "$PACKAGING_DIR/icons/mousiki-$sz.png" \
        "$PREFIX/share/icons/hicolor/${sz}x${sz}/apps/mousiki.png"
done

command -v update-desktop-database >/dev/null 2>&1 && update-desktop-database -q "$PREFIX/share/applications" 2>/dev/null || :

log "installed:"
log "  $PREFIX/bin/mousiki"
log "  $HOME/.local/share/mousiki/bin/yt-dlp"
log "  $PREFIX/share/applications/mousiki.desktop  (menu entry: 'Mousiki')"

case ":$PATH:" in
    *":$PREFIX/bin:"*) : ;;
    *) log "note: $PREFIX/bin is not on your PATH -- add it, or run:"
       log "  $PREFIX/bin/mousiki" ;;
esac
log "done. Launch 'Mousiki' from your app menu, or run: mousiki"
