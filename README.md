# mi-ares-miui14-linuxkernel6.6-gki-boot

小米 ares（MIUI 14，Redmi K40 Gaming / M2104K10I）Linux 6.6.30 GKI `boot_a.img` 的可重建仓库。
仓库里有两个 tag，各自可以 rebuild 出与本地 `k15/` 中对应镜像**逻辑等价**的 boot 镜像：

| tag | DTB | leds-mtk | mediatek-drm | 原始 `boot_a.img` sha256 |
|---|---|---|---|---|
| `2t79` | RPO=0 | 2t79 版（chmod 0666 + 周期回写） | 2t76-alpha（无 r80 打点） | `08791e912d3f097249e38234a6c8999671fd6d83db0cdee23dddd3e0547c5786` |
| `2t80` | RPO=1 | 2t80 版 | 2t76-alpha + 2t80 r80 trace | `49d67cb8c94b05bd789d16847ea256409f26427387de63a04c626629c8106bc2` |

两版 kernel 相同：2t57 的 `Image.gz`（构建得 `c6a0da97…`）+ NoTTY0 4 字节补丁（`c587c746…`）。
2t79 与 2t80 的源码差别只有 `leds-mtk.c` 版本、`mediatek_v2` 的 r80 打点（新增 `mtk_r80_frame.c/.h` 等）以及 DTB 的 RPO 位（由 tag 决定）。

**当前 `master`（`abf7313`）** = 2t80 状态 + `src/out-of-tree` 源码与构建（见"源码覆盖"）。tag 仍指向整理时的提交。

## 快速开始

```bash
bash build/pre-build.sh      # 首次：下载 proton-clang 到 buildtoolchains/、装系统依赖
git checkout 2t80            # 或 2t79（tag 对应原始整理状态）
bash build/build.sh          # 全量构建；产物 src/targets/boot_a.img
# 增量：bash build/build_incre.sh
```

- 环境：Ubuntu x86_64（8 核机器全量约 7 分钟），需要能访问 `gitlab.com`（下载 proton-clang）；构建本身不需要访问 github。
- 系统依赖：`git python3 patch zstd dtc gcc make bc bison flex libssl-dev libelf-dev`（`pre-build.sh` 会自动 apt 安装缺失项）。
- 工具链装到 `buildtoolchains/proton-clang`（gitignored）；**不进仓库**。
- `build/build.sh` 从 **仓库根** 或任意目录调用均可（脚本自己定位 repo 根）。

## 目录结构

```
build/
  pre-build.sh           工具链准备（proton-clang → buildtoolchains/，gitignored）
  build.sh               全量构建（清空 src/targets 后重建）
  build_incre.sh         增量构建（复用 src/targets，make 只重编变化部分）
  post-build/            post-build python 脚本（build.sh 自动按文件名顺序全部执行）
    10_kernel_nottty0.py   Image.gz → console=null 4 字节补丁 → gzip（NoTTY0）
    20_dtb.py              stock DTB → dtc → 打 DTS diff → 按 RPO 改 MTK_DRM_OPT_RPO → dtc
    30_ramdisk.py          base ramdisk zst → 解压 → 替换 15 个模块 → ramdisk.cpio
src/
  android_kernel_modules_oplus_mt6893/   整棵 GKI 6.6 源码树（见下）
  out-of-tree/           out-of-tree 模块源码（11 个目录 / 15 个模块，见"源码覆盖"）
  targets/               构建产物（gitignored）：kernel/ modules/ oot/ kbuild/ dtb.dtb
                         ramdisk.cpio ramdisk.zst boot_a.img
  closeSourceTargets/    原厂未 patch 的二进制：stock_dtb.dtb（自 edl/boot.img 提取，201,784 B）
  non-closeSourceTargets/
    twrp_ramdisk_base_2t77.zst   2t77 ramdisk 基座（65,004,839 B，sha256 c516846b…）：TWRP rootfs +
                                 未源码重建的 161 个模块 + modules.load/options 等
    dtb_2t77.dts                 2t77/2t80 DTB 的可读 DTS（diff 不适用时的 fallback）
    kernel.config                2t80 内核编译 .config（281,366 B；从 2t80 内核镜像内嵌 IKCONFIG 提取）
    symvers/                     r186_extra / r186_extra_clean / extra_drm_helpers /
                                 extra_module_exports / extra_supp（模块 modpost 用）
    boot_header_template.bin     2t77 boot header（2048 B，含 cmdline 等固定字段）
    avb_tail.bin / avb_footer_template.bin  AVB vbmeta 尾部 1600 B 与 footer 64 B
```

源码 `src/android_kernel_modules_oplus_mt6893/` 为整棵 GKI 树（`kernel-6.6`、`kernel/kernel_device_modules-6.6`、
`vendor/mediatek/kernel_modules`、`kernel/{build,oplus,prebuilts,tools,vendor}`）；已剔除 `kernel-6.6/out-gki66/`（旧构建产物，gitignored）。
其中包含 2t79/2t80 所需的内核补丁（pwrap fastboot latch、`r_oe_rec`、R-PTL 等）、`leds-mtk` 2t79/2t80 源码、
`mediatek_v2` alpha + r80 打点源码、optee `smc_abi.c` 2t77 版等。

## 源码覆盖（176 个 ramdisk 模块）

原 2t80 ramdisk 有 176 个 `.ko`（3915 个 unique 条目）。本仓库 `build.sh` **从源码构建其中 15 个**：

| 来源 | 模块 |
|---|---|
| in-tree 源码（`kernel_device_modules-6.6`） | `leds-mtk`、`mediatek-drm` |
| `src/out-of-tree/`（原 out-of-tree，10 个；4 个源自 4.14 BSP、6 个本项目新写） | `ares_battery_psy`、`ares_primary_chg`（charger/）、`mi_gamekey`、`ares_pwrkey`（gk/）、`aw2028_led`（aw1/）、`fpc1022`（fpc1022/）、`km2_mcstub`（mcstub/）、`panel-k10-42-02-0a-dsc-cmd`（k10/）、`r_kglog`（rkglog/）、`r_android_timer`（boottimer/） |
| `src/out-of-tree/`（从旧 `~/build` 恢复为 2t80 版本，3 个） | `aee_hangdet`（hangdet/）、`mtk_irtx_pwm`（irtx/）、`mt6360-core`（mt6360/） |

其余 **161 个 `.ko` 不打源码重建**，直接由 `twrp_ramdisk_base_2t77.zst`（2t77 ramdisk）带进来（TWRP rootfs、firmware、
`modules.load/options` 等同样来自该资产）。

源码覆盖的等价性（重建 ramdisk.cpio vs 2t80 原 cpio，在 `master`/`abf7313` 上实测，`build_incre.sh`）：
3915 个条目中 **15 个不同**（即上面 15 个模块），其余 3900 个条目逐字节相同。
15 个里 **12 个代码段逐字节相同**（`.text/.rodata/.data/.init.text/__versions`，大小差异只来自 DWARF 路径）；
3 个 `.text` 与 2t80 略有差异：`mi_gamekey`（3864→3924）、`r_android_timer`（8212→8224）、`r_kglog`（1356→1388）——
为编译期 config/源码版本漂移，尚未复原到 2t80 的精确版本。

尚未恢复源码为 2t80 版本的模块（仍走 base ramdisk）：`focaltech_touch`（`~/build/disp_port/fts_spi` 候选源码可 build
但 `.text` 43176 vs 43304、`__versions` 不同）、`clk-mt6893-pg`（候选源在 `~/build/wifi/2t71/clkpg_build/src/`，未接入）、
`phy-mtk-tphy`、`ufs-mediatek-mod`、`snd-soc-mtk-common`、`snd-soc-cs35l41`、`mtk_gpufreq_mt6893`、`CPU_DVFS`（未找到匹配源/备份）。

## build.sh 干了什么

1. 内联原先 `kernel/build/full_env.sh` 的环境（`ROOT=<repo>/src/android_kernel_modules_oplus_mt6893/kernel`、
   `OUT=src/targets/kbuild/kernel-6.6`、`PATH` 指向 `buildtoolchains/proton-clang/bin` 等）。
2. 内核：`make -j$(nproc) $MAKE_ARGS PAHOLE_FLAGS=--btf_gen_floats KCFLAGS="-Wno-error=misleading-indentation" Image Image.gz modules`
   （用 `kernel.config` 作 `$OUT/.config`；`modules` 目标生成 `Module.symvers`，模块 modpost 需要）。产物拷到 `src/targets/kernel/Image.gz`。
3. 模块（`KBUILD_EXTRA_SYMBOLS` = `src/non-closeSourceTargets/symvers/*`）：
   - `M=../kernel/kernel_device_modules-6.6/drivers/leds`（`CONFIG_LEDS_MTK=m …`）→ `src/targets/modules/leds-mtk.ko`
   - `M=../kernel/kernel_device_modules-6.6/drivers/gpu/drm/mediatek/mediatek_v2` → `src/targets/modules/mediatek-drm.ko`
4. **步骤 2b：out-of-tree 模块**——把 `src/out-of-tree/` 复制到 `src/targets/oot/` 后，逐个 `make M=$TARGETS/oot/<dir> modules`
   （`charger`、`gk`、`aw1`、`fpc1022`、`mcstub`、`k10`、`rkglog`、`boottimer`、`hangdet`、`irtx`、`mt6360`，各自 KCFLAGS 见 `build.sh`）；
   产物 `.ko` 拷到 `src/targets/modules/`。构建输出只落在 `src/targets/`。
5. `for f in build/post-build/*.py`：依次运行（环境 `TARGETS=src/targets`、`RPO=0|1`）。
6. `zstd -19`：`src/targets/ramdisk.cpio` → `src/targets/ramdisk.zst`。
7. 打包：`boot_header_template.bin`（改写 kernel/ramdisk/dtb size 字段）+ 2048 对齐的各段 + 4096 对齐的 AVB tail +
   尾部 64 B AVB footer → `src/targets/boot_a.img`（128 MiB）。

`RPO` 由 tag 决定：`git describe --tags --exact-match` 为 `2t79` → 0，`2t80` → 1（无 tag / master tip 时默认 1）。
`build_incre.sh` 设 `INCREMENTAL=1` 调同一个 `build.sh`（不删 `src/targets`，make 只重编变化部分，post-build 与打包照常重跑）。

## 与原镜像的等价性

- **DTB 逐字节一致**：2t80 `90011e0c…`、2t79 `fc39a15f…`（由 stock DTB + 内嵌 DTS diff + RPO 位得到，见 `20_dtb.py`）。
- **kernel**：重编的 `Image` 与原 2t80 Image 仅 3 处各 20 字节 GNU build-id note 不同（vmlinux build-id 随构建目录路径变），
  其余 28,289,032 字节完全相同。NoTTY0 后 `Image.gz.nottty0` 12,291,838 B（原 12,291,864 B，gzip 流不同）。
- **模块**：15 个源码重建的 ko 中 12 个代码段逐字节相同（见"源码覆盖"），3 个 `.text` 略差（见上）。
- **ramdisk**：`ramdisk.cpio` 3915 条目中 15 个不同（15 个源码重建模块），其余 3900 个逐字节相同；`ramdisk.zst` 因这些 ko 不同而 hash 不同。
- 故 `src/targets/boot_a.img` 与原镜像不是字节相同（build-id、ko DWARF、gzip/zstd 流），但逻辑等价：
  - tag `2t80` 构建（只有 LED/DRM 源码重建）：`1b34226b…`；tag `2t79`：`2f4c648d…`。
  - `master`/`abf7313` 构建（15 个源码重建）：`bb356c6a…`。
  - 原镜像：2t80 `49d67cb8…`、2t79 `08791e91…`。
- `boot_a.img` 的 kernel/ramdisk/dtb 长度字段按新内容重算；cmdline、AVB tail、128 MiB 填充与 2t77 模板一致。

## 资产来源 / 许可说明

- 源码来自 OEM 发布的 `android_kernel_modules_oplus_mt6893` GKI 源码树 + 本项目的补丁；`src/out-of-tree` 中 4 个源自 4.14 BSP
  （`aw2028_led`、`mi_gamekey`、`panel-k10-42-02-0a-dsc-cmd`、`fpc1022`），其余为本项目新写或恢复的旧版本；**没有反编译代码**，
  `super.img` 的 vendor 模块未修改。
- `closeSourceTargets/stock_dtb.dtb` 是原厂 4.14 `boot.img` 内直接提取的 DTB（未 patch 基线）。
- 2t77 DTB 由该 stock DTB 经累计 DTS 补丁得到，补丁文本内嵌在 `20_dtb.py` 的 `STOCK_TO_2T77_DIFF`；`dtb_2t77.dts` 是同一内容的可读 DTS 备份（fallback）。
- `non-closeSourceTargets/` 中的 TWRP ramdisk 基座、symvers、`.config`、boot/AVB 模板是构建输入资产（非源码，可公开）。
- `src/out-of-tree/` 的源码来自旧 `~/build/...` 下的构建目录（`charger/mod`、`soc_io/*`、`sensors_fp/fpc1022`、`keymaster/mcstub`、
  `disp_port/k10`、`android/rkglog`、`android/boottimer`、`disp_port/hangdet_stub`、`soc_io/ir1`、`charger/mod`），已在 `build.tar.zst` 归档。

## 已知限制

- 176 个模块里只有 15 个从源码重建；其余 161 个、TWRP rootfs、firmware、`modules.load/options` 等来自 `twrp_ramdisk_base_2t77.zst` 资产（本脚本不复建它们）。
  该基座等于"2t77 的 ramdisk"（2t79/2t80 = 2t77 + LED/DRM 替换），所以对 2t79/2t80 等价成立。
- 3 个 out-of-tree 模块（`mi_gamekey`、`r_android_timer`、`r_kglog`）的源码不是 2t80 的精确版本（`.text` 略差）。
- 8 个模块源码未恢复（见"源码覆盖"）：未找到匹配的旧源码/备份，仍走 base ramdisk。
- DTB 补丁链依赖 `dtc` 反编译文本；机器上 dtc 与生成 diff 时版本不同可能 `patch` 失败，此时自动 fallback 到 `dtb_2t77.dts`。
- `pre-build.sh` 的 proton-clang 来源是 `https://gitlab.com/LeCmnGend/proton-clang.git`（LLVM 15.0.0 / clang 15.0.0，commit 7bb8553）；
  换用其它版本仍可构建但产物可能不等价。
- git 仓库约 2.5 GB 源码 + 对象，首次 clone/push 较慢；未使用 Git LFS。
- tag `2t79`/`2t80` 是整理时的提交，**不含** `abf7313` 的 out-of-tree/恢复源码改动（`master` 才含）；如需 tag 也带全部源码，可 `git tag -f` 重指。

## 提交历史

```
abf7313  Add out-of-tree sources (10 modules) + restore 3 drifted module sources   (master)
8f8a356  Merge GitHub docs history (ITERATION_*.md, debug_telemetry.md, driver_adapt.md)
1d25af9  2t80: RPO=1 DTB, 2t80 leds-mtk, mediatek-drm with r80 trace              (tag: 2t80)
9082f7b  2t79: GKI 6.6 boot_a build (RPO=0, 2t79 leds-mtk, alpha DRM)             (tag: 2t79)
12c7c5ab [2t80] Daily update. / 3249ea291 Initial commit                          (原 GitHub docs 历史)
```
