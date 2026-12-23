#!/bin/bash
# Prepare toolchains for build/build.sh.  Everything downloaded goes to
# <repo>/buildtoolchains (gitignored); nothing is added to the repository.
#   - proton-clang (LLVM 15 / clang 15.0.0 build used for 2t57..2t80)
#   - system packages: dtc, zstd, gcc/make, python3, patch, bc, bison, flex, ...
set -euo pipefail
REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BT="$REPO/buildtoolchains"
mkdir -p "$BT"

if [ -x "$BT/proton-clang/bin/clang" ]; then
  echo "pre-build: proton-clang already present: $("$BT/proton-clang/bin/clang" --version | head -1)"
else
  echo "pre-build: cloning proton-clang -> $BT/proton-clang"
  # upstream source used on the build server (gitlab mirror of kdrag0n/proton-clang)
  git clone --depth=1 https://gitlab.com/LeCmnGend/proton-clang.git "$BT/proton-clang"
fi

need=()
for t in dtc zstd gcc make ld python3 patch bc bison flex; do
  command -v "$t" >/dev/null 2>&1 || need+=("$t")
done
if [ "${#need[@]}" -ne 0 ]; then
  echo "pre-build: missing system tools: ${need[*]}"
  if command -v apt-get >/dev/null 2>&1; then
    SUDO=""
    [ "$(id -u)" -eq 0 ] || SUDO="sudo"
    $SUDO apt-get update
    $SUDO apt-get install -y device-tree-compiler zstd build-essential bc bison flex \
      libssl-dev libelf-dev python3 patch
  else
    echo "pre-build: please install the missing tools manually (see README.md)" >&2
    exit 1
  fi
fi
echo "pre-build: OK"
