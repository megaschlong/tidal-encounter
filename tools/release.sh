#!/bin/sh
# Builds the KDE Store package (artifacts/tidal-encounter-<version>.zip) with the
# simulation plugin compiled against an old Qt and glibc, so it loads on any
# Plasma 6 desktop. Needs Docker; the first run downloads Ubuntu 24.04 and Qt 6.6.
set -eu
here=$(cd "$(dirname "$0")/.." && pwd)
image=tidal-encounter-release
docker build -t "$image" "$here/tools/release"
mkdir -p "$here/artifacts"
# Build only from files git tracks or would track (ignored build output and
# stray local files stay out of the package).
git -C "$here" ls-files -co --exclude-standard > "$here/artifacts/.release-files"
docker run --rm -u "$(id -u):$(id -g)" \
    -v "$here:/src:ro" -v "$here/artifacts:/out" \
    "$image" sh /src/tools/release/build.sh
