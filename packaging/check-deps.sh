#!/bin/sh
# Check runtime dependencies of the packaged WCAS binaries and plugin.
set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
missing=0

check_elf() {
    file=$1
    [ -e "$file" ] || return 0
    if ! command -v ldd >/dev/null 2>&1; then
        echo "ldd not found; cannot check $file"
        return 0
    fi
    out=$(ldd "$file" 2>/dev/null | grep 'not found' || true)
    if [ -n "$out" ]; then
        echo "[missing] $file"
        printf '%s\n' "$out" | sed 's/^/    /'
        missing=1
    fi
}

echo "== WCAS runtime =="
for file in \
    "$ROOT/wcas/bin/wcasrun" \
    "$ROOT/wcas/bin/wcasctl" \
    "$ROOT"/wcas/lib/*.so* \
    "$ROOT"/wcas/libexec/*; do
    check_elf "$file"
done

echo "== MaaMITM plugin =="
# libMaaFramework.so is provided by the MaaFramework host/UI, not by this package.
if [ -e "$ROOT/controllers/libwcas_maa_controller.so" ] && command -v ldd >/dev/null 2>&1; then
    out=$(ldd "$ROOT/controllers/libwcas_maa_controller.so" 2>/dev/null | grep 'not found' || true)
    if [ -n "$out" ]; then
        echo "[note] controller plugin has unresolved host libraries:"
        printf '%s\n' "$out" | sed 's/^/    /'
        echo "       libMaaFramework.so must be loaded by the MaaFramework host."
    fi
fi

echo "== environment =="
[ -n "${XDG_RUNTIME_DIR:-}" ] && echo "XDG_RUNTIME_DIR=$XDG_RUNTIME_DIR" || echo "[warn] XDG_RUNTIME_DIR is not set"
[ -n "${WAYLAND_DISPLAY:-}" ] && echo "WAYLAND_DISPLAY=$WAYLAND_DISPLAY" || echo "[warn] WAYLAND_DISPLAY is not set"
if command -v umu-run >/dev/null 2>&1; then
    echo "umu-run=$(command -v umu-run)"
else
    echo "[warn] umu-run not found (needed for Proton/.exe profiles)"
fi

if [ "$missing" -ne 0 ]; then
    echo
    echo "Missing libraries detected. Install the distribution packages that provide them."
    exit 1
fi

echo
echo "OK: no missing shared libraries in the packaged WCAS runtime."
