# mi-ares-miui14-linuxkernel6.6-gki-boot

小米 ares（MIUI 14）Linux 6.6 GKI `boot_a.img` 的可重建仓库。
仓库里有两个 tag，各自可 rebuild 出与本地 `k15/` 中对应的 boot 镜像**逻辑等价**的产物：

| tag | DTB | leds-mtk | mediatek-drm | 原始 `boot_a.img` sha256 |
|---|---|---|---|---|
| `2t79` | RPO=0 | 2t79 版（chmod 0666 + 周期回写） | 2t76-alpha（无 r80 打点） | `08791e912d3f097249e38234a6c8999671fd6d83db0cdee23dddd3e0547c5786` |
| `2t80` | RPO=1 | 2t80 版 | 2t76-alpha + 2t80 r80 trace | `49d67cb8c94b05bd789d16847ea256409f26427387de63a04c626629c8106bc2` |

两版 kernel 相同：2t57 的 `Image.gz`（构建得 `c6a0da97…`）+ NoTTY0 4 字节补丁（`c587c746…`）。
2t79 与 2t80 的源码差别只有 `leds-mtk.c` 版本、`mediatek_v2` 的 r80 打点（新增 `mtk_r80_frame.c/.h` 等）以及 DTB 的 RPO 位（由 tag 决定）。

## 快速开始

```bash
git checkout 2t80            # 或 2t79
bash build/pre-build.sh      # 首次：下载 proton-clang 到 buildtoolchains/、装系统依赖
bash build/build.sh          # 全量构建；产物 src/targets/boot_a.img
# 增量：bash build/build_incre.sh
```

环境：Ubuntu x86_64（8 核；全量约 7 分钟），网络可访问 `gitlab.com`（下载 proton-clang；构建本身不需要访问 github）。
系统依赖：`git python3 patch zstd dtc gcc make bc bison flex libssl-dev libelf-dev`（`pre-build.sh` 会自动 apt 安装缺失项）。

## 目录结构

```
build/
  pre-build.sh           工具链准备（proton-clang → buildtoolchains/，gitignored）
  build.sh               全量构建（清空 src/targets 后重建）
  build_incre.sh         增量构建（复用 src/targets，make 只重编变化部分）
  post-build/            post-build python 脚本（build.sh 自动按文件名顺序全部执行）
    10_kernel_nottty0.py   Image.gz → console=null 补丁 → gzip
    20_dtb.py              stock DTB → dtc → 打 DTS diff → 按 RPO 改 helper → dtc
    30_ramdisk.py          base ramdisk zst → 解压 → 替换 leds-mtk.ko / mediatek-drm.ko → cpio
src/
  android_kernel_modules_oplus_mt6893/   源码（见下）
  targets/              构建产物（gitignored）：kernel/ modules/ kbuild/ dtb.dtb ramdisk.cpio ramdisk.zst boot_a.img
  closeSourceTargets/    原厂未 patch 的二进制：stock_dtb.dtb（自 edl/boot.img 提取，201,784 B）
  non-closeSourceTargets/
    twrp_ramdisk_base_2t77.zst   2t77 的 ramdisk（65,004,839 B，sha256 c516846b…）：TWRP 基座 + 其余 174 个模块 + 配置
    dtb_2t77.dts                 2t77/2t80 DTB 的 DTS 文本（diff 不适用时的 fallback；dtc 反编译自 2t80 DTB）
    kernel.config                2t80 内核编译用的 .config（281,366 B；从 2t80 内核镜像内嵌 IKCONFIG 提取，字节级准确）
    symvers/                     r186_extra_clean / extra_drm_helpers / extra_module_exports（模块 modpost 用）
    boot_header_template.bin     2t77 boot header（2048 B，含 cmdline 等固定字段）
    avb_tail.bin / avb_footer_template.bin  AVB vbmeta 尾部 1600 B 与 footer 64 B
```

源码 `src/android_kernel_modules_oplus_mt6893/` 为整棵 GKI 树（`kernel-6.6`、`kernel/kernel_device_modules-6.6`、`vendor/mediatek/kernel_modules`、`kernel/{build,oplus,prebuilts,tools,vendor}`）。
已剔除 `kernel-6.6/out-gki66/`（旧 in-tree 构建产物，gitignored）。
其中包含 2t79/2t80 所需的内核补丁（pwrap fastboot latch、`r_oe_rec`、R-PTL 等）、`leds-mtk` 2t79/2t80 源码、`mediatek_v2` alpha + r80 打点源码、optee `smc_abi.c` 2t77 版等。

## build.sh 干了什么

1. 内联原先 `kernel/build/full_env.sh` 的环境（`ROOT=<repo>/src/android_kernel_modules_oplus_mt6893/kernel`、`OUT=src/targets/kbuild/kernel-6.6`、`PATH` 指向 `buildtoolchains/proton-clang/bin` 等）。
2. 内核：`make -j$(nproc) $MAKE_ARGS PAHOLE_FLAGS=--btf_gen_floats KCFLAGS="-Wno-error=misleading-indentation" Image Image.gz modules`
   （用 `kernel.config` 作为 `$OUT/.config`；`modules` 目标生成 `Module.symvers`，模块 modpost 需要）。产物拷到 `src/targets/kernel/Image.gz`。
3. 模块：
   - `M=../kernel/kernel_device_modules-6.6/drivers/leds`（`CONFIG_LEDS_MTK=m …`）→ `src/targets/modules/leds-mtk.ko`
   - `M=../kernel/kernel_device_modules-6.6/drivers/gpu/drm/mediatek/mediatek_v2` → `src/targets/modules/mediatek-drm.ko`
   （`KBUILD_EXTRA_SYMBOLS` = `src/non-closeSourceTargets/symvers/*`）
4. `for f in build/post-build/*.py`：依次运行（环境 `TARGETS=src/targets RPO=0|1`）。
5. `zstd -19`：`src/targets/ramdisk.cpio` → `src/targets/ramdisk.zst`。
6. 打包：`boot_header_template.bin`（改写 kernel/ramdisk/dtb size 字段）+ 2048 对齐的各段 + 4096 对齐的 AVB tail + 尾部 64 B AVB footer → `src/targets/boot_a.img`（128 MiB）。

`RPO` 由 tag 决定：`git describe --tags --exact-match` 为 `2t79` → 0，`2t80` → 1（无 tag 时默认 1）。

## 与原镜像的等价性

在服务器上从 `2t80` 状态实测（`bash build/build.sh` 或 `build_incre.sh`）：

- `dtb.dtb` 与 2t80/2t79 的 DTB **逐字节一致**（2t80 `90011e0c…`、2t79 `fc39a15f…`）。
- 重编的 `Image` 与原 2t80 的 Image 仅 3 处各 20 字节的 GNU build-id note 不同（vmlinux 的 build-id 随构建目录路径变化）；**其余 28,289,032 字节完全相同**。NoTTY0 后的 `Image.gz.nottty0` 12,291,838 B（原 12,291,864 B，gzip 流不同）。
- 重编 `leds-mtk.ko` / `mediatek-drm.ko` 与原 2t80 的对应 ko：`.text .rodata .data .init.text .gnu.linkonce.this_module __versions` **逐字节相同**；大小略差来自 DWARF 里的路径/调试信息。
- 新 ramdisk.cpio 与原 2t80 的 cpio：3915 个条目、**仅 `lib/modules/leds-mtk.ko`、`lib/modules/mediatek-drm.ko` 两个条目内容不同**（即上面的调试信息差异），其余条目逐字节相同；`ramdisk.zst` 因这两个 ko 不同而 hash 不同。
- 因此 `src/targets/boot_a.img`（本次构建 `1b34226b…`）与原 `49d67cb8…` **不是字节相同**，但除 build-id、两个 ko 的 DWARF、gzip/zstd 压缩流外逻辑等价。

（`boot_a.img` 的 kernel/ramdisk/dtb 长度字段按新内容重算；cmdline、AVB tail、128 MiB 填充与 2t77 模板一致。）

## 资产来源 / 许可说明

- 源码来自 OEM 发布的 `android_kernel_modules_oplus_mt6893` GKI 源码树 + 本项目的补丁；**没有反编译代码**，`super.img` 的 vendor 模块未修改。
- `closeSourceTargets/stock_dtb.dtb` 是原厂 4.14 `boot.img` 内直接提取的 DTB（未 patch 基线）。
- 2t77 的 DTB 由该 stock DTB 经累计 DTS 补丁得到，补丁文本内嵌在 `20_dtb.py` 的 `STOCK_TO_2T77_DIFF`；`dtb_2t77.dts` 是同一内容的可读 DTS 备份（fallback）。
- `non-closeSourceTargets/` 中的 TWRP ramdisk 基座、symvers、`.config`、boot/AVB 模板是构建输入资产（非源码，但可公开）。

## 已知限制

- `build.sh` 只从源码重建 **kernel、leds-mtk、mediatek-drm** 三项。ramdisk 里的其余 174 个 `.ko`、TWRP rootfs、firmware、modules.load/options 等来自 `twrp_ramdisk_base_2t77.zst` 资产（它们是之前从同一源码树/原厂构建后放进 2t77 ramdisk 的），本脚本不复建它们。
- DTB 补丁链依赖 `dtc` 反编译文本；若机器上 dtc 版本与生成 diff 时不同，`patch` 可能失败，此时脚本自动 fallback 到 `dtb_2t77.dts`。
- `pre-build.sh` 中的 proton-clang 来源是 `https://gitlab.com/LeCmnGend/proton-clang.git`（LLVM 15.0.0 / clang 15.0.0，commit 7bb8553）；它决定重建二进制的编译细节，换用其它版本仍可构建但产物可能不等价。
- git 仓库约 2.5 GB 源码 + 对象，首次 clone/push 较慢；未使用 Git LFS。


## 更新（2026-12-24）：out-of-tree 模块与 3 个漂移模块的源码进仓库

- 新增 `src/out-of-tree/`（11 个目录、15 个模块）：
  - 原 out-of-tree 10 个（源码来自旧 `~/build`；4 个源自 4.14 BSP、6 个本项目新写）：
    `charger/{ares_battery_psy,ares_primary_chg}.c`、`gk/{mi_gamekey,ares_pwrkey}.c`、
    `aw1/aw2028_led.c(+h)`、`fpc1022/fpc1022.c`、`mcstub/km2_mcstub.c`、
    `k10/panel-k10-42-02-0a-dsc-cmd.c`、`rkglog/r_kglog.c`、`boottimer/r_android_timer.c`
  - 3 个"树里源码已漂移"模块恢复为 2t80 当时版本：`hangdet/aee_hangdet.c`、`irtx/mtk_irtx_pwm.c`、`mt6360/mt6360-core.c`
- `build.sh` 步骤 **2b** 把这些源码复制到 `src/targets/oot/` 后 `make M=... modules`；`post-build/30_ramdisk.py` 覆盖 15 个模块。
  另新增 `src/non-closeSourceTargets/symvers/r186_extra.symvers`（out-of-tree 原用 symvers；build 用 `r186_extra_clean.symvers` 因 vmlinux 导出重复）。
- 等价性（重建 ramdisk.cpio vs 2t80 原 cpio）：3915 个条目中 **15 个不同** = LED、DRM + 10 个 oot + 3 个 restored；
  其中 **12 个代码段逐字节相同**，3 个（`mi_gamekey`、`r_android_timer`、`r_kglog`）`.text` 与 2t80 略差（编译期 config/源码版本漂移，未复原），
  其余 3900 个条目逐字节相同。新 `boot_a.img` sha `bb356c6a…`（仅用于验证，不是 tag 基准）。
- 未还原（源码仍与 2t80 不匹配）：`focaltech_touch`（候选用 `~/build/disp_port/fts_spi` 可 build，但 `.text` 43176 vs 43304、`__versions` 不同）、
  `clk-mt6893-pg`（候选源 `~/build/wifi/2t71/clkpg_build/src/candidate2_R288_PG_CONN.c` 尚未接入）、
  `phy-mtk-tphy`、`ufs-mediatek-mod`、`snd-soc-mtk-common`、`snd-soc-cs35l41`、`mtk_gpufreq_mt6893`、`CPU_DVFS`（未找到匹配源/备份）。
