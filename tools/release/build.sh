#!/bin/sh
# Runs inside the release container: /src is the source tree (read-only), /out
# receives the store package, and /out/.release-files lists the files to build
# from (what git tracks or would track, so stray local files never ship).
# See tools/release.sh.
set -eu
work=/tmp/work
rm -rf "$work" && mkdir -p "$work"
cd /src
tar -cf - -T /out/.release-files | tar -xf - -C "$work"

cmake -S "$work" -B "$work/build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_PREFIX_PATH="$QT_PREFIX" -DCMAKE_SKIP_RPATH=ON -DCMAKE_SHARED_LINKER_FLAGS=-Wl,--as-needed >/dev/null
cmake --build "$work/build" --target galaxysimplugin galaxy-sky-shader

so="$work/package/contents/ui/sim/libgalaxysimplugin.so"
strip --strip-unneeded "$so"

version=$(sed -n 's/.*"Version": *"\([^"]*\)".*/\1/p' "$work/package/metadata.json")
name="tidal-encounter-$version"
stage="$work/stage"
mkdir -p "$stage"
cp -r "$work/package/." "$stage/"
cp "$work/LICENSE" "$stage/"
rm -f "/out/$name.zip" /out/.release-files
(cd "$stage" && zip -qr -X "/out/$name.zip" .)

echo "== $name.zip"
unzip -l "/out/$name.zip"
echo "== what the plugin needs from the system"
echo "runpath: $(objdump -p "$so" | awk '/RUNPATH|RPATH/{print $2}')"
echo "libraries: $(objdump -p "$so" | awk '/NEEDED/{print $2}' | tr '\n' ' ')"
for v in GLIBC_ GLIBCXX_ CXXABI_ Qt_6; do
    printf '%-9s newest: %s\n' "$v" "$(objdump -T "$so" | grep -oE "\b${v}[0-9.]*" | sort -uV | tail -1)"
done
