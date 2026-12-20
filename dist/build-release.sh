#!/bin/zsh
# Build the release bundle install.sh downloads: dist/bfme-macos-<tag>.tar.xz
#
#   dist/build-release.sh <tag> <wine build tree>
#
# The Wine build tree is wine-11.17 with patches/0001-0003 applied, configured
# as in README.md. Needs (Homebrew): cmake, mingw-w64, and the x86_64 support
# libraries (freetype, gnutls, MoltenVK, SDL) in ./deps-x86_64/lib.
#
# The bundle holds:
#   wine/   the Wine runtime (make install-lib) plus deps/
#   app/    bfme, bfme-config.sh, config/, helpers, and x87sidecar v1.9.1 + our patches
set -eu
TAG="${1:?usage: build-release.sh <tag> <wine build tree>}"
BUILD="${2:?usage: build-release.sh <tag> <wine build tree>}"
ROOT="${0:A:h:h}"
X87SIDECAR_REF=v1.9.1
STAGE=$(mktemp -d -t bfme-release)
trap 'rm -rf "$STAGE"' EXIT
die() { echo "FATAL: $*" >&2; exit 1; }

[ -x "$BUILD/loader/wine" ] || die "no Wine build tree at $BUILD"
[ -d "$ROOT/deps-x86_64/lib" ] || die "no $ROOT/deps-x86_64/lib"

echo "==> Wine runtime"
make -C "$BUILD" -j"$(sysctl -n hw.ncpu)" install-lib DESTDIR="$STAGE/install" >/dev/null || die "make install-lib failed"
mkdir -p "$STAGE/bfme-macos/wine"
mv "$STAGE"/install/usr/local/{bin,lib,share} "$STAGE/bfme-macos/wine/"
# -L: deps-x86_64, or the libraries in it, may be symlinks to somewhere that only
# exists on this Mac.
cp -RL "$ROOT/deps-x86_64" "$STAGE/bfme-macos/wine/deps"
# Unstripped PE objects carry mingw DWARF: 1.5 GB -> 440 MB.
find "$STAGE/bfme-macos/wine" \( -name '*.dll' -o -name '*.exe' \) -print0 \
  | xargs -0 -P "$(sysctl -n hw.ncpu)" -n 20 x86_64-w64-mingw32-strip 2>/dev/null || true
find "$STAGE/bfme-macos/wine" -name '*.so' -print0 | xargs -0 -n 20 strip -x 2>/dev/null || true
strip -x "$STAGE"/bfme-macos/wine/bin/* 2>/dev/null || true

echo "==> x87sidecar $X87SIDECAR_REF"
git clone -q https://github.com/athei/x87sidecar.git "$STAGE/x87sidecar"
git -C "$STAGE/x87sidecar" checkout -q "$X87SIDECAR_REF"
for p in "$ROOT"/patches/x87sidecar-*.patch; do git -C "$STAGE/x87sidecar" apply "$p" || die "$p does not apply"; done
cmake -S "$STAGE/x87sidecar" -B "$STAGE/x87sidecar/build" -DCMAKE_BUILD_TYPE=Release >/dev/null || die "cmake configure failed"
cmake --build "$STAGE/x87sidecar/build" -j"$(sysctl -n hw.ncpu)" --target x87sidecar >/dev/null || die "x87sidecar build failed"

echo "==> app"
APP="$STAGE/bfme-macos/app"
mkdir -p "$APP"
cp "$ROOT/bfme" "$ROOT/bfme-config.sh" "$ROOT/helpers/make-icons.py" "$APP/"
cp -R "$ROOT/config" "$APP/config"
rm -f "$APP/config/mkregion.py"
cp "$STAGE/x87sidecar/build/bin/x87sidecar" "$APP/x87sidecar"
x86_64-w64-mingw32-gcc -O2 -o "$APP/movewin.exe" "$ROOT/helpers/movewin.c" || die "movewin build failed"
# 32-bit, so its doubles are x87: it measures the JIT the game uses.
i686-w64-mingw32-gcc -O2 -o "$APP/x87bench.exe" "$ROOT/helpers/x87bench.c" || die "x87bench build failed"
chmod +x "$APP/bfme"
print -r -- "$TAG" > "$STAGE/bfme-macos/VERSION"

echo "==> checks"
# The benchmark below runs on this Mac, so it cannot see either of these.
[ -z "$(find "$STAGE/bfme-macos" -type l -lname '/*')" ] || die "the bundle has symlinks to absolute paths: $(find "$STAGE/bfme-macos" -type l -lname '/*')"
for lib in libfreetype.6 libgnutls.30 libMoltenVK libSDL2-2.0.0; do
  [ -f "$STAGE/bfme-macos/wine/deps/lib/$lib.dylib" ] || die "wine/deps/lib/$lib.dylib is missing from the bundle"
done
# A weak import is a function newer than the deployment target. Wine calls it
# without checking, so on a macOS that lacks it that is a jump to NULL. The
# OpenCL ones are old functions and exist everywhere.
WEAK=$(for f in "$STAGE"/bfme-macos/wine/lib/wine/x86_64-unix/*.so "$STAGE/bfme-macos/wine/bin/wineserver"; do
         nm -m "$f" 2>/dev/null | awk -v f="${f:t}" '/\(undefined\) weak external/ && !/\(from OpenCL\)/ { print "  " f ": " $4 }'
       done)
[ -z "$WEAK" ] || die "Wine would crash on older macOS versions, which lack these functions (see RELEASING.md):
$WEAK"
# The x87 JIT fails silently: the sidecar starts and accelerates nothing.
bench() {
  env WINEPREFIX="$STAGE/prefix" WINEDEBUG=-all DYLD_LIBRARY_PATH="$STAGE/bfme-macos/wine/deps/lib" \
    ${1:+ROSETTA_X87_PATH=$APP/x87sidecar} "$STAGE/bfme-macos/wine/lib/wine/x86_64-unix/wine" \
    "$APP/x87bench.exe" "$2" 2>/dev/null | sed -n 's/.*(\([0-9.]*\) Miter.*/\1/p'
}
JIT=$(bench 1 20000000); NOJIT=$(bench "" 5000000)
[ -n "$JIT" ] && [ -n "$NOJIT" ] || die "could not run the x87 benchmark in the bundle"
echo "  x87: $JIT Miter/s with the JIT, $NOJIT without"
awk -v a="$JIT" -v b="$NOJIT" 'BEGIN{ exit (a / b < 3) }' || die "the x87 JIT does not work in this bundle"

OUT="$ROOT/dist/bfme-macos-$TAG.tar.xz"
rm -f "$OUT"
tar -C "$STAGE" -cJf "$OUT" bfme-macos
shasum -a 256 "$OUT" | awk '{print $1}' > "$OUT.sha256"
echo "$OUT  $(du -h "$OUT" | cut -f1)  sha256 $(cat "$OUT.sha256")"
