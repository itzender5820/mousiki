#!/usr/bin/env bash
# Shared helpers for build-deb.sh / build-rpm.sh / install.sh.
# Sourced, not executed.

set -euo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
PACKAGING_DIR="$REPO_ROOT/packaging"
ICONS_DIR="$PACKAGING_DIR/icons"

log()  { echo "==> $*" >&2; }  # stderr: functions echo return values on stdout
die()  { echo "Error: $*" >&2; exit 1; }

# --- version resolution: $VERSION env > git tag > CMake project version ---
resolve_version() {
    if [ -n "${VERSION:-}" ]; then
        echo "$VERSION" | sed 's/^v//'
        return
    fi
    local tag
    tag="$(git -C "$REPO_ROOT" describe --tags --abbrev=0 2>/dev/null || true)"
    if [ -n "$tag" ]; then
        echo "$tag" | sed 's/^v//'
        return
    fi
    # last resort: the version CMakeLists.txt declares
    sed -n 's/^project(mousiki VERSION \([0-9.]*\).*/\1/p' "$REPO_ROOT/CMakeLists.txt" | head -1
}

# --- build the binary if it isn't there (or is older than a source file) ---
ensure_built() {
    local bin="$REPO_ROOT/build/mousiki"
    if [ ! -x "$bin" ]; then
        log "building mousiki (cmake + make) ..."
        cmake -S "$REPO_ROOT" -B "$REPO_ROOT/build" -DCMAKE_BUILD_TYPE=Release > /dev/null
        cmake --build "$REPO_ROOT/build" -j"$(nproc)" > /dev/null
    fi
    [ -x "$bin" ] || die "build/mousiki missing after build attempt"
    echo "$bin"
}

# --- yt-dlp standalone asset name for this machine's arch (same mapping
#     setup.sh uses; the binaries are fully static, no Python needed) ---
ytdlp_asset() {
    case "$(uname -m)" in
        x86_64|amd64)  echo "yt-dlp_linux" ;;
        aarch64|arm64) echo "yt-dlp_linux_aarch64" ;;
        armv7l|armv6l) echo "yt-dlp_linux_armv7l" ;;
        i686|i386)     echo "yt-dlp_linux" ;; # best-effort; override with YTDLP_ASSET=
        *)             echo "yt-dlp_linux" ;;
    esac
}

# --- download yt-dlp into a cache dir; echoes the path ---
fetch_ytdlp() {
    local dest="$1"
    mkdir -p "$(dirname "$dest")"
    if [ -x "$dest" ]; then
        echo "$dest"
        return
    fi
    local asset="${YTDLP_ASSET:-$(ytdlp_asset)}"
    local url="https://github.com/yt-dlp/yt-dlp/releases/latest/download/$asset"
    log "downloading yt-dlp ($asset) ..."
    if command -v curl > /dev/null; then
        curl -fsSL "$url" -o "$dest" || die "yt-dlp download failed: $url"
    elif command -v wget > /dev/null; then
        wget -q "$url" -O "$dest" || die "yt-dlp download failed: $url"
    else
        die "need curl or wget to download yt-dlp"
    fi
    chmod +x "$dest"
    # sanity check: the binary must actually run on this machine
    "$dest" --version > /dev/null 2>&1 || die "downloaded yt-dlp does not run on this arch"
    echo "$dest"
}

# --- assemble the standard install tree under $1 (a staging root) ---
# Layout (matches what process_util.cpp looks for at runtime):
#   usr/bin/mousiki
#   usr/lib/mousiki/bin/yt-dlp
#   usr/share/applications/mousiki.desktop
#   usr/share/pixmaps/mousiki.png
#   usr/share/icons/hicolor/{64,128,256,512}x.../apps/mousiki.png
stage_tree() {
    local root="$1"
    local bin; bin="$(ensure_built)"
    local ytdlp; ytdlp="$(fetch_ytdlp "$PACKAGING_DIR/.cache/yt-dlp")"

    rm -rf "$root"
    mkdir -p "$root/usr/bin" "$root/usr/lib/mousiki/bin" \
             "$root/usr/share/applications" "$root/usr/share/pixmaps"
    install -m755 "$bin" "$root/usr/bin/mousiki"
    install -m755 "$ytdlp" "$root/usr/lib/mousiki/bin/yt-dlp"
    install -m644 "$PACKAGING_DIR/linux/mousiki.desktop" "$root/usr/share/applications/mousiki.desktop"
    install -m644 "$ICONS_DIR/mousiki-512.png" "$root/usr/share/pixmaps/mousiki.png"
    local sz
    for sz in 64 128 256 512; do
        install -Dm644 "$ICONS_DIR/mousiki-$sz.png" \
            "$root/usr/share/icons/hicolor/${sz}x${sz}/apps/mousiki.png"
    done
    echo "$root"
}

# --- deb architecture name for this machine ---
deb_arch() {
    case "$(uname -m)" in
        x86_64|amd64)  echo "amd64" ;;
        aarch64|arm64) echo "arm64" ;;
        armv7l)        echo "armhf" ;;
        i686|i386)     echo "i386" ;;
        *)             die "unknown arch for .deb: $(uname -m)" ;;
    esac
}
