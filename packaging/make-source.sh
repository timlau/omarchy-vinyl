#!/bin/bash
# Regenerate the source archive from the app repository and refresh its checksum.
set -euo pipefail

here="$(cd "$(dirname "$0")" && pwd)"
repo="${1:-$here/..}"
version="$(sed -n 's/^pkgver=//p' "$here/PKGBUILD")"

if ! git -C "$repo" diff --quiet HEAD --; then
  echo "warning: the archive is committed HEAD; uncommitted changes are not included" >&2
fi

archive="$here/omarchy-vinyl-$version.tar.gz"

# Leave packaging/ out of the archive: its checksum must not depend on itself.
git -C "$repo" archive --format=tar.gz \
  --prefix="omarchy-vinyl-$version/" \
  -o "$archive" HEAD -- . ':(exclude)packaging'

printf 'wrote %s\n' "$archive"
sha256sum "$archive"
