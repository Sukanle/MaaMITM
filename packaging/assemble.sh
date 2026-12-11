#!/usr/bin/env bash
#
# Assemble the thin MaaMITM(WCAS) release package.
#
# Prerequisites:
#   - MaaMITM is configured and built in $MAA_BUILD
#   - WCAS is built in $WCAS_BUILD
#   - patchelf is installed
#
# Usage:
#   packaging/assemble.sh
#   WCAS_DIR=~/Code/WCAS MAA_BUILD=./build packaging/assemble.sh
#
set -euo pipefail

ROOT=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
WCAS_DIR=${WCAS_DIR:-"$ROOT/../WCAS"}
WCAS_BUILD=${WCAS_BUILD:-"$WCAS_DIR/build/Release"}
MAA_BUILD=${MAA_BUILD:-"$ROOT/build"}
VERSION=${VERSION:-"0.2.0"}
DIST_DIR=${DIST_DIR:-"$ROOT/dist"}
STAGE="$DIST_DIR/MaaMITM-WCAS"
ARCHIVE="$DIST_DIR/MaaMITM-WCAS-$VERSION.tar.gz"

log() { printf '[package] %s\n' "$*"; }
die() {
    printf '[package] ERROR: %s\n' "$*" >&2
    exit 1
}

require_file() { [ -e "$1" ] || die "missing required file: $1"; }
require_exec() { [ -x "$1" ] || die "missing required executable: $1"; }

log "MaaMITM root : $ROOT"
log "WCAS dir     : $WCAS_DIR"
log "WCAS build   : $WCAS_BUILD"
log "MaaMITM build: $MAA_BUILD"

require_file "$MAA_BUILD/CMakeCache.txt"
require_exec "$WCAS_BUILD/tools/wcasrun"
require_exec "$WCAS_BUILD/tools/wcasctl"
require_file "$WCAS_BUILD/lib/libwcas-core.so"
require_file "$WCAS_BUILD/lib/libwcas-ipc.so"
require_file "$WCAS_BUILD/lib/libwcas-sdm.so"
require_file "$WCAS_BUILD/libdrmtap-build/libdrmtap.so.0.5.5"
require_file "$WCAS_DIR/scripts/wcas/wcasrun.sh"
command -v patchelf >/dev/null 2>&1 || die "patchelf is required (install patchelf)"

rm -rf "$STAGE"
mkdir -p "$STAGE"/{controllers,wcas/{bin,lib,libexec,scripts/wcas,config/games,share},LICENSES}

# ---------------------------------------------------------------------------
# 1. MaaMITM plugin (installed copy has no build-machine RPATH)
# ---------------------------------------------------------------------------
log "installing MaaMITM plugin"
cmake --install "$MAA_BUILD" --prefix "$STAGE" >/dev/null
require_file "$STAGE/controllers/libwcas_maa_controller.so"
# Keep the package's own PI fragment/example, not the older installed fragment.
rm -f "$STAGE/controllers/interface.wcas.example.json"
cp "$ROOT/packaging/wcas.controller.json" "$STAGE/controllers/wcas.controller.json"
cp "$ROOT/packaging/interface.example.json" "$STAGE/interface.example.json"

# ---------------------------------------------------------------------------
# 2. WCAS runtime (thin package: only WCAS-owned libraries)
# ---------------------------------------------------------------------------
log "copying WCAS runtime"
cp "$WCAS_BUILD/tools/wcasrun" "$STAGE/wcas/bin/"
cp "$WCAS_BUILD/tools/wcasctl" "$STAGE/wcas/bin/"
cp -a "$WCAS_BUILD/lib/." "$STAGE/wcas/lib/"
cp "$WCAS_BUILD/libdrmtap-build/libdrmtap.so.0.5.5" "$STAGE/wcas/lib/"
ln -sfn libdrmtap.so.0.5.5 "$STAGE/wcas/lib/libdrmtap.so.0"

# MaaFramework statically links its own Boost, so there is no shared Boost
# runtime to reuse. Bundle the Boost libraries WCAS actually needs (A方案).
boost_libs=$(
    {
        ldd "$WCAS_BUILD/tools/wcasrun"
        ldd "$WCAS_BUILD/tools/wcasctl"
        ldd "$WCAS_BUILD/lib/libwcas-core.so"
        ldd "$WCAS_BUILD/lib/libwcas-ipc.so"
    } 2>/dev/null | awk '/libboost/ { print $3 }' | sort -u
)
if [ -n "$boost_libs" ]; then
    log "bundling Boost runtime libraries"
    while IFS= read -r lib; do
        [ -f "$lib" ] || die "Boost runtime library not found: $lib"
        cp -L "$lib" "$STAGE/wcas/lib/"
        log "  $(basename "$lib")"
    done <<<"$boost_libs"
else
    log "WCAS has no dynamic Boost dependency; skipping Boost bundle"
fi
if [ -x "$WCAS_BUILD/libdrmtap-build/drmtap-helper" ]; then
    cp "$WCAS_BUILD/libdrmtap-build/drmtap-helper" "$STAGE/wcas/libexec/"
fi

for script in \
    wcasrun.sh \
    wcas-launcher-dll-overrides.sh \
    wcas-proton-per-exe-wrapper.sh \
    wcasrun-lutris.sh; do
    if [ -f "$WCAS_DIR/scripts/wcas/$script" ]; then
        cp "$WCAS_DIR/scripts/wcas/$script" "$STAGE/wcas/scripts/wcas/"
    fi
done
chmod +x "$STAGE"/wcas/scripts/wcas/*.sh
cp "$WCAS_DIR/config/games/hypergryph.toml" "$STAGE/wcas/config/games/hypergryph.toml.example"

if [ -f "$WCAS_DIR/build/wcas-launch-helper.exe" ]; then
    cp "$WCAS_DIR/build/wcas-launch-helper.exe" "$STAGE/wcas/share/"
fi

cp "$ROOT/packaging/run-wcas.sh" "$STAGE/wcas/run-wcas.sh"
chmod +x "$STAGE/wcas/run-wcas.sh"
cp "$ROOT/packaging/check-deps.sh" "$STAGE/check-deps.sh"
chmod +x "$STAGE/check-deps.sh"

# ---------------------------------------------------------------------------
# 3. Licenses
# ---------------------------------------------------------------------------
log "copying licenses"
copy_license() {
    src=$1
    dst=$2
    if [ -f "$src" ]; then
        cp "$src" "$STAGE/LICENSES/$dst"
    else
        log "WARN: license not found: $src"
    fi
}
copy_license "$ROOT/LICENSE" "MaaMITM-LICENSE"
copy_license "$ROOT/NOTICE" "MaaMITM-NOTICE"
copy_license "$WCAS_DIR/LICENSE" "WCAS-LICENSE"
copy_license "$WCAS_DIR/NOTICE" "WCAS-NOTICE"
copy_license "$WCAS_DIR/dependencies/ABIX/LICENSE" "ABIX-LICENSE"
copy_license "$WCAS_DIR/dependencies/libdrmtap/LICENSE" "libdrmtap-LICENSE"
copy_license "$ROOT/../MaaFramework/LICENSE.md" "MaaFramework-LICENSE.md"
copy_license "$ROOT/packaging/Boost-LICENSE_1_0.txt" "Boost-LICENSE_1_0.txt"

# ---------------------------------------------------------------------------
# 4. RPATH: $ORIGIN, so the package can move anywhere
# ---------------------------------------------------------------------------
log "patching RPATH"
patchelf --set-rpath '$ORIGIN/../lib' "$STAGE/wcas/bin/wcasrun"
patchelf --set-rpath '$ORIGIN/../lib' "$STAGE/wcas/bin/wcasctl"
while IFS= read -r -d '' file; do
    patchelf --set-rpath '$ORIGIN' "$file"
done < <(find "$STAGE/wcas/lib" -maxdepth 1 -type f -name '*.so*' -print0)

for file in "$STAGE/wcas/bin/wcasrun" "$STAGE/wcas/bin/wcasctl" "$STAGE/wcas/lib/libwcas-core.so"; do
    rpath=$(patchelf --print-rpath "$file")
    case "$rpath" in
        /*) die "absolute RPATH remains in $file: $rpath" ;;
    esac
done

# ---------------------------------------------------------------------------
# 5. Smoke checks
# ---------------------------------------------------------------------------
log "smoke checking packaged binaries"
(
    cd /tmp
    env -u LD_LIBRARY_PATH "$STAGE/wcas/bin/wcasrun" --help >/dev/null
    env -u LD_LIBRARY_PATH "$STAGE/wcas/bin/wcasctl" --help >/dev/null
    env -u LD_LIBRARY_PATH "$STAGE/wcas/run-wcas.sh" --help >/dev/null
)

# ---------------------------------------------------------------------------
# 6. Documentation and archive
# ---------------------------------------------------------------------------
cp "$ROOT/docs/INSTALL.md" "$STAGE/INSTALL.md"
mkdir -p "$DIST_DIR"
tar -C "$DIST_DIR" -czf "$ARCHIVE" "$(basename "$STAGE")"

log "package: $STAGE"
log "archive: $ARCHIVE"
log "next: see $STAGE/INSTALL.md"
