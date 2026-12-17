#!/usr/bin/env bash
# Builds a .rpm for Fedora/RHEL/Alma/Rocky/SUSE etc.
# Output: dist/mousiki_<version>_<arch>.rpm (or build/RPMS/... via rpmbuild)
#
# Needs: rpm-build, cmake, gcc-c++, libcurl-devel, zlib-devel (build host).
# On Fedora:  sudo dnf install rpm-build cmake gcc-c++ libcurl-devel zlib-devel
#
# Usage: ./packaging/linux/build-rpm.sh   (override version: VERSION=1.2.3 ./...)

set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
source "$HERE/common.sh"

command -v rpmbuild > /dev/null || die "rpmbuild not found -- install the rpm-build package"

VERSION="$(resolve_version)"
[ -n "$VERSION" ] || die "could not resolve a version (set VERSION=x.y.z)"
ARCH="$(uname -m)"

log "version: $VERSION  arch: $ARCH"

STAGE="$HERE/.rpm-stage"
stage_tree "$STAGE" > /dev/null

TOPDIR="$HERE/.rpm-topdir"
rm -rf "$TOPDIR"
mkdir -p "$TOPDIR"/{BUILD,RPMS,SOURCES,SPECS,SRPMS}

rpmbuild -bb "$HERE/mousiki.spec" \
    --target "$ARCH" \
    --define "_topdir $TOPDIR" \
    --define "_stagedir $STAGE" \
    --define "version $VERSION" \
    --define "changelogdate $(date -u '+%a %b %d %Y')"

RPM="$(find "$TOPDIR/RPMS" -name 'mousiki-*.rpm' | head -1)"
[ -n "$RPM" ] || die "rpmbuild produced no rpm"

mkdir -p "$REPO_ROOT/dist"
DEST="$REPO_ROOT/dist/$(basename "$RPM")"
cp "$RPM" "$DEST"
log "built: $DEST"
