#!/bin/bash
# Environment matching the R140 full GKI build (build/build.sh + build.config.* +
# _setup_env.sh), relevant for a byte-identical Image rebuild.
export TZ=UTC
export LC_ALL=C
export SOURCE_DATE_EPOCH=0
export KBUILD_BUILD_TIMESTAMP='Wed Dec 16 16:05:20 UTC 2026'
export KBUILD_BUILD_USER=build-user
export KBUILD_BUILD_HOST=build-host
export KBUILD_BUILD_VERSION=1
export ARCH=arm64

ROOT=$HOME/src/android_kernel_modules_oplus_mt6893/kernel
export ROOT
NDK_DIR=$ROOT/prebuilts/ndk-r26
export NDK_DIR
export USERCFLAGS="--target=aarch64-linux-android31 --sysroot=$NDK_DIR/toolchains/llvm/prebuilt/linux-x86_64/sysroot -Wno-unused-function "
export USERLDFLAGS="-fuse-ld=lld --rtlib=compiler-rt --target=aarch64-linux-android31 --sysroot=$NDK_DIR/toolchains/llvm/prebuilt/linux-x86_64/sysroot "
export KCFLAGS='-D__ANDROID_COMMON_KERNEL__'
export HOSTCFLAGS="--sysroot=/ -I$ROOT/prebuilts/kernel-build-tools/linux-x86/include"
export HOSTLDFLAGS="--sysroot=/ -L $ROOT/prebuilts/kernel-build-tools/linux-x86/lib64"
export DEVICE_MODULES_REL_DIR='../kernel/kernel_device_modules-6.6'
export DEVICE_MODULES_PATH='$(srctree)/$(DEVICE_MODULES_REL_DIR)'
export DEVCIE_MODULES_INCLUDE='-I$(DEVICE_MODULES_PATH)/include'
export PATH="$HOME/toolchains/proton-clang/bin:$ROOT/kernel_device_modules-6.6/tools/build:$ROOT/prebuilts/kernel-build-tools/linux-x86/bin:$ROOT/prebuilts/build-tools/linux-x86/bin:$ROOT/prebuilts/build-tools/path/linux-x86:$ROOT/../prebuilts/perl/linux-x86/bin:$ROOT/build/kernel/build-tools/path/linux-x86:/usr/bin:/bin"
export LD_LIBRARY_PATH="$ROOT/prebuilts/kernel-build-tools/linux-x86/lib64"
OUT=$HOME/build/mods-out/gki_kernel/kernel-6.6
export OUT
MAKE_ARGS="O=$OUT LLVM=1 HOSTCC=gcc HOSTCXX=g++ DEPMOD=depmod DTC=/usr/bin/dtc KCONFIG_EXT_PREFIX=../kernel/kernel_device_modules-6.6/"
export MAKE_ARGS
