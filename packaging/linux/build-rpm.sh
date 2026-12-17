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

# RPM version tags may not contain hyphens (a '-' is the Name-Version
# separator). Tags like v1.0-beta.1 would otherwise fail rpmbuild --
# underscores are legal and read the same.
RPM_VERSION="$(echo "$VERSION" | tr '-' '_')"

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
    --define "version $RPM_VERSION" \
    --define "changelogdate $(date -u '+%a %b %d %Y')"

RPM="$(find "$TOPDIR/RPMS" -name 'mousiki-*.rpm' | head -1)"
[ -n "$RPM" ] || die "rpmbuild produced no rpm"

mkdir -p "$REPO_ROOT/dist"
DEST="$REPO_ROOT/dist/$(basename "$RPM")"
cp "$RPM" "$DEST"
log "built: $DEST"
