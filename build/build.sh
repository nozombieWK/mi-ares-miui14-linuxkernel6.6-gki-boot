#!/bin/bash
# Full build: kernel + modules from src -> src/targets -> post-build -> boot_a.img
#
# Usage (from the repository root):   bash build/build.sh
# First run:                          bash build/pre-build.sh   (toolchains, gitignored)
#
# Tag state: master@2t79 -> RPO=0 + 2t79 LED + alpha DRM source;
#            master@2t80 -> RPO=1 + 2t80 LED + 2t80 DRM(+trace) source.
# The RPO bit is picked from the checked-out tag (2t79 -> 0, otherwise 1) and
# exposed to post-build as $RPO.
set -euo pipefail
REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
SRC="$REPO/src"
KD="$SRC/android_kernel_modules_oplus_mt6893"
TARGETS="$SRC/targets"
export REPO SRC KD TARGETS
INCREMENTAL="${INCREMENTAL:-0}"

TAG="$(git -C "$REPO" describe --tags --exact-match 2>/dev/null || true)"
case "$TAG" in
  2t79) export RPO=0 ;;
  2t80) export RPO=1 ;;
  *)    export RPO=1; echo "build.sh: tag='${TAG:-none}' (not 2t79/2t80) - defaulting RPO=1 (2t80 state)" ;;
esac
echo "build.sh: tag=${TAG:-none} RPO=$RPO incremental=$INCREMENTAL"

# ---------------------------------------------------------------------------
# Environment (inlined from the old kernel/build/full_env.sh; toolchains come
# from <repo>/buildtoolchains installed by build/pre-build.sh).
# ---------------------------------------------------------------------------
export TZ=UTC LC_ALL=C SOURCE_DATE_EPOCH=0
export KBUILD_BUILD_TIMESTAMP='Wed Dec 16 16:05:20 UTC 2026'
export KBUILD_BUILD_USER=build-user KBUILD_BUILD_HOST=build-host KBUILD_BUILD_VERSION=1
export ARCH=arm64
export ROOT="$KD/kernel"
export NDK_DIR="$ROOT/prebuilts/ndk-r26"
export USERCFLAGS="--target=aarch64-linux-android31 --sysroot=$NDK_DIR/toolchains/llvm/prebuilt/linux-x86_64/sysroot -Wno-unused-function "
export USERLDFLAGS="-fuse-ld=lld --rtlib=compiler-rt --target=aarch64-linux-android31 --sysroot=$NDK_DIR/toolchains/llvm/prebuilt/linux-x86_64/sysroot "
export KCFLAGS='-D__ANDROID_COMMON_KERNEL__'
export HOSTCFLAGS="--sysroot=/ -I$ROOT/prebuilts/kernel-build-tools/linux-x86/include"
export HOSTLDFLAGS="--sysroot=/ -L $ROOT/prebuilts/kernel-build-tools/linux-x86/lib64"
export DEVICE_MODULES_REL_DIR='../kernel/kernel_device_modules-6.6'
export DEVICE_MODULES_PATH='$(srctree)/$(DEVICE_MODULES_REL_DIR)'
export DEVCIE_MODULES_INCLUDE='-I$(DEVICE_MODULES_PATH)/include'
export PATH="$REPO/buildtoolchains/proton-clang/bin:$ROOT/kernel_device_modules-6.6/tools/build:$ROOT/prebuilts/kernel-build-tools/linux-x86/bin:$ROOT/prebuilts/build-tools/linux-x86/bin:$ROOT/prebuilts/build-tools/path/linux-x86:$ROOT/../prebuilts/perl/linux-x86/bin:$ROOT/build/kernel/build-tools/path/linux-x86:/usr/bin:/bin"
export LD_LIBRARY_PATH="$ROOT/prebuilts/kernel-build-tools/linux-x86/lib64"
export OUT="$TARGETS/kbuild/kernel-6.6"
export MAKE_ARGS="O=$OUT LLVM=1 HOSTCC=gcc HOSTCXX=g++ DEPMOD=depmod DTC=/usr/bin/dtc KCONFIG_EXT_PREFIX=../kernel/kernel_device_modules-6.6/"

SYMVERS="$SRC/non-closeSourceTargets/symvers"
export KBUILD_EXTRA_SYMBOLS="$SYMVERS/r186_extra_clean.symvers $SYMVERS/extra_drm_helpers.symvers $SYMVERS/extra_module_exports.symvers"

if [ ! -x "$REPO/buildtoolchains/proton-clang/bin/clang" ]; then
  echo "build.sh: toolchain missing - run 'bash build/pre-build.sh' first" >&2
  exit 1
fi

if [ "$INCREMENTAL" != 1 ]; then
  echo "build.sh: full build - removing $TARGETS"
  rm -rf "$TARGETS"
fi
mkdir -p "$TARGETS/kernel" "$TARGETS/modules" "$OUT"
if [ ! -f "$OUT/.config" ]; then
  cp "$SRC/non-closeSourceTargets/kernel.config" "$OUT/.config"
fi

cd "$ROOT/kernel-6.6"

# ---------------------------------------------------------------------------
# 1) kernel: Image + Image.gz (2t57 source state; ~50 s incremental)
# ---------------------------------------------------------------------------
echo "== [1/5] kernel build"
make -j"$(nproc)" $MAKE_ARGS PAHOLE_FLAGS=--btf_gen_floats \
  KCFLAGS="-Wno-error=misleading-indentation" Image Image.gz modules
cp "$OUT/arch/arm64/boot/Image.gz" "$TARGETS/kernel/Image.gz"
sha256sum "$TARGETS/kernel/Image.gz"

# ---------------------------------------------------------------------------
# 2) modules: leds-mtk (2t79/2t80 source) and mediatek-drm (alpha / +2t80 trace)
# ---------------------------------------------------------------------------
echo "== [2/5] module builds"
D="$KD/kernel/kernel_device_modules-6.6"
MODKCFLAGS="-D__ANDROID_COMMON_KERNEL__ -I$D/include -I$D/include/uapi -I$D/drivers/misc/mediatek/include -I$D/drivers/misc/mediatek/include/mt-plat"
make -j"$(nproc)" $MAKE_ARGS KCFLAGS="$MODKCFLAGS" \
  M=../kernel/kernel_device_modules-6.6/drivers/leds \
  CONFIG_LEDS_MTK=m CONFIG_LEDS_MTK_DISP=m CONFIG_LEDS_CLASS_FLASH=n \
  CONFIG_DEVICE_MODULES_LEDS_MT6370_FLASH=n CONFIG_LEDS_MT6379=n \
  CONFIG_DEVICE_MODULES_LEDS_MT6360=n CONFIG_LEDS_MT6362=n \
  CONFIG_LEDS_REGULATOR_VIBRATOR=n CONFIG_LEDS_MTK_PWM=n modules
MODOUT="$TARGETS/kbuild/kernel/kernel_device_modules-6.6"
cp "$MODOUT/drivers/leds/leds-mtk.ko" "$TARGETS/modules/leds-mtk.ko"
make -j"$(nproc)" $MAKE_ARGS KCFLAGS="$MODKCFLAGS" \
  M=../kernel/kernel_device_modules-6.6/drivers/gpu/drm/mediatek/mediatek_v2 modules
cp "$MODOUT/drivers/gpu/drm/mediatek/mediatek_v2/mediatek-drm.ko" "$TARGETS/modules/mediatek-drm.ko"
sha256sum "$TARGETS/modules/leds-mtk.ko" "$TARGETS/modules/mediatek-drm.ko"

# ---------------------------------------------------------------------------
# 2b) out-of-tree modules whose source lives in src/out-of-tree (ported from
#     the 4.14 BSP or written for this project).  Built from a copy under
#     $TARGETS/oot so no build output lands in the source tree.
# ---------------------------------------------------------------------------
echo "== [2b/5] out-of-tree module builds"
OOT="$TARGETS/oot"
rm -rf "$OOT"; mkdir -p "$OOT"
cp -a "$SRC/out-of-tree/." "$OOT/"
OOTBASE="-D__ANDROID_COMMON_KERNEL__ -I$D/include -I$D/include/uapi -I$D/drivers/misc/mediatek/include -I$D/drivers/misc/mediatek/include/mt-plat"
OOTMTK="$OOTBASE -DMTK_PULL_SET_RSEL_MAX=207"
build_oot() {
  local dir="$1" kc="$2"
  echo "-- oot: $dir"
  make -j"$(nproc)" $MAKE_ARGS KCFLAGS="$kc" KBUILD_EXTRA_SYMBOLS="$SYMVERS/r186_extra_clean.symvers" \
    M="$OOT/$dir" modules
  cp "$OOT/$dir"/*.ko "$TARGETS/modules/"
}
build_oot charger   "$OOTBASE -I$D/drivers/power/supply"
build_oot gk        "$OOTMTK"
build_oot aw1       "$OOTMTK"
build_oot fpc1022   "$OOTMTK"
build_oot mcstub    "$OOTMTK -I$D/drivers/tee/gud/610/MobiCoreDriver/public"
build_oot k10       "$OOTBASE"
build_oot rkglog    "-D__ANDROID_COMMON_KERNEL__ -I$D/include -I$D/include/uapi"
build_oot boottimer "-D__ANDROID_COMMON_KERNEL__ -I$D/include -I$D/include/uapi"
# restored 2t80-version sources for 3 in-tree modules (the shipped tree source
# had drifted; these older copies are the ones that produce the 2t80 .ko):
build_oot hangdet   "$OOTBASE"
build_oot irtx      "$OOTMTK"
build_oot mt6360    "$OOTBASE -I$D/drivers/power/supply"
sha256sum "$TARGETS/modules/"*.ko

cd "$REPO"
# ---------------------------------------------------------------------------
# 3) post-build: every *.py under build/post-build, in name order
# ---------------------------------------------------------------------------
echo "== [3/5] post-build scripts"
for f in "$REPO"/build/post-build/*.py; do
  echo "-- $(basename "$f")"
  TARGETS="$TARGETS" RPO="$RPO" REPO="$REPO" python3 -u "$f"
done

# ---------------------------------------------------------------------------
# 4) ramdisk zstd (done here, as required)
# ---------------------------------------------------------------------------
echo "== [4/5] ramdisk zstd"
zstd -19 -T0 -q -f "$TARGETS/ramdisk.cpio" -o "$TARGETS/ramdisk.zst"
sha256sum "$TARGETS/ramdisk.zst"

# ---------------------------------------------------------------------------
# 5) pack boot_a.img (same layout as tools/repack_boot.py)
# ---------------------------------------------------------------------------
echo "== [5/5] pack boot_a.img"
python3 - "$TARGETS" "$REPO" <<'PY'
import struct, sys
from pathlib import Path

t = Path(sys.argv[1]); repo = Path(sys.argv[2])
nt = repo / "src" / "non-closeSourceTargets"
page = 2048
def align(n, p=page): return (n + p - 1) // p * p

kernel = (t / "kernel" / "Image.gz.nottty0").read_bytes()
ramdisk = (t / "ramdisk.zst").read_bytes()
dtb = (t / "dtb.dtb").read_bytes()

hdr = bytearray((nt / "boot_header_template.bin").read_bytes())
assert len(hdr) == page and hdr[:8] == b"ANDROID!"
assert struct.unpack_from("<I", hdr, 36)[0] == page and struct.unpack_from("<I", hdr, 40)[0] == 2
struct.pack_into("<I", hdr, 8, len(kernel))
struct.pack_into("<I", hdr, 16, len(ramdisk))
struct.pack_into("<I", hdr, 24, 0)
struct.pack_into("<I", hdr, 1648, len(dtb))

out = bytearray(hdr)
for sec in (kernel, ramdisk, dtb):
    out += b"\0" * (align(len(out)) - len(out))
    out += sec
out += b"\0" * (align(len(out)) - len(out))
orig_size = len(out)
vbmeta_off = align(orig_size, 4096)
out += b"\0" * (vbmeta_off - len(out))
tail = (nt / "avb_tail.bin").read_bytes()
out += tail
out += b"\0" * (134217728 - len(out))
footer = bytearray((nt / "avb_footer_template.bin").read_bytes())
assert footer[:4] == b"AVBf"
struct.pack_into(">Q", footer, 12, orig_size)
struct.pack_into(">Q", footer, 20, vbmeta_off)
struct.pack_into(">Q", footer, 28, len(tail))
out[-64:] = footer
dst = t / "boot_a.img"
dst.write_bytes(bytes(out))
import hashlib
print(f"boot_a.img: {len(out)} B  kernel={len(kernel)} ramdisk={len(ramdisk)} dtb={len(dtb)} orig_size={orig_size} vbmeta_off={vbmeta_off}")
print("boot_a.img sha256:", hashlib.sha256(out).hexdigest())
PY
echo "DONE: $TARGETS/boot_a.img"
