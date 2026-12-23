#!/bin/bash
# Incremental build: keep src/targets and the kbuild OUT tree; `make` only
# rebuilds changed objects, then post-build + ramdisk zstd + boot pack run again.
# Usage: bash build/build_incre.sh
export INCREMENTAL=1
exec bash "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/build.sh" "$@"
