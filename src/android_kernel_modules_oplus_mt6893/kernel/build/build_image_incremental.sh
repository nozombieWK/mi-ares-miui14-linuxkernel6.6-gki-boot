#!/bin/bash
# Verified incremental GKI Image build.
# (Byte-identical to the full build when env + config match exactly.)
#
# Usage:  bash build/build_image_incremental.sh
#
# - Sources build/full_env.sh (exact full-build env).
# - Ensures $OUT/.config equals the full-build GKI config (dist/.config).
# - Runs make Image Image.gz with -j$(nproc) (multi-threaded clang).
# - Writes the FULL build log to build/image_incremental.log (same directory
#   as this script and build.sh) via tee, so the log is always available
#   even if the build fails partway (no need to rebuild to capture it).
# - Compares the result to dist/Image.gz and prints sha256 hashes.
#
# NOTE: KBUILD_BUILD_TIMESTAMP is pinned in full_env.sh to the R140 full build.
# For a NEW full build, update it (from the build log / linux_banner), refresh
# dist/.config, then re-run; hashes should match the new full Image.gz.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
source "$HERE/full_env.sh"

KOUT="$OUT"
DIST="$HOME/build/mods-out/dist"
LOG="${LOG:-$HERE/image_incremental.log}"
echo "[inc] log -> $LOG"

if ! cmp -s "$DIST/.config" "$KOUT/.config"; then
  echo "[inc] restoring full-build .config -> $KOUT/.config"
  cp -p "$DIST/.config" "$KOUT/.config"
fi

cd "$ROOT/kernel-6.6"
echo "[inc] make -j$(nproc) Image Image.gz  (KBUILD_BUILD_TIMESTAMP='$KBUILD_BUILD_TIMESTAMP')"
set +e
make -j"$(nproc)" $MAKE_ARGS PAHOLE_FLAGS=--btf_gen_floats Image Image.gz 2>&1 | tee "$LOG"
rc=${PIPESTATUS[0]}
set -e
echo "[inc] make rc=$rc"

echo "[inc] hashes:"
sha256sum "$KOUT/arch/arm64/boot/Image" "$KOUT/arch/arm64/boot/Image.gz" "$DIST/Image.gz" 2>/dev/null || true
if cmp -s "$KOUT/arch/arm64/boot/Image.gz" "$DIST/Image.gz"; then
  echo "[inc] IDENTICAL to full build dist/Image.gz"
else
  echo "[inc] DIFFERS from full build dist/Image.gz  (expected if you changed the kernel/config)"
fi
exit $rc
