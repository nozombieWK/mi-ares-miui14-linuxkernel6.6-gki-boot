# 驱动适配状态表（driver_adapt.md）

> 平台：OPPO ares / MT6893（Dimensity 1200），**6.6 GKI 内核（6.6.30-4k） + 4.14 DT**（4.14 设备树原样使用 + 少量 DTB 修改）。
> 目的：记录「6.6 内核 + 4.14 DT」下，**所有可能/需要加载的硬件驱动**：它实际驱动的硬件、作用、当前适配状态。
> 最近更新：**2026-12-23 01:20**（内容截至 01:20；当前基线 **DUAL2t77**，2t78 已构建未刷）。
> 旧版（2026-12-18 13:15，FINAL2d / R255–R-KM4 状态）已备份：`docs\driver_adapt_20261218.md`。
> 更细的变更历史见 `ITERATION_HISTORY.md`；本轮最新报告：`work\optee_diag\2T70..2T77_*.md`、`work\disp_port\drm_2t76\BUILD.md`、`work\audio\2T76_AUDIO_OPTIONS.md`、`work\ufs\REPORT.md` §8–§11.47、`work\wifi\2T71_WIFI_INTEGRATION.md`、`work\keymaster\REPORT.md`、`work\gpu\REPORT.md`、`work\android\DUAL_MODE_REPORT.md`。

## 图例（适配状态）

| 符号 | 含义 |
|---|---|
| ✅ | 已适配：正常加载 (insmod rc=0) 且 probe 成功、功能工作（实测） |
| 🧩 | 已适配（**改过**源码/DT 才工作，见 §12 patch 清单） |
| ⚠️ | 已加载但 probe 失败 / 有告警 / 未真正工作 |
| ⛔ | **缺失 / 未适配**（驱动不存在或配置没开）——当前阻断点 |
| — | 当前 ramdisk 未加载（本阶段不需要，或仅特定用例） |

## 当前总览（截至 2026-12-23 01:20，DUAL2t77 实测 + 2t78 待刷）

**当前镜像链 / 最新状态（`k15\`，全部只刷 `boot_a`）**

- **当前基线：`k15\boot_gki66_DUAL2t77relax5s60twrp.img`**（2026-12-23 00:51；134,217,728 B；sha256 `4b52dfedbb5a7a57254d768077c6da3fe2d0fae8e8a2deb250c172bf48c9c0ac`）。= **2t76a 全量 + `optee.ko` 2t77（PC3 gate 扩到 mitee 线程组）**；kernel `Image-gki66-2T57-NoTTY0.gz` `c587c746…`（12,291,864 B，未重编）、DTB `90011e0c…`（206,445 B）、ramdisk zst 65,004,839 B（`c516846b…`）、ramdisk 3922 条目。
- **待刷长跑候选：`k15\boot_gki66_DUAL2t78relax5s60twrp.img`**（2026-12-23 01:03；sha256 `e3cbda4b08af61c79a21c7baf4ae2aed4d53e67e9e11436f4df5420974f8d677`）。= 2t77 + `modules.options` 的 `r_dump_ms` 500000→1800000（**30 分钟长跑验证 RCU stall**）。**已构建未刷**；kernel/cmdline/DTB/其余 ramdisk 均不变。ramdisk zst 65,004,801 B（`3960dd4e…`）。
- **DUAL 形态**：一个 boot 镜像双分支。正常 `fastboot reboot` → Android 13 / MIUI 14 用户态（`modules.load`）；`fastboot reboot recovery`（或音量上+电源）→ TWRP 3.7.1（`modules.load.recovery` 空，走 `twrp_insmod.sh`）。两者共用同一个 6.6 kernel + 4.14 DTB + ramdisk。
- 更早的 2t57–2t69（2026-12-21 夜间–12-22）是诊断/过渡链：2t57 加 R-OE 诊断 kernel；2t60/2t61 立 PC3 gate；2t62–2t69 做显示遥测、DMA32/CMA（2t63/2t64）、关 idle manager（2t65）；2t70 修 HWC ABI 后 Android 显示真正打通。旧的 FINAL / R 系列见 `ITERATION_HISTORY.md` 与备份文件。

**已打通（当前基线）**

- **Android 用户态**：2t70 的 HWC ABI 修复后显示打通；**2t75 实测 `sys.boot_completed=1`、Launcher 在前台（约 110–130s）**；2t77 两次运行分别到 272s / 507s（后者为 RDUMP 定时结束，见下）。GPU Mali r32p1、触摸、指纹内核 probe、音量键、充电/电量、USB adb 均工作；**2t76a 用户确认画面 / 小圆点渐隐全正常**。
- **TEE / keymaster / `/data` 解密**：PC3 gate（2t60 gatekeeper、2t61 keymaster，≥90s）+ **2t77 tgid gate（mitee 进程所有线程）**；TWRP 可 PIN 解密（2t73b：`decrypt success` 33.15s → `twrp.decrypt.done=true` 34.27s → UI 38.77s；FINAL4fast600 曾验证 `User 0 Decrypted Successfully`、`/data/media/0` 可读）。Android 端 keymaster 工作正常（R-OE k17 有 cat3/cat4 记录）。
- **RCU stall 控制**：2t76a 在 174.78s 仍 stall（CPU1 `HwBinder:2644_2` + CPU2 keymaster 并发 SMC）；**2t77 扩门后到 507.1s 无 stall**，507.11s 由 RDUMP 定时 panic 结束（预期；`r_dump_ms=500000`）。长跑确认见 2t78。
- **TWRP**：UI / 触摸 / 按键 / PIN 解密可用；2t73 `system_heap r_cma_prealloc=0` 修 TWRP UI；**2t74/2t75 TWRP 下 Wi‑Fi staged 23/23 模块加载/probe OK**（仅内核侧；`wlan0` 需 Android HAL）；2t77 的 TWRP 分支未复测。
- **存储 / 按键 / 显示 / 触摸 / 指纹 / 充电**：见各节；2t77 启动日志确认 `mtk-kpd` input2、`fpc_irq@fingerprint` input1（hwid `0x1f12`）、`fts_ts` input0、`xm_gamekey` input3、`mtk-pmic-keys` input4，`R-ABI70` caps/session 成功、`legacy_applied=1` alpha 生效、battery `online=1 status=1 soc=87`。

**未完成 / 阻断（详见 §19 / §21）**

- **audio 无声**：HAL 走 `AudioALSAPlaybackHandlerDsp` → `DSP_Playback_Primary` 打不开（ADSP 未起）；回退 `Playback_1`/AFE 能跑但 `mPcm==NULL` assert。**已定方案 A（HAL 不用 DSP；已定位 `AudioParamOptions` 的 `MTK_AUDIODSP_SUPPORT` 并产出 A1 候选 + M1–M4 落地计划，见 `work\audio\2T77_AUDIO_PLAN_A.md`；尚无新镜像/实测）**；方案 B（6.6 移植 ADSP）最终要做但**延后**（§9A）。
- **OVL0_2L frame underflow（白线/花屏）**：2t77 启动/切 app 动画时 12 次（210.58–253.22s），伴随 `RPO not use the OVL_2l, change layer_cap`；**未修**（§21.2）。
- **UFS early panic**：刷机后首次 boot 偶发 ~78–79s `R-UFSQ: EARLY-PANIC2 fatal UIC error` → fastboot；再启动通常正常；**flaky，未根治**（§1 / §21.3）。
- **Wi‑Fi Android 未加载**：2t76 把 wifi 闭包加进 Android `modules.load` 导致重启循环 → 2t76a 已回退；2t77 Android 无 wifi/ccci（仅 TWRP staged 保留）；**Android 暂不可用**（§21.4）。
- **其余**：camera 仅 TWRP 内核侧首阶段、Android 未加载、sensor 检测未做；传感器 SCP 被 R291 禁用；cpufreq/CPU_DVFS 未集成；IOMMU/m4u 仍绕过；TWRP audio 候选未并入；fingerprint TEE TA/HAL 未做；modem/ccci Android 未加载。

### 当前镜像链（近期，2t70 → 2t78；全部 `boot_a`）

| 镜像（`k15\`） | 时间 | 内容 / 结果 |
|---|---|---|
| **`boot_gki66_DUAL2t77relax5s60twrp.img`** | 00:51 | ✅ **当前基线**。2t76a + `optee.ko` 2t77（`da3f6adc…`，1,373,008 B；PC3 tgid gate，`r_pc3_tgid` 默认 1）。kernel/cmdline/DTB 与 2t76a 相等；ramdisk 仅 optee 一个 payload 变。实测：507s 无 RCU stall，507.11s RDUMP panic；OVL underflow 12 次。sha256 `4b52dfed…48c9c0ac` |
| `boot_gki66_DUAL2t78relax5s60twrp.img` | 01:03 | ⏳ **已构建未刷**。2t77 + `modules.options` `r_dump_ms` 500000→1800000（长跑 30min）；sha256 `e3cbda4b…f8d677` |
| `boot_gki66_DUAL2t76a_relax5s60twrp.img` | 00:39 | 2t75 + DRM alpha 修复（`be7d47d9…` 45,379,704 B）。用户确认画面/小圆点渐隐正常；随后 174.78s RCU stall。sha256 `b74ef867…acaab`（ramdisk zst 64,990,680 B） |
| `boot_gki66_DUAL2t76relax5s60twrp.img` | 00:29 | 2t75 + DRM alpha 修复 + **WiFi 闭包自动加入 Android `modules.load`** → 重启循环；**已弃**，2t76a 回退。sha256 `ed5ac8b0…f19693` |
| `boot_gki66_DUAL2t75relax5s60twrp.img` | 00:08 | 2t74 + `load_wifi.sh` 固化前置 `mt6397`/`mt635x-auxadc`。Android 实测：音量键生效；首启 79s UFS early panic，再启动正常；第二轮 234s RCU stall。sha256 `76bac108…bd1437` |
| `boot_gki66_DUAL2t74relax5s60twrp.img` | 00:02 | 2t73 + DTB 加 5 条 consys `vcn*` supply + `wifi_staged` order/load_wifi 修正。TWRP 下 23/23 WiFi 模块加载 OK、`/dev/conninfra_dev`、`/dev/wmtWifi`、ccmni0..20；`wlan0=no`。sha256 `acb55191…e69dc2` |
| `boot_gki66_DUAL2t73relax5s60twrp.img` | 23:55 | 2t71 + `system_heap` 加 `r_cma_prealloc` 参数 + TWRP 以 `r_cma_prealloc=0` 加载 → 修 TWRP UI（不再 CMA 被占满、无 `CREATE_DUMB failed`）；TWRP `twrp.decrypt.done=true` 34.27s、UI 38.77s。sha256 `4ee20ac9…c43706` |
| `boot_gki66_DUAL2t72relax5s60twrp.img` | 23:49 | 2t71 从 TWRP 脚本直接去掉 `system_heap` → `mtk-mml: Unknown symbol mtk_dma_buf_set_name`、无 `/dev/dri`；**失败已弃**。sha256 `765eec1c…ab8be5` |
| `boot_gki66_DUAL2t71relax5s60twrp.img` | 23:45 | 2t70 + DRM `R-ALPHA71` 采样 + `mtk-kpd` 进 Android `modules.load`（134→135）+ `wifi_staged`（23 ko+7 fw）+ `clk-mt6893-pg` PG_CONN + DTB 5 条 consys supply（206,281 B）。sha256 `1c113625…d3b53c66` |
| `boot_gki66_DUAL2t70relax5s60twrp.img` | 23:05 | **HWC ABI 修复**：caps 52B / session 68B+16B 前缀 / toplevel layering 128B→native 288B / per-call `l_rule` / MML 过滤 → Android 显示打通（2t69 及之前仍受 OVL 映射/冻结/缺层问题困扰）。sha256 `cc2b68a7…dac9cb` |

> 2t57–2t69 的完整内容/哈希见 `work\optee_diag\2T57..2T69_*.md` 与 `ITERATION_HISTORY.md`。更早的 FINAL / R 系列（旧文档内容）不再作为当前基线。

---

## 1. 存储（UFS / RPMB）

| 模块 | 驱动硬件 | 作用 | 状态 |
|---|---|---|---|
| `ufs-mediatek-mod.ko` | UFS 主机控制器 `11270000.ufshci` | UFS 存储控制器核心（OPLUS 定制 ufshcd） | 🧩 **R-UFS 线**：t10 时序 + `R-UFSQ` 诊断/节流 + `apearlyfix`（PA lane 修复 + fatal UIC 早 panic）；DT relax5s60（AH8 5000ms / RPM 60000ms）。当前 `41c2aedf…` 1,933,480 B；2t77 两轮无 UFS 错误；**刷后首启 ~78–79s early panic 仍偶发**（§21.3） |
| `ufs-mediatek-dbg.ko` / `ufs-oplus-dbg.ko` / `blocktag.ko` | UFS | 调试/统计 | ✅（`btag_ufs_work` 是 blocktag 常规 worker，不是错误路径；见 `work\ufs\REPORT.md` §9） |
| `rpmb.ko` | UFS RPMB 区域 | RPMB 核心 | ✅ |
| **`rpmb-mtk.ko`** | UFS RPMB（MTK chardev） | 建 `/dev/rpmb0`；SOTER ioctl 5/6/7/8/9、关 `__RPMB_KERNEL_NL_SUPPORT` | 🧩 RKM1d 起工作（keymaster /data 解密必需） |
| `device_info.ko` | 主板/设备 | 设备信息 | ✅ |
| `mtk_boot_common.ko` | 平台 | 启动公共（boot_mode/boot_type） | 🧩 R-KM 补回 `boot_mode`/`boot_type` sysfs（`/sys/class/BOOT/BOOT/boot/boot_type`=2）；tee-supplicant 依赖 |

**当前要点**
- 当前 DT（2t77，`90011e0c…`，206,445 B）= relax5s60：`auto-hibern8-timer=5000ms`、`rpm-autosuspend-delay=60000ms`；UFS 固定 Gear4、无 clock scaling。2t77 启动 `R-UFS-PA`：`PA_LOCALVERINFO ret=0 ver=0x5`、`hw_ver.major=3`、`req gear[4,4] lane[2,2]`、`FORCE PA_INITIAL_ADAPT gear_tx=4`、`readback PA_TXHSADAPTTYPE=3`（3.63–3.81s）。
- **已知 flake**：2t75 首次 Android 启动 79s 报 `R-UFSQ: EARLY-PANIC2 fatal UIC error`（dl_err=1）→ fastboot；再启动正常。历史 2t46/2t48/2t49 同型（~78s，`EVT#1 0x80008000` → `EVT#2 0x80000001` DL NAC）。根因判断为 HS-G4 链路余量/低功耗时序 + 6.6 NAC 恢复循环放大；已用 relax5s60 降低概率但**未根治**。详见 `work\ufs\REPORT.md` §8–§11、`work\optee_diag\2T75_ANDROID_RESULT.md`。

## 2. 时钟 / 电源域 / 性能

| 模块 | 驱动硬件 | 作用 | 状态 |
|---|---|---|---|
| `clk-common.ko` | 时钟框架 | 公共时钟 API | ✅ |
| `clk-mt6893.ko` | topckgen / infracfg 等 | MT6893 主时钟 | ✅ |
| `clk-mt6893-impc/impe/impn/imps.ko` | `imp_iic_wrap_c/e/n/s` 时钟门 | i2c 控制器时钟门；TWRP 脚本 debugfs 开 `impn_ap_i2c*_ro` | 🧩 加载✓（R-DISP18 起） |
| **`clk-mt6893-pg.ko`** | MTCMOS 电源域 | 电源域门控 | 🧩 **R288 PG_AUDIO + 2t71 PG_CONN**（`89f43e9e…`，633,776 B）；PG_MD1 仍注释；spm/infracfg/ckgen 按物理地址映射（patch8）→ GPU MFG0/audio 可用 |
| `clk-mt6893-mm.ko` | mmsys 时钟 | 显示时钟 provider（58 gate，legacy 4.14 编号） | 🧩 provider-only + legacy 编号 |
| `clk-mt6893-mdp.ko` | MDP 时钟 | 显示 MDP 时钟 | ✅ |
| `clk-mt6893-audsys.ko` | audsys 时钟 | 音频时钟（audsys legacy 4.14 id +1） | 🧩 R270；加载✓（`clk-mt6893-scp_adsp` 已不在当前 ramdisk） |
| `clk-mt6893-cam_m/cam_ra/cam_rb/cam_rc.ko` | camsys 时钟 | 摄像头时钟 provider（legacy 4.14 id，16/3/3/3 gates） | 🧩 R-CAM1；**仅 TWRP**（Android `modules.load` 不含） |
| **`clk-mt6893-mfgcfg.ko`** | MFGCFG / GPU 时钟 | GPU mfgcfg 时钟（`mediatek,g3d_config` 兼容；BG3D index=1/2 槽） | 🧩 **R-GPU** 新增；`314ccf5b…` 266,800 B；Android GPU 必需 |
| `mtk-scpsys.ko` / `mtk-scpsys-mt6893.ko` | 电源域框架/表 | scpsys | ✅ |
| `device-apc-common.ko` | APC | 平台 APC（导出 `register_devapc_vio_callback`） | ✅ |
| `device-apc-mt6765.ko` / `scpsys-dummy.ko` | — | 占位 | ⚠️ `device-apc-mt6765` 重复导出 `register_devapc_vio_callback`（device-apc-common 已提供）；`scpsys-dummy` 为占位（旧 Exec format error）；**Android 均不加载**；TWRP 脚本仍 load（非致命） |
| `mtk_dramc.ko` | DRAM 控制器 | — | ⚠️ probe -22（未修，不阻断） |
| `emi.ko` | EMI | 带宽管理 | ✅（`emiisu` -22） |
| `mtk_slbc.ko` / `mtk-icc-core.ko` | SLBC / interconnect | 缓存/带宽 | ✅ |
| `mtk-mmdvfs*` / `mmqos-common` / `mtk-mminfra-debug` / `mtk-hw-semaphore` | mm DVFS/QoS | 显示/相机/视频 | ✅ |
| `mcupm.ko` / `CPU_DVFS.ko` | CPU DVFS | cpufreq / MCUPM | ⚠️ `mcupm` 在 Android `modules.load`；**`CPU_DVFS` 未加载**（2j1 后 cpufreq 集成线停止，见 `work\cpufreq\REPORT.md` §18–27）；当前按 bootloader 默认 OPP 运行，未见新报告 |
| `system_heap.ko`（DMA32 / CMA / R-CMA） | dma-buf heaps | 显示 dmabuf 物理连续 + <4GB | 🧩 **R-DMA32F + R-CMA**（2t63/2t64）；2t73 加 `r_cma_prealloc`；详见 §7 |

## 3. pinmux / GPIO

| 模块 | 驱动硬件 | 作用 | 状态 |
|---|---|---|---|
| `pinctrl-mtk-v2.ko` | pinctrl 框架 | pinctrl 公共层 | 🧩 **R255 改**：`pinctrl-paris.c` `chip->base = -1 → 0` → `gpiochip0: GPIOs 0–226`，`gpio-25 (default-IRQ) in hi IRQ` |
| `pinctrl-mtk-common-v2_debug.ko` | pinctrl | debugfs | ✅ |
| `pinctrl-mt6893.ko` | MT6893 pin 控制器 | pinmux/pinconf/GPIO | ✅（R255 后 gpiochip 可用；`gpio_request(25)`、`gpio_to_irq(25)`=41 通） |
| （DT 补丁）`spi6`/`spi1`/`focaltech`/`fingerprint` pinctrl | — | — | ⚠️ 4.14 DT 的 pinctrl state（`fts_default`/`fp_default`）**未被 pinctrl core 应用**（`pinmux-pins` 显示 UNCLAIMED）；改为驱动内 raw 写 pinmux（focaltech）或 bootloader 已 mux 好（SPI1）；pinctrl state 无害可留 |

**当前要点**：2t77 Android 的 `fts_ts`（input0）、`fpc_irq@fingerprint`（input1）、`mtk-kpd`（input2）、`xm_gamekey`（input3）、`mtk-pmic-keys`（input4）均注册成功；2t75 音量键 event2 实测有效。无新 pinmux 改动。

## 4. I2C

| 模块 | 驱动硬件 | 作用 | 状态 |
|---|---|---|---|
| `i2c-mt65xx.ko` | MTK i2c 控制器（14 路） | i2c 总线 | 🧩 **R246 关键修复**：`mt6873_compat` 加 `speed_ver=1`（v2 timing）+ `r218_rate = clk_get_rate`（124.8MHz）；R218 容忍缺 main/dma clock；R224 fifo polling。当前 `7c5e6030…` 522,456 B |
| （i2c 客户端）tcpc / MT6360 LDO / camera eeprom 等 | — | — | 见 §5 / §8 / §13 |
| — | i2c0..13 | 14 个控制器 | i2c10–13 probe -22（无 reg，非必需）；i2c1–9 正常 |

**当前要点**：2t77 中 i2c5 上的 MT6360（charger `5-0034`、LDO `5-0064`）、i2c7 的 aw8697、i2c 上的 fpc LDO 等均正常 probe；`i2c-mt65xx` 仍依赖 imp clk（`clk-mt6893-imp*`）+ TWRP debugfs i2cclk enable 作为前置（R-DISP18 起），Android 侧由 clk 驱动正常提供。

## 5. USB / Type-C / PD / 充电

| 模块 | 驱动硬件 | 作用 | 状态 |
|---|---|---|---|
| `phy-mtk-tphy.ko` | USB PHY（`11e40000.usb0phy` 等） | USB2/3 PHY | 🧩 R207/R212/R213（`usb_special_phy_settings=true` 强制位；4.14 stock 同款） |
| `mtu3.ko` | USB3 设备控制器 `11201000.mtu3_0` | USB gadget（UDC） | 🧩 R208/R210/R211 + **R-ADB**：`device_rename(mtu->dev, "musb-hdrc")`（Android 要 `musb-hdrc`；当前 `39804799…` 2,616,040 B）。2t77：`R-ADB: udc parent rename` 4.001s，`bind driver g1` 31.79s，adb 正常 |
| `extcon-mtk-usb.ko` | extcon USB | USB/USB-HOST 状态 | 🧩 **R256**：DT 无 `tcpc` 属性时 fallback `"default"`；**R257**：先于 `tcpci_late_sync` insmod → 2t77 `old_state=0,new_state=6` → **`Type-C SINK plug in`** ✓ |
| `tcpc_class.ko` | TCPC 框架 | Type-C 端口 class | ✅ |
| `tcpc_mt6360.ko` | MT6360 TCPC（`5-004e`，i2c5） | Type-C/PD 控制器 | 🧩 R247–R249 容忍；R254 `irq_gpio=25`；R255 IRQ 注册成功（IRQ 41）；R256 加 `tcpci_late_sync.ko` → `tcpc_typec_init`、CC 状态机跑起 |
| `tcpci_late_sync.ko` | TCPC late init | `tcpc_device_irq_enable()` 调用者 | 🧩 R256 起加入（new_device 后立即 insmod） |
| `pd_dbg_info.ko` / `charger_class.ko` | 框架 | — | ✅ |
| **charger / battery 栈**：`ares_battery_psy` / `ares_primary_chg` / `mt6360-core` / `mt6360-adc` / `mt6360_pmu_chg` / `kfifo_buf` / `industrialio-triggered-buffer` | MT6360 charger + battery ADC | `primary_chg` / `battery` power_supply、电量/电流/温度上报 | 🧩 **R-CHG1 v4/v5**：`ares_battery_psy` v4（live ADC + VBUS bridge，2s monitor）+ `ares_primary_chg`；2t77 实测 `online=1 status=1 soc=87 vbat=4.19375V ibat=177.5mA temp=350`；2t70/2t75 实测 soc 83–86、ibat 70–180mA、temp 330–350；充电可用但**偏慢**（无 mtk_charger/oplus 充电框架，ICHG/AICR 为 bootloader 默认）；旧 `pe_ready` 值未见新报告 |

**结论**：gpiochip→IRQ→tcpc 状态机→extcon→UDC（`musb-hdrc`）→ adb 全链路已通（2t77 Android 实跑）；charger/battery psy 栈已并入并给出实时遥测。R213 强制位保留（4.14 stock tphy 同样强制）；未撤。

## 6. 按键（音量键 / 电源键 / 肩键）

| 模块 | 驱动硬件 | 作用 | 状态 |
|---|---|---|---|
| `mtk-kpd.ko` | MTK keypad `kp@10010000`（`mediatek,kp`，IRQ GIC_SPI 74） | 音量键（矩阵键） | 🧩 **R258**（4.14 DT 兼容）+ **2t71 加入 Android `modules.load`**（`fpc1022` 后，#98，134→135 项；`modules.dep` 修正 `mtk-kpd.ko: ares_stubs.ko`）。**2t75 实测**：`mtk-kpd` = event2；`getevent` 捕获 `KEY_VOLUMEDOWN/UP`；Android 音量条出现并调音量 ✓。2t77 仍注册为 input2 |
| `ares_stubs.ko` | 平台 | `get_eng_version` 等 stub（kpd 依赖） | ✅ R257 起（值=0） |
| `ares_pwrkey.ko`（→ `mtk-pmic-keys` input4） | PMIC 电源键 | 电源键 | ✅ 2t70/2t75/2t77 均注册 `mtk-pmic-keys`（input4）；用户确认电源键正常（2t70） |
| `mi_gamekey.ko`（→ `xm_gamekey` input3） | 游戏肩键 | 肩键 | ✅ 2t70/2t75/2t77 均注册 `xm_gamekey`；用户确认肩键正常 |

**说明 / 遗留**
- 4.14 DT 的 kp 节点无 `keypad,volume-up/down`，2t77 启动见 `failed to get 'keypad,volume-up/down'`（非致命）；OPLUS 音量键 GPIO 扩展未启用，矩阵键 HW0→115（VOLUMEUP）、HW1→114（VOLUMEDOWN）已足够。
- 电源键走 `ares_pwrkey`（PMIC 路径），未改上游 `mtk-pmic-keys` DT 栈；`aee_kpd_enable=0`，双音量长按 AEE BUG 路径不激活（见 `work\input\2T71_KPD_DIAG.md`）。
- 2t71（2t70 上）曾缺 `mtk-kpd` 导致音量键无事件；现已修复并实测。

## 7. 显示（DRM / 显示子系统）—— 2t70 HWC ABI 修复 + 2t76 alpha 修复

| 模块 | 驱动硬件 | 作用 | 状态 |
|---|---|---|---|
| **`mediatek-drm.ko`** | 显示控制器 `14116000.dispsys_config` + 各 disp 组件 | DRM/KMS master + disp component drivers | 🧩 当前 `be7d47d9…` 45,379,704 B（2t76）。**2t70**：caps 52B/session 68B（16B 前缀）/toplevel layering 128B→native 288B/per-call `l_rule`/MML 过滤 → 显示打通；**2t71**：`R-ALPHA71` 采样；**2t76**：legacy HWC 的 vendor alpha 生效、modifier bit0→MAN、legacy 不写 `CONST_BLD`（`2t76_drm.diff` 仅在 `mtk_disp_ovl.c`）。2t77 实测 `R-ABI70` caps 52B ret=0、session 68B `legacy_prefix=16`；`R-ALPHA71` 见 `alpha8=100 man=1 const=0 legacy_applied=1`（2t75 时为 `alpha8=255 man=0 const=1`） |
| `panel-k10-42-02-0a-dsc-cmd.ko` / `mtk_panel_ext.ko` / `mtk_disp_notify.ko` / `mtk_sync.ko` | 面板/显示辅助 | 面板 k10 1080×2400 DSC cmd | ✅ |
| `drm_display_helper` / `drm_dma_helper` / `mdp_drv_dummy` / `mtk-mml.ko` | DRM helpers/MML | — | ✅ |
| `wl2868c.ko` | WL2868C LDO | 面板供电 | ✅ |
| `mtk-cmdq-drv-ext` / `cmdq-platform-mt6893` | CMDQ (GCE) | 显示命令队列 | ✅（部分 cmdq event 缺 → err，无害） |
| `mtk-mbox*` / `mtk_tinysys_ipi` / `mtk_rpmsg_mbox` / `tinysys-scmi` | tinysys/mbox/SCMI | 子系统通信 | ✅ |
| **`system_heap.ko`** | dma-buf heaps（`mtk_mm` / `mtk_mm-uncached`） | 显示 dmabuf 物理连续 + <4GB | 🧩 **R-DMA32F**（2t63：`__gfp_zone` 对 `__GFP_COMP` 劫持到 LAST_VIRT_ZONE → 在 system_heap 内去掉 `__GFP_COMP` 分配后手动 prep compound，确保 ZONE_DMA32 <4GB）；**R-CMA**（2t64：20×10.6MB 大池 + 24×1MB 小池 + on-demand → 所有小 buffer 连续、`nents=1`，修缺层）；**2t73**：`r_cma_prealloc` 参数（2t77 `be0c9cce…` 1,411,592 B）；TWRP 传 0，Android 默认 1 |
| `oplus_bsp_mm_osvelte` / `oplus_boost_pool_mtk` / `oplus_bsp_tp_notify` | OPLUS mm 特性 | — | ✅ |
| `mtk-afe-external.ko` | 音频 AFE 外设 | 显示闭包带上的依赖模块 | ✅ |
| `mtk-mmdebug-vcp-stub` / `vcp_status_v2` | VCP | — | ✅ |
| **`leds-mtk-disp.ko`**（+ `leds-mtk.ko`） | 背光（`/disp_leds/backlight`，label=lcd-backlight） | 显示背光 LED class | 🧩 R-DISP13 起；TWRP 脚本 `leds-mtk r_early=0`；2t77 Android `Set lcd-backlight directly … L:1500`、`R-BL: hw set` ✓ |
| `vkms.ko` | 虚拟 KMS | 仅早期测试；当前不用 | — |
| DRM fbdev | — | `CONFIG_DRM_FBDEV_EMULATION` 未开 | — 不需要（TWRP 走 DRM backend：`Using drm graphics.`） |
| **cmdline `cma=256M`** | CMA | DRM dumb buffer 10.1MB 从 CMA 分配 | 🧩 RDISP12 起；当前保留 |
| （display 相关）`lcm_setbacklight_cmdq` | — | 背光命令 | ✅（level=1500） |

**2t77 DTB 显示/内存关键选项**（DTB `90011e0c…`）：`MTK_DRM_OPT_IDLE_MGR=0`（2t65 关）、`USE_M4U=0`、`RPO=1`、`HRT=1`、`USE_CMDQ=1`、`MMPATH=0`。

**显示线路标**：RDISP7 zstd ramdisk → RDISP10 `iommus`→`iommuX` → RDISP11 mdp_aal 属性 → RDISP12 `cma=256M` → 真屏；RDISP18 触摸 LDO；RDISP20 TWRP 主 UI；**2t70 HWC ABI 修复 → Android 正常显示**；2t71 alpha 采样；**2t76a 透明混合修复，用户确认画面/小圆点渐隐全正常**。

**已知**：**OVL0_2L frame underflow**（`[DISP][E][IRQ] OVL0_2L: frame underflow! 256 reqs are smi hang`，伴随 `RPO not use the OVL_2l, change layer_cap`）在 2t77 仍偶发（§21.2），表现为开启动画瞬间白线/花屏；**未修**。旧的 `-22` / 黑壁纸 / 黑方框 / 圆点无渐隐已由 2t70 / 2t76 解决。`R-DISP9` 打点可留；`failed to get default timing` 等旧告警本阶段 2t77 日志未见。

## 8. 触摸（FocalTech SPI6）

| 项 | 内容 / 状态 |
|---|---|
| 硬件 | FocalTech（`compatible="focaltech,fts"`，SPI6）；reset=GPIO20、irq=GPIO21（EINT）；max-touch 10；display-coords `<0 0 17280 38400>` |
| 4.14 驱动 | `drivers/input/touchscreen/focaltech_spi/`（SPI 版；6.6 自带的 focaltech_touch 是 **I2C 版**，用不了） |
| 6.6 适配 | port 4.14 focaltech_spi → `focaltech_touch.ko`（out-of-tree；`drm/mi_disp_notifier.h` stub、timeval→fts_timeval、`proc_ops`、`of_get_named_gpio`、关 FTS_PINCTRL_EN/POWER/UPGRADE…）；**raw 写 pinmux**（0x10005300：pio0–3 mode=1 SPI6、pio20/21=0 GPIO）；当前 `focaltech_touch.ko` 1,808,848 B |
| SPI 主机 | `spi-mt65xx.ko`（6.6 staging）；DT `spi6` clocks 改 6.6 编号 `<0x3a 0x10 0x3a 0xd8 0x3c 0x51>`（parent 16 / sel 216 / gate 81）；`focaltech@0` 子节点补进 DT |
| 上电 | **MT6360 LDO（i2c5@0x64，CRC8 协议）**：LDO1/VMC、LDO2/VTP、LDO3/VFP（0xd0=3.3V）、LDO5/VMCH（0x50）— 由 focaltech 驱动内 `fts_touch_power_on()` 直接写；touch 1.8V avdd = gpio27 置高 |
| 实测 | RDISP18：`MT6360 LDO bank found on i2c bus 5` → `chip id = 0x5652` → `input: fts_ts`、`/dev/input/event0`、IRQ 38；RDISP20 / 当前 TWRP：主 UI 可触摸；**2t77 Android**：`fts_ts` = input0（5.654s），显示/触摸正常（用户 2t76a 确认） |
| 相关坑 | ① 6.6 无 SPI 版 focaltech；② boot DT 无 focaltech 节点（R218 DT 非 ares-mt6893.dtsi 来源）；③ 4.14 clock id 对不上；④ 读 chip id 全 0 = LDO 未上电（不是 pinmux） |

> 旧状态之后未见新报告；2t77 仅确认 input0 注册与使用正常。

## 9. 音频（audio）—— Android 仍无声；方案 A 离线候选已出、待打包/实测

| 项 | 内容 / 状态 |
|---|---|
| 4.14 DT 拓扑 | AFE `mt6885-afe-pcm@11210000`（`mediatek,mt6885-sound`）；machine `sound`（`mediatek,mt6885-mt6359-sound`）；codec `mt6359_snd`；accdet `mediatek,pmic-accdet`；speaker_amp i2c6/7@34/40/42；`snd_audio_dsp`；`mt_soc_playback_offload`；`snd_scp_ultra`；`mtk-btcvsd-snd@18830000`；audio_sram 11212000；PMIC pwrap@10026000 → mt6359-pmic |
| 6.6 驱动 | 全套在 ramdisk/device_modules：`snd-soc-mt6885-afe`、`mt6885-mt6359p`、`snd-soc-mt6359`、`mt6359p-accdet`、`mtk-sp-spk-amp`、`snd-soc-audiodsp-common`、`mtk-soc-offload-common`、`snd-soc-mtk-scp-ultra`、`mtk-btcvsd`、`snd-soc-cs35l41`、`clk-mt6893-audsys`、PMIC `mt6397/mt635x-auxadc/...`；Android `modules.load` 共 135 项含完整 audio 链；TWRP `twrp_insmod.sh` 只加载 14 个（**缺 `snd-soc-cs35l41` 与 rmix/预设 → TWRP 仍无声**；候选见 `work\audio\2T71_candidates\`，未并入） |
| 适配（以往） | machine/accdet/dsp/offload/ultra 旧 compatible；audsys clk legacy id；codec pwrap regmap + parse_dt 容错；accdet init 防 NULL；sram fallback；AFE syscon fallback；R270e AFE 36 个 topckgen/infracfg 时钟按 6.6 provider ID；R270f `CLK_CLK26M`→6.6 `tck_26m_mx9_ck`(100)；`scp_dvfs` 300ms 超时；R271 CS35L41 I2S0/I2S3 DAI link 绑定；R288 `clk-mt6893-pg` 开 PG_AUDIO；**2t71 audio 0 改动**（保持 2t70 原样） |
| 实测（当前） | **2t70/2t77**：`snd_soc_register_card PASS 0`（2t70 8.41s；2t77 8.05s；首轮 -517 后 deferred retry）；`cards: [mt6885mt6359p]`、70+ PCM；HAL `vendor.audio-hal`/`audioserver` 起；**2t75 实测铃声无声**（见下） |
| ⛔ 未解 | **Android 播放仍无声**：2t75 317.14s：`adsp_register_feature, feature 'primary' not in any core_set` → `DSP_Playback_Primary: ASoC: error … -1`；HAL 用 `AudioALSAPlaybackHandlerDsp`，`mPcm=0` → `write()` 反复 `AUD_ASSERT(mPcm != NULL) fail`；HAL 随后 fallback 打开 `Playback_1`(pcm0) 并让 `DL1→I2S3→cs35l41` 跑起来（AFE 配置/trigger/amp event=2 均发生），但主 write 被断言拦住 → 无数据 → 无声。**2t77 无 audio 改动/未重测播放**；2t75 以后无新音频实测 |
| 方案 A（离线适配第一版完成，待打包/实测） | 让 vendor HAL 不走 DSP（`AudioALSAPlaybackHandlerNormal` / `Playback_1` 直通）。**已定位 `MTK_AUDIODSP_SUPPORT` 真身**：`/vendor/etc/audio_param/AudioParamOptions.xml` L60 与 `AudioParamOptions_vext.xml` L49（均 `yes`；vendor ext4 sha `65f92fa5…`/`93fd3517…`；`/data/vendor/audiohal/audio_param/` 只有 3 个 volume XML，无 Options）；HAL `audio.primary.mt6893.so` 的 `isAdspOptionEnable()` 等确实按 `appIsFeatureOptionEnabled("MTK_AUDIODSP_SUPPORT")` 判断。**A1 候选**（只把两项改 `no`，不动增益/电源/固件）：`work\audio\2T77_AUDIOPARAM\A1\`（`1c552aab…`/`0ac5ef3a…`）。**落地**：M1 `/data` XmlCusDir 先试（是否对 Options 生效未证）；**M2 ramdisk fstab overlay（推荐正式候选，只改 boot ramdisk，不动 vendor/ko/DTB）**；M3 改 vendor/super 保底；M4 `persist.vendor.audio.tuning.def_path` 重定向。详见 `work\audio\2T77_AUDIO_PLAN_A.md`。**状态：离线候选已出；未打包、未刷机；无 2t77 音频实测；2t75 实测仍无声** |
| 未做 | 播放/录音实际出声（方案 A）；accdet/耳机麦未启用；CS35L41 驱动已加载但 DAPM/mixer 只在 TWRP 候选有完整预设；ADSP/SCP 固件未起（offload/VOW/ultra 不可用；见 §9A）；TWRP audio 候选未并入 |

## 9A. ADSP 未适配（方案 B 延后）

**结论**：6.6 的 ADSP 子系统**没有 bring-up**，这是 Android `DSP_Playback_Primary` 打不开（进而无声）的直接原因。**方案 B（6.6 移植 ADSP）最终要做，但当前明确延后**；先走方案 A（HAL 不用 DSP）拿回基本出声。

**2t75 实测证据（`work\2t75_android\dmesg_audio_wifi.txt` / `logcat_audio_wifi.txt`）**

| 证据 | 现状 |
|---|---|
| `/dev/adsp` | 不存在（HAL `adsp_service: driver /dev/adsp file node -1!!`） |
| `get_adsp_core_total()` | `0`（`invalid cid 0, total 0`） |
| `dsp_pcm_dev_probe()` | `init_mtk_adsp_dram_segment fail: -12`（ENOMEM）、`adsp-slc read error`、`adsp_get_reserve_mblock va_start is NULL` |
| feature 注册 | `adsp_register_feature, feature 'primary' not in any core_set` → `mtk_dsp_pcm_open, primary register feature fail` |
| audio_ipi | `audio_get_dsp_id(), task 39 not support`；`is_audio_dsp_support(), dsp_id 6 not support`；`audio_ipi_dma_alloc_region(), g_dma[2] is NULL!!! task = 7`；DMA ioctl `-1 errno 19` |
| 电源 | `clk-mt6893-pg.c` 的 `PGATE(SCP_SYS_ADSP, "PG_ADSP", …)` 仍是注释状态（R270 只开了 PG_AUDIO；2t71 只加 PG_CONN） |
| 固件 | stock 有 `audio_dsp.img`（~2.9MB），6.6 侧未接入加载链路 |

**方案 B 工作拆解（粗估 ≥3–7 人日，高风险，多次编译+刷机）**
1. DT/保留内存：ADSP 节点、`adsp-slc`/dram 段、4.14 DT 与 6.6 驱动期望差异；`init_mtk_adsp_dram_segment -12` 的根因。
2. ADSP 平台/SoC 表/core：`get_adsp_core_total()`、`adsp_get_reserve_mblock`、`adsp-slc read`。
3. audio_ipi task→dsp 表（task 39 / dsp_id 6）、mbox/IPI。
4. 时钟/电源：`SG_ADSP`/`PG_ADSP`（clk-pg）、ADSP MTCMOS。
5. 固件加载：`audio_dsp.img` 分区/加载链路。
6. 联调/回归：ADSP 音效/offload/VOW/ultra；注意不能回归 TWRP/Android 已通功能。

**方案 A 与 B 的关系**：A 通后，基本出声/铃声设置不依赖 ADSP；ADSP 音效、offload、部分 VOIP/VOW 仍不可用。B 留待 A 之后（或确需 DSP 音效时）再做。

**方案 A 最新进展（2026-12-23 01:xx，`work\audio\2T77_AUDIO_PLAN_A.md`）**：A1 候选与落地计划已出（详见 §9 表「方案 A」行）。要点：`MTK_AUDIODSP_SUPPORT` 在 vendor 只读分区两份 `AudioParamOptions*.xml` 中（L60/L49，`yes`→`no`）；HAL 的 `isAdspOptionEnable`/`isAdspServiceEnable`/`isAdspRecoveryEnable` 都调用 `appIsFeatureOptionEnabled("MTK_AUDIODSP_SUPPORT")`（反汇编确认，运行期闸门仍需实测）；落地按 M1（/data XmlCusDir 快试）→ **M2（ramdisk fstab overlay，推荐正式候选，只改 boot ramdisk）** → M3（vendor/super）→ M4（persist 属性）；成功判据为 handler 不再 `Dsp`、无 `mPcm` assert、AFE 链 + 实际听声。**截至 01:20：未打包/未刷机/无新音频实测；2t75 实测仍无声；2t77 无 audio 改动**。方案 B 仍延后。

## 10. IOMMU / SMMU / SMI

| 模块 | 状态 |
|---|---|
| `mtk_iommu.ko` | ⚠️ 4.14 DT m4u 节点 `mediatek,iommu_v0` → 6.6 不匹配 → 未 probe（`m4u_data=NULL`；`R-DISP9: iommu_present=0`） |
| `iommu_debug.ko` | 🧩 m4u_data==NULL 时 fault callback no-op |
| `mtk_iommu_util` / `iommu_secure` / `mtk-smi` / `mtk-smi-dbg` | ✅ |
| 绕过 | DT `iommus`→`iommuX`（R-DISP10）+ `USE_M4U=0`（2t77 DTB 仍为 0）+ **R-DMA32F / R-CMA** 保证显示 dmabuf 物理连续且 <4GB（2t63/2t64）。**真修需让 m4u 驱动匹配 `mediatek,iommu_v0`**（未做；无新报告） |

**说明**：2t63 之前 2t62 仍见 `DMA addr ... overflow`；R-DMA32F 后 `R-DMA32F: pool alloc` 全 <4GB、`DMA addr overflow=0`；2t64 后 `nents=1`（无 `map fail` / 缺层）。SMMU 未单独适配（沿用绕过）。`iommu_debug`/`drm` 的 `pm_runtime` 告警本阶段 2t77 日志未见。

## 11. 调试 / 日志 / 崩溃抓取

| 模块/脚本 | 状态 |
|---|---|
| kernel `R-PTL` / `R-OE` 诊断（2t57 起，kernel `c587c746…`） | ✅ 保留：`R-PTL` pte-lock 快照 / `RCUMODE` / `HRTBEAT`；`R-OE` per-CPU 32 条 optee 记录（k0–k17；k14/15 SMC raw、k17 PC3 phase、`b`=category 1 mitee / 2 gatekeeper / 3 keymaster / **4 tgid-leader**） |
| `R-PC3G`（optee） | ✅ banner `2t77 r_pc3_gate=1 r_pc3_sec=90 r_pc3_tgid=1`（2t77 19.196s 见）；`R-PC3G: engaged tgid-leader …` 首次命中；`k17` cat=4 在 2t77 r2 有 16 条（cat3=32 条） |
| `R-UFSQ` / `R-UFS-PA`（ufs） | ✅ `EARLY-PANIC2` / `EVT#` / `FIRST-UIC-ERR` / `throttled` / PA adapt 回读；`force reset for PA lane err`（lane0/1 不 panic） |
| `r_android_timer.ko`（R-ANDROID3 / RDUMP，`050736f1…` 368,576 B） | 🧩 `modules.options`：`timeout_ms=150000 diag=0 state_interval_ms=0 r_dump_ms=500000 mitee_kill=0 task_diag=0 state_helper=0`；`mitee_kill=0` 保留 mitee；每 ~5s `R-ANDROID3: killed MI_RIC=1 mitee=0`。**RDUMP** 是 hrtimer：2t77 507.113s fired → task dump → 507.122s `Kernel panic - not syncing: RDUMP timer task dump` → 5s → fastboot（**预期**）。2t78 `r_dump_ms=1800000`（30min 长跑） |
| `system_heap` RDUMP | `modules.options` `options system_heap r_dump_ms=000000`（关；旧 2t76a 前用于 workqueue dump） |
| `twrp_rlog.sh` | ✅ append r.log（/cache/r.log）；rlog 写 UFS 在早期 hang 时可能停，需 pstore/console 交叉验证 |
| `twrp_logcap.sh` / `twrp_uipanic.sh` / `twrp_waitdrm_recovery.sh` / `twrp_km_retry.sh` | ✅ TWRP：logcap 镜像 recovery.log；60s uiwatchdog（UI 起来后取消）；等 card0；KM 解密失败自动重试（/cache 最多 3 次，/tmp 1 次）——2t73b 见 `KM-RETRY: decrypt success -> retry counter reset` |
| `r_dump.sh`（TWRP） | ✅ TWRP KDUMP：等 `sys.boot_completed=1`/zygote，未 boot 则 skip；R/D 任务栈 → sysrq m/c（KDUMP 线用，非 Android 当前主路径） |
| `twrp_panic` 220s / `twrp_panic.sh` | TWRP 兜底回 fastboot（旧链路；当前 TWRP 由 `twrp_uipanic` 60s + KM retry 保障） |
| 控制台 | kernel cmdline 去 tty0/ttyS0（`console=null`，2t57 起；`Image-gki66-2T57-NoTTY0.gz`），`loglevel=4`、`ramoops.console_size=0x80000`（512KB）、`log_buf_len=4M`、`printk.devkmsg=on`；2t77 r2 console-ramoops 527,690 B |
| （教训）`adb reboot bootloader` | keymaster TWRP 上会 `bootloader_message pending` → init shutdown 卡死；**不要依赖 adb reboot bootloader**，等 panic/快速重启链路回 fastboot |

## 12. 已打 patch 清单（新增部分；旧 R207–R254/R-DISP 见 `ITERATION_HISTORY.md`）

| 轮次 | 文件 | 改动 |
|---|---|---|
| R255 | `pinctrl-paris.c` | `chip->base = -1 → 0`（gpiochip GPIOs 0–226）+ `R255:` 打印 |
| R256/Z | `extcon-mtk-usb.c`、ramdisk | DT 无 `tcpc` 属性 fallback `"default"`；`tcpci_late_sync.ko`、`mtk-kpd`、顺序；`ares_stubs.ko`（get_eng_version） |
| R258 | `mtk-kpd.c` | 4.14 DT 兼容（`mediatek,kpd-*`、hw_pwrkey=8→116、缺 clk/gpio/eint/pinctrl 容忍） |
| R-DISP13..18 | `focaltech_core.c` 等（port 4.14 focaltech_spi） | raw pinmux（0x10005300）、MT6360 LDO1/2/3/5 CRC8 上电、gpio27 high、DT focaltech@0 + spi6 clk 6.6 编号 |
| R-DISP18 | ramdisk | 加 r249 i2c-mt65xx + `clk-mt6893-imp*` + i2cclk debugfs enable |
| R-DISP20 | ramdisk `fstab` | 旧 TWRP `fstab` 去 `/data`、`/etc/additional.fstab`→`/dev/null` 的 no-/data 绕过（RDISP20 用；当前 DUAL 已恢复原版 fstab + keymaster 解密，仅历史） |
| R270/270d–f/R271/R272 | `mt6885-afe-clk.c`、machine/accdet/codec/dsp/offload/ultra、`snd-soc-mtk-common`、`scp_dvfs.c`、`snd-soc-cs35l41` | AFE 36 个 topckgen clock 按 6.6 ID；26M→`tck_26m_mx9_ck`；CS35L41 I2S0/I2S3 DAI link；scp_dvfs 超时 |
| R-CAM1 / RCAM2–8 | cam 时钟驱动/DT/camera 栈、`imgsensor_isp6s` | `*_legacy` 节点、4 个 cam clock legacy id、`medium`/`imgsensor` 4 颗 ares sensor + hwcfg；**RCAM8 clean 4,962,856 B `8acaf325…`**（`SENINF_MAX_NUM=8`）；4 staging ko + `camera_eeprom` + load 块 |
| R-SF1 | 自写 `fpc1022.c` | SPI 指纹 + MT6360 LDO3 上电（CRC8）；DT `fingerprint@0`/`fp_default`/spi1 clocks 6.6 编号 |
| R-KM1..KM4 | `drivers/tee/optee`（ffa_abi.c/smc_abi.c）、`mtk_boot_common.c`、`rpmb-mtk.c`、`km2_mcstub`、wrappers、`init.recovery.mt6893.rc` | 见 §14；gatekeeper/keymaster 等 `/dev/tee0` 后启动的 wrapper |
| R-ANDROID1 / R-DUAL | 原厂 MIUI ramdisk + first_stage fstab 去 avb + `r_android_timer.ko` + DUAL 双模分支 | `modules.load`（normal）/`modules.load.recovery`（空）；`r_android_timer` 超时/RDUMP；DUAL 安全护栏 |
| R-ADB | `mtu3` | `device_rename` → `musb-hdrc`；Android adb/UDC 可用 |
| R-GPU1b–1g / G–J | `clk-mt6893-mfgcfg`、`mtk_gpufreq_mt6893`、`mali_kbase_mt6893`、`ged`、`mtk_gpu_hal`、`mtk_gpu_qos`、`sspm_v3`、`mtk_qos` | Mali **valhall r32p1** for MT6893：mfgcfg 4.14 DT 兼容 + BG3D index；gpufreq 11 clock optional + 350MHz 单 OPP + 4.14 DT 容错；kbase WA blob 失败非致命（E）、`kbdev->v1` 空保护（G，`0784a111…`）；GED GE_ALLOC 兼容；`sspm_v3`/`mtk_qos`；当前 `ged 6a831e76…`、`gpufreq 898fa8e9…`、`mfgcfg 314ccf5b…` |
| R-UFS（t10/quiet/apearlyfix） | `ufs-mediatek-mod.c`、DT `auto-hibern8-timer`/`rpm-autosuspend-delay` | t10 时序；R-UFSQ 节流/诊断；PA lane 修复（`reg&0x3` → force reset，不 panic）；fatal DL/NAC 早 panic（`EARLY-PANIC2`）；DT relax5s60（5000ms/60000ms）；`ufs-mediatek-mod.ko 41c2aedf…` |
| R-DMA32F | `system_heap.ko` + `mtk_dma32_alloc.h` + `mtk_page_pool.c` | 避开 vendor `__gfp_zone` 对 `__GFP_COMP` 的 LAST_VIRT_ZONE 劫持：分配时去 `__GFP_COMP`，用 `mtk_dma32_prep_compound()` 手工 prep compound → 所有显示页 ZONE_DMA32 <4GB |
| R-CMA / R-CMA-POOL | `system_heap.ko` `mtk_system_heap.c` | 2t64：20×10,608,640B 大池 + 24×1MB 小池 + on-demand `cma_alloc/cma_release`；`len≤1MB` 走小池、1MB–10.6MB 走大池、失败走 on-demand → dmabuf 连续、`nents=1`（修缺层/DMA overflow） |
| R-CMA-PREALLOC（2t73） | `system_heap` + `twrp_insmod.sh` | `r_cma_prealloc`（默认 1）；TWRP 以 `r_cma_prealloc=0` 加载 → 不预占 236MB CMA，TWRP DRM dumb buffer 可分配（修 2t71 TWRP UI 黑屏/CREATE_DUMB failed） |
| R-DISP2t65–2t69 | DTB / `mediatek-drm.ko` | DTB `MTK_DRM_OPT_IDLE_MGR=0`；R-DRM2/R-DSI66/67/68/69 遥测；定位 OVL0_2L `PITCH_MSB(4)` 覆盖 `RDMA_CTRL0` 与 HWC ioctl 断链 |
| R-HWC70（2t70） | `mediatek-drm.ko` | caps 52B / session 68B+16B 前缀 / layering 128B→288B / per-call `l_rule` / MML 过滤 / 错误传播 / 去未验证用户指针；`R-ABI70`；`cc2b68a7…` 镜像 |
| R-ALPHA71（2t71） | `mediatek-drm.ko` | 采样 `R-ALPHA71`（vendor alpha、modifier、legacy fd/write、compiled_con）；不改合成 |
| R-ALPHA76（2t76） | `mtk_disp_ovl.c`（`mediatek-drm.ko` `be7d47d9…`） | 仅对已验证 legacy HWC 事务：vendor AEN/alpha8 生效（保留 4.14 RGBX/BGRX 例外）、modifier bit0→MAN、legacy 不写 `CONST_BLD`；native 行为不变 |
| R-CHG1 v1–v5 | `ares_battery_psy.c` / `ares_primary_chg.c` / `mt6360_*` / `twrp_insmod.sh` | charger/battery psy 栈；MT6360 ADC + VBUS bridge；v4 live ADC + batt monitor（2s）；v5 health HAL 重启；`mt6360-core` EBUSY 修复、dummy 0x1a/0x64 复用 |
| R-WIFI2t71 / 2t74 / 2t75 | `clk-mt6893-pg` PG_CONN、DTB 5×consys supply、`wifi_staged/*` | 2t71：`clk-mt6893-pg` 加 `PG_CONN`（`89f43e9e…`，保留 PG_AUDIO）、DTB 加 `vcn13/vcn18/vcn33_1_bt/vcn33_1_wifi/vcn33_2_wifi` supply、wifi_staged 23 ko+7 fw；2t74：order 修正 + `mt6397/mt635x-auxadc` 先加载 + fw 复制；2t75：`load_wifi.sh` 固化前置；**未进 Android modules.load** |
| R-OPTEE PC3（2t60/2t61） | `smc_abi.c`（`optee.ko`） | PC3 gate：`strstr(comm,"mitee")`；`r_pc3_gate=1 r_pc3_sec=90` 时 ≥90s 的 `gatekeeper@1.0-`/`keymaster@4.0-s` 也走 `optee_call_mutex`；`k17` phase/category（1/2/3）；banner 2t61 |
| **R-PC3G 2t77** | `smc_abi.c`（`optee.ko` `da3f6adc…`） | `r_pc3_tgid`（默认 1）：`group_leader->comm` 含 `"mitee"` 的线程也走 PC3 锁（k17 `b=4`）；banner 2t77；`r_pc3_tgid=0` 可回退 2t61；ABI/CRC 与 2t61 全同 |
| R-OE / R-PTL（2t57） | `mm/pgtable-generic.c`、`optee/supp.c`、`smc_abi.c`、kernel timer | R-OE per-CPU 32 条 ring + R-PTL dump；`r_oe_rec`；k17（2t60 起） |
| R-ANDROID timer / RDUMP | `r_android_timer.ko`（`050736f1…`） | R-ANDROID3 超时/进程摘要；RDUMP 定时 dump+panic；`mitee_kill=0`；options 见 §11 |

## 13. 摄像头（camera）—— TWRP 内核首阶段完成；Android 未加载

| 项 | 内容 / 状态 |
|---|---|
| 已有 (4.14) | camsys/camsys_rawa/b/c/cam1..3/cam1_inner../camsv1..8/seninf_top/kd_camera_hw1 等全套节点（带 clocks/interrupts/regs） |
| 6.6 驱动 | legacy 栈齐：`camera_isp.ko`（→/dev/camera-isp，class ispdrv）、`cam_qos`、`archcounter_timesync`、`camera_eeprom`、`clk-mt6893-cam_{m,ra,rb,rc}`、`imgsensor_isp6s`；+ staging/配套 `DIO8018`、`fan53870`、`pmic_ldo_set_common`、`camera_eeprom`、`imgsensor_isp6s`（TWRP 共 12 个 camera 相关 ko） |
| 适配 | DT 节点/compatible 改名 `*_legacy`（camisp_legacy、cam{1,2,3}_[inner_]legacy、camsys_raw{a,b,c}_legacy、camsv0..7_legacy、seninf_top 加 `mediatek,platform`/`seninf_max_len`）；cam 时钟 provider 4 个（legacy 4.14 id：16/3/3/3 gates）；4 颗 ares sensor（ov64b40sunny / ov16a1qofilm / gc02m1sunny / imx355sunny）进 6.6 `common/v1_1` + hwcfg；`imgsensor_isp6s.ko` clean 4,962,856 B（`8acaf325…`，`SENINF_MAX_NUM=8`）；`RCAM8` 成功后 FINAL5cam1 第 3 次成功、FINAL5cam2/FINAL6cam 候选 |
| 实测 | **TWRP（FINAL5cam1 起；2t73b 当前 base 亦加载）**：`R-CAM1: start` → `/dev/camera-isp`、`kernel: image_sensor kd_camera_hw1...`、`R-CAM2: extras done`；`[ISP][ISP_probe] G_u4DevNodeCt=19`、`/dev/camera-isp`、18 devnode、cam1/2/3 irq 299/300/301、camsv0..7 irq 302..309、`cam_qos` platform id 0x6893 ✓；`camera_eeprom4@51` 来自 dtbo overlay；`R-CAM2: kd_camera_hw=[/dev/kd_camera_hw] sensordrv=[kd_camera_hw] camproc=[camera_info camsensor camsensor2 … camsensor8 imgsensor_status_info pdaf_type]` ✓ |
| 未做 / ⛔ | **Android `modules.load` 不含 camera 12 ko** → Android 相机不可用；**sensor 检测（`/dev/kd_camera_hw` ioctl → power/mclk/regulator + CHECK_SENSOR_ID）、出图、camera_mem/iommu、CCU/ISP 用户态** 未开始（`work\camera\REPORT.md` §15.1）；`[ISP] unsupported port:1`/`SV_SetPMQOS unsupport`/`find no larb` 非致命；TWRP 加载有 `imgsensor ... pinctrl err` 告警（非致命） |
| 备注 | 旧状态（截至 2026-12-18 23:49）之后**未见新 camera 报告**；2t70–2t77 未改 camera；camera 模块留在 ramdisk/TWRP 脚本中，Android 未加载 |

## 14. keymaster 4.0 / TEE / `/data` 解密（PC3 + 2t77 tgid gate）

| 项 | 内容 / 状态 |
|---|---|
| 硬件/4.14 | ares TEE = **Mitee/OP-TEE over SMC**（`ro.boot.tee_type=1` → `keymaster-4-0-mitee`，`/dev/tee0` `/dev/teepriv0`，TA 在 `/vendor/mitee/ta`）；4.14 dmesg `optee: is_mitee_boot: yes`；MiTEE 侧 normal-world 线程池约 2 个 |
| 6.6 驱动 | 树外编 `tee.ko` + `optee.ko`（`CONFIG_MTK_OPTEE_SUPPORT=m`）；patch：`ffa_abi.c` stub、`smc_abi.c` 镜像 4.14 mitee（跳过 UID/revision/caps、static reserved SHM、跳过 shm-cache）；DT `optee { compatible="linaro,optee-tz"; method="smc"; }`；**2t77 `optee.ko` = `da3f6adc…` 1,373,008 B**（ABI/CRC 与 2t61 完全相同） |
| PC3 gate | `optee_smc_do_call_with_arg()` 中 `optee_call_mutex` 串行：① `strstr(current->comm,"mitee")`；② `r_pc3_gate=1`（Android `modules.options`）且 elapsed ≥ `r_pc3_sec=90` 的 `gatekeeper@1.0-`/`keymaster@4.0-s`；③ **2t77 新增**：`r_pc3_tgid=1` 且 `group_leader->comm` 含 `"mitee"` → **mtd_mitee 的 binder 线程等也进锁**（cat=4）。`r_pc3_tgid=0` 可回退 2t61 行为；TWRP 不传 options → `r_pc3_gate=0`，但 `r_pc3_tgid` 默认 1（tgid gate 仍生效；**2t77 TWRP 未复测**） |
| 启动时序 | wrapper：`twrp_teesup_start.sh`（等 `/dev/tee0`+`/dev/rpmb0`+`boot_type` → chmod → exec tee-supplicant）、`twrp_km_start.sh`（等同样条件 → sleep 3 → exec keymaster-4-0-mitee）、`twrp_gk_start.sh`（等 tee0+rpmb0+boot_type → sleep 3 → exec gatekeeper）；`init.recovery.mt6893.rc` service 走 wrapper；`twrp.tee.ready`/`twrp.km.ready` trigger；`twrp_km_retry.sh` 解密失败自动重试 |
| RPMB | `rpmb-mtk.ko`（SOTER ioctl 5/6/7/8/9 移植 + 关 netlink → 直连 `rpmb_cmd_req`）+ `km2_mcstub.ko`（Trustonic mc_* 空桩）+ `mtk_boot_common.ko`（boot_type attrs） |
| TWRP 实测 | **2t73b**：`KM-RETRY: decrypt success -> retry counter reset` 33.15s → `twrp.decrypt.done=true` 34.27s → `uiwatchdog: TWRP UI loaded after 25s` 38.77s；FINAL4fast600（旧）：`decrypt_pin 23.26s` → `twrp.decrypt.done=true` 28.65s → 主界面 30.72s、`User 0 Decrypted Successfully`、`/data/media/0` 可读。**旧「PIN 解锁失败」已解决**（KM4 wrapper） |
| Android 实测 | 2t75：`sys.boot_completed=1`、Launcher；2t77：r1 272s / r2 507s 均到 Android 运行；`R-OE` k17：cat3（keymaster gate）32 条、**cat4（tgid-leader）16 条**（2t77 r2 507s dump）；**未再出现 2t76a 型并发 SMC stall** |
| ⚠️ 残留缺口 | keymaster/gatekeeper 的 **binder 线程**（`HwBinder:<pid>`，leader comm = `keymaster@4.0-s`/`gatekeeper@1.0-`，不含 mitee；≥90s gate 只 strcmp 当前 comm）仍可能绕过 → 若再 stall 做 2t77b（把 gk/km 也按 group_leader 匹配）。2t77 的 507s 运行中未发生 |
| 备注 | 旧 `miteelog` rebuild loop、MI_RIC/gsort workaround 保留；2t77 日志仍见 `R-ANDROID3: killed MI_RIC=1 mitee=0`（无 `mitee=1`，mitee 未被杀）|

## 15. 指纹（Fingerprint）—— FPC1022 on SPI1（R-SF1，✅ 内核侧）

| 项 | 内容 / 状态 |
|---|---|
| 硬件 | **FPC1022**（HWID 0x1f12）SPI1@11010000；reset=GPIO14、irq=GPIO15（EINT）；供电=**MT6360 LDO3 "VFP"**（i2c5@0x64） |
| 驱动 | `fpc1022.ko`（自写，`work\sensors_fp\fpc1022\fpc1022.c`；当前 393,368 B `af2bc56a…`）：SPI driver 绑 `goodix,goodix-fp`；input `fpc_irq@fingerprint`；IRQ 动态 31/32；sysfs hw_reset/irq/fpid_get/do_wakeup；含 MT6360 LDO3 上电（CRC8）；无 TEE 依赖 |
| SPI 主机/DT | `spi-mt65xx.ko`；DT `fingerprint@0` + `fp_default` + spi1 clocks `<0x3a 0x10 0x3a 0xd8 0x3c 0x29>`（parent 16/sel 216/gate 41）；`/fingerprint` irq 属性 |
| 实测 | R-SF1：`R258-FPC probe OK: FPC1022 hwid=0x1f12, input=fpc_irq@fingerprint, irq=32, gpio rst=14 irq=15`；`/dev/input/event1`、`fpid_get=1`、`irq=1`、`/proc/interrupts 32: mtk-eint 15 Edge`。**2t77 Android**：`fpc1022_fp spi0.0: R258-FPC attempt 0: chip version 0x1f, 0x12 (hwid=0x1f12)`、`match hardware_id = 0x1f12 is true`、`input device registered: fpc_irq@fingerprint`（input1，6.23s）✓ |
| 未做 | TEE 侧指纹 TA/HAL、`mi_disp_notifier` 亮屏唤醒、hqsysfs；**Android 指纹功能未验证**（仅内核 probe）。旧状态，未见新报告 |

## 16. 传感器（Sensors）—— SCP 传感器中枢：驱动已入包，但 SCP 被禁用

| 项 | 内容 / 状态 |
|---|---|
| 4.14 架构 | `CONFIG_MTK_SENSOR_ARCHITECTURE="2.0"` + `CONFIG_NANOHUB=y` + `CONFIG_CUSTOM_KERNEL_SENSORHUB=y`；无 AP 侧 accel/gyro/mag/alsps i2c 驱动/DT 节点；`hf_manager` + `mtk_nanohub`（SCP IPI）→ 传感器在 SCP 固件侧 |
| 6.6 资源 | `scp/rv`（4.14 DT 适配 + R-SH 补丁）+ `sensor/2.0/{core/hf_manager,mtk_nanohub,sensorhub}` 已编；TWRP `twrp_insmod.sh` 加载 `kernel_fb → scp → hf_manager → nanohub`；**Android `modules.load` 只有 `kernel_fb`+`scp`（audio 依赖），不含 `hf_manager`/`nanohub`** |
| 实测（TWRP 2t73b） | `SHUB: start 4 extras` → `R-SH1d: scp_init enter` → `R-SH1d: scp node DISABLED at runtime; creating pdev manually` → **`[SCP] R291-DUAL: scp probe skipped (scp disabled)` → `[SCP] scp disabled!!`** → `hf_manager rc=0`、`mtk_nanohub init done, data_unit_t:44, SCP_SENSOR_HUB_DATA:48`、`nanohub rc=0`。→ 模块加载成功，但 **SCP 未运行，无传感器数据** |
| 状态 | ⛔ 传感器数据未通。`scp.ko` 当前 R291（`cbe174bb…`，probe 早退 `-ENODEV`；R290 会 kfree Oops、R289 会 SCP exception/reset/刷屏，均弃）；SCP 与 4.14 固件/6.6 rv 驱动兼容性未验证。旧 `work\sensorhub\REPORT.md`（首阶段离线）之后未见新进展；当前以 R291 disabled 为稳定基线 |
| 后续 | 若要传感器：需 6.6 SCP 固件/驱动 bring-up（或恢复 4.14 路径），联调 nanohub/HAL；工作量大。Android 侧还需把 `hf_manager/nanohub` 加入 `modules.load`（目前未加） |

## 17. TWRP（3.7.1 / 6.6 内核）

| 项 | 状态 / 证据 |
|---|---|
| 形态 | DUAL 镜像 recovery 分支；`modules.load.recovery` 为空，`system/bin/twrp_insmod.sh` 负责加载（**129 个不同模块**，含 camera 12、SHUB 4、audio 14、charger 7、keys 等；不含 GPU 9、CPU_DVFS、r_kglog；`system_heap r_cma_prealloc=0`、`leds-mtk r_early=0`） |
| 显示/UI | 2t73 起 `system_heap r_cma_prealloc=0` → 无 R-CMA 占满 CMA；`display ready: dri=[card0]`；`twrp_uipanic` 60s watchdog 在 UI 加载后取消；**2t73b 实测 UI 38.77s、`twrp.decrypt.done=true` 34.27s**；触摸/按键正常 |
| 解密 | keymaster/gatekeeper wrapper（等 tee0+rpmb0+boot_type + sleep 3）→ `/data` FBE 解密成功、PIN 页/主 UI；`twrp_km_retry.sh` 失败自动重试（/cache 3 次、/tmp 1 次） |
| Wi‑Fi（TWRP） | **2t74/2t75**：`sh /lib/modules/wifi_staged/load_wifi.sh` → 自动 `mt6397`/`mt635x-auxadc` 前置、7 fw → **23/23 modules OK**；`/dev/conninfra_dev=yes /dev/wmtWifi=yes wlan0=no`；`ccmni0..20`；`wlan0` 需 Android HAL/wlan_assistant 上电下载固件（TWRP 无）。**仅 TWRP 手工/自动 staged；Android 不加载** |
| TWRP audio | `twrp_insmod.sh` 只加载 14 个 audio 模块，缺 `snd-soc-cs35l41`/rmix/tinyconn 预设 → 仍无声；`work\audio\2T71_candidates\`（rmix + 改好的 insmod）**未并入**（2t71 决定只做 Android） |
| TWRP camera | 2t73b：`R-CAM1: start` → `/dev/camera-isp`；`R-CAM2: extras done`（12 个 camera ko 加载）；仅内核 probe，无用户态出图 |
| TWRP 2t77 | **未复测**；2t77 仅换 `optee.ko`（`r_pc3_tgid` 默认 1，TWRP 不传 `r_pc3_gate` → 只 tgid gate；按代码推断对 TWRP 也生效）。TWRP 上次实测为 2t74/2t75（2t76a/2t77 的 kernel/DTB 与 2t75 相同，差异只有 DRM alpha/optee） |
| 启动慢 | 旧 O1–O7 已并入 FINAL3/FINAL4fast；当前 2t73b TWRP 约 33s 解密、39s 到 UI（仍慢于 4.14 的 5–8s）；`twrp_uipanic` 60s 兜底；不再以“启动慢”为阻断 |
| 备注 | TWRP adb = root；Android adb = uid 2000（user build，`adb root` 不可用）→ root 手工通道只有 TWRP。**不要依赖 `adb reboot bootloader`**（会卡 shutdown；见 §11） |

## 18. Android 用户态（DUAL normal 分支）

| 项 | 内容 / 状态 |
|---|---|
| 路线 | 6.6 kernel（`c587c746…`，2t57 NoTTY0）+ 4.14 DTB（2t77 `90011e0c…`）+ **原厂 MIUI 14 / Android 13 boot ramdisk** + 6.6 模块 135 项；DUAL 双模 boot header v2；正常启动 → Android，recovery → TWRP；**cmdline**：`cma=256M random.trust_cpu=on random.trust_bootloader=on androidboot.selinux=permissive log_buf_len=4M printk.devkmsg=on firmware_class.path=/vendor/firmware softlockup_panic=0 watchdog_thresh=60 rcupdate.rcu_cpu_stall_timeout=60 drm.debug=0x10 loglevel=4 rcupdate.rcu_normal=1 slub_debug=- ramoops.console_size=0x80000` |
| 当前实测 | **2t75**：`sys.boot_completed=1`、Launcher 前台（约 110–130s）；音量键/音量条、GPU Mali、显示、触摸、USB adb、battery、TEE 均工作。**2t77**：r1 抓到 272s、r2 到 507s（RDUMP 定时结束）；OVL underflow 12 次；无 RCU stall。**2t76a**：用户确认画面/小圆点渐隐正常。**2t70** 首次打通 Android 显示（HWC ABI） |
| 已加载（135） | r_android_timer、tee/optee、UFS/RPMB、clk/pinctrl/i2c、charger/typeC/USB、display/DRM/GPU 9 ko、audio 链（含 cs35l41）、mtk-kpd/fpc1022/focaltech_touch/ares_pwrkey/mi_gamekey、aw8697/aw2028_led、zram/zsmalloc 等；modules.options 见 §20 |
| 未加载 | camera 12、wifi/ccci 23（wifi_staged 仅 TWRP）、hf_manager/nanohub、CPU_DVFS、r_kglog、device-apc-mt6765、scpsys-dummy；TWRP 专属的字库/脚本不影响 |
| 已知问题 | audio 无声（§9/§9A）；Wi‑Fi/移动数据未加载（§21.4）；camera/传感器未加载/SCP disabled；OVL0_2L underflow 白线（§21.2）；UFS 首启 early panic（§21.3）；RCU stall 已由 2t77 控制、长跑 2t78 待验（§21.1）；CPU_DVFS 未启用（§2）；IOMMU 绕过（§10） |
| 安全/权限 | user build：`androidboot.selinux=permissive` 被 AOSP init 编译期常量忽略 → **SELinux 仍 Enforcing**（旧分析；当前未改 permissive kernel patch）；adb = uid 2000，无 root；TWRP 是唯一 root 通道。VINTF/kernel 6.6 不在 FCM、隐藏弹窗等旧系统侧绕法见 `work\android\DUAL_MODE_REPORT.md` §137–138 |
| 备注 | 旧 `RANDROID1`（12-18 已构建未测）已被 DUAL 线取代；DUAL 详细历史见 `work\android\DUAL_MODE_REPORT.md`；2t70 之后的最新实测主要在 `work\optee_diag\2T7x_*.md` 与 `work\2t75_android\`、`work\2t77_r1/`、`work\2t77_r2/` |

## 19. 待适配 / 缺失清单（按优先级）

| # | 问题 | 需要的驱动/改动 | 归属 |
|---|---|---|---|
| 1 | **audio 无声**（HAL 走 DSP；ADSP 未起） | **方案 A**：HAL 不用 DSP（`AudioParamOptions` `MTK_AUDIODSP_SUPPORT`→`no`；A1 候选+M1–M4 落地计划已出，`work\audio\2T77_AUDIO_PLAN_A.md`；**未打包/未刷/未实测**）。**方案 B**（6.6 ADSP 移植）延后（§9A） | audio |
| 2 | **RCU stall**（已由 2t77 控制） | 2t77 PC3 tgid gate 已消到 507s；**2t78（r_dump_ms=1800000）长跑确认**；残留 gk/km binder 线程缺口 → 2t77b 备选 | keymaster/optee |
| 3 | **OVL0_2L frame underflow 白线** | 查 RPO/layer_cap 与 OVL0_2L underflow 路径（2t77 12 次）；不改 IRQ/恢复策略；需新诊断/候选 | disp-port |
| 4 | **UFS early panic** | 根因=G4 链路余量/低功耗时序 + NAC 放大；relax5s60 已降概率；需长跑/进一步时序或硬件余量分析；apearlyfix 已避免 lane-only panic | ufs |
| 5 | **Wi‑Fi Android 不可用** | Android normal 无 late-load hook（stock vendor insmod 路径/uid 2000 无 root）；需非 strict 的安全加载方案（或改 vendor/init/UMH）；先解决 2t76 重启循环；TWRP staged 已验内核侧 | wifi |
| 6 | **camera Android / sensor 检测** | Android 加 camera 12 ko（要评估顺序/依赖）；`/dev/kd_camera_hw` ioctl → power/mclk/regulator → CHECK_SENSOR_ID；camera_mem/iommu/CCU/出图；`camera_eeprom`；RCAM 栈已备 | camera |
| 7 | **传感器（SCP/nanohub）** | SCP 当前 R291 disabled；需 6.6 SCP 固件/驱动 bring-up（或 4.14 路径）、`hf_manager/nanohub` 进 Android；工作量大、延后 | sensorhub |
| 8 | **cpufreq / CPU_DVFS** | `CPU_DVFS.ko` 未进 `modules.load`；集成线因 `cpuhvfs_set_init_sta` IPI flaky 停止（§2 / `work\cpufreq\REPORT.md`）；未见新报告 | cpufreq |
| 9 | **imgsensor/camera_eeprom（Android）** | 4 颗 sensor 已移植；Android 未加载/未验；FINAL5cam1/2、FINAL6cam 候选 | camera |
| 10 | **m4u/IOMMU 未 probe** | 适配 `mediatek,iommu_v0` of_match；现用 `iommus`→`iommuX` + `USE_M4U=0` + R-DMA32F/R-CMA 绕过 | — |
| 11 | **modem / ccci（Android）** | ccci/ccmni/mddp 只在 `wifi_staged`（TWRP 手工可起 ccmni0..20）；Android 未加载 → 移动数据不可用；需和 Wi‑Fi 一起解决安全 late-load / ccci 栈（旧状态，未见新报告） | modem/wifi |
| 12 | **TWRP audio** | 候选：加 `snd-soc-cs35l41` + rmix + R271/R272 预设（`work\audio\2T71_candidates\`）；未并入（2t71 只做 Android） | audio/TWRP |
| 13 | **指纹 TEE TA/HAL** | Android 指纹功能未验证；仅内核 FPC1022 probe | sensors-fp |
| 14 | `dramc` probe -22；`emiisu` -22；i2c10–13 -22 | 非必需，未修 | — |
| 15 | `device-apc-mt6765`/`scpsys-dummy` | 重复导出符号/占位；Android 已不加载；TWRP 脚本仍含（非致命）；可从 TWRP 清理 | — |
| 16 | **2t77 TWRP 未复测** | 2t77 只验 Android；需一次 TWRP 回归（UI/解密/wifi staged/摄像头）确认 `r_pc3_tgid` 默认 1 无回归 | lead/TWRP |

## 20. ramdisk 模块构成对照

| 套件 / 镜像 | 条目 / 大小 | 组成 |
|---|---|---|
| **2t77（当前）** | 3922 条目；zst 65,004,839 B；176 个 `.ko`（153 base + 23 `wifi_staged`） | `modules.load` **135**（Android）；`modules.load.recovery` 空（注释；TWRP 走 `twrp_insmod.sh`，**129 个不同模块**）；`modules.options` 3 行（`r_android_timer … r_dump_ms=500000`；`system_heap r_dump_ms=000000`；`optee r_pc3_gate=1 r_pc3_sec=90`，`r_pc3_tgid` 默认 1）；**`wifi_staged/` 保留**（23 ko + order.txt + load_wifi.sh + README + 7 fw）；camera 12 ko + SHUB 4 ko 在包内（TWRP 加载；Android 不加载）；`CPU_DVFS`、`r_kglog` 在包内但不被任一方加载 |
| 2t78 | zst 65,004,801 B；同 2t77 | 仅 `modules.options` `r_dump_ms` 500000→1800000；其余条目逐字节同 2t77（kernel 段/DTB/cmdline 同；zstd 大小只差 38 B）；**已构建未刷** |
| 2t76a | zst 64,990,680 B；同 2t75 + DRM | = 2t75 + `mediatek-drm.ko` `be7d47d9…`；其余同 2t75（wifi_staged 保留；无 wifi 自动加载） |
| 2t75 | zst 64,791,257 B | = 2t74 + `load_wifi.sh` prereq；Android 首测音量键/alpha；**2t76a 的 base** |
| 2t74 | zst 64,788,660 B | = 2t73 + DTB 5 条 consys supply + `wifi_staged` order/load_wifi 修正；TWRP wifi 23/23 |
| 2t73 | zst 64,792,070 B | = 2t71 + `system_heap` `r_cma_prealloc` + TWRP 以 0 加载 |
| 2t71 | zst 64,813,542 B；3922 条目；176 ko（153+23） | = 2t70 + DRM `R-ALPHA71` + `mtk-kpd`（Android 134→135）+ `wifi_staged`（35 条目）+ clk-pg PG_CONN + DTB（206,281 B）；`modules.load` 135 |
| 2t70 | zst 61,384,801 B；3887 条目；153 ko | `modules.load` 134（无 kpd、无 wifi_staged）；TWRP 脚本含 camera/SHUB/audio 14/charger 等；HWC ABI 修复 |
| 2t76（废弃） | — | 2t75 + DRM alpha + **WiFi 闭包进 Android `modules.load`** → boot loop；2t76a 回退；`wifi_staged` 不在该路径 |
| 旧 FINAL / R 系列 | 见备份文档 | **旧基线**（FINAL2c/FINAL2d/FINAL4fast600 等，98–119 ko）；已被 DUAL 线取代 |

**说明**
- `modules.load`（Android）顺序要点：`r_android_timer` 最先、`tee/optee` 早、UFS/clk/pinctrl/i2c 前置、display 闭包、GPU 9 ko、`kernel_fb→scp→audsys/adsp/audio`、`mtk-kpd` 在 `fpc1022` 后、`mt6359p-accdet`/`cs35l41`/`mt6885-mt6359p` 在 audio 尾；`zsmalloc/zram` 末尾。`mtk-kpd`/`r_android_timer` 等被旧版覆盖会回归（2t71 已修）。
- TWRP `twrp_insmod.sh`：`tee/optee` 最前 → UFS/clk → display 闭包（`system_heap r_cma_prealloc=0`、`leds-mtk r_early=0`）→ 触摸/指纹/kpd → charger/tcpc/extcon/UDC → **camera 12 → SHUB 4 → audio 14 → zsmalloc/zram**；load 均记录 rc；无 `modules.options` 传参（所以 `r_pc3_gate=0`；`r_pc3_tgid` 默认 1）。
- `wifi_staged/load_wifi.sh`：仅 TWRP root；自动前置 `mt6397`/`mt635x-auxadc`、复制/检查 7 fw、按 `order.txt` 23 模块 fail-stop；**不要放进 Android `modules.load`**（strict：任一失败 → `InitFatalReboot`）。
- `modules.options`（2t77）：`options r_android_timer timeout_ms=150000 diag=0 state_interval_ms=0 r_dump_ms=500000 mitee_kill=0 task_diag=0 state_helper=0` / `options system_heap r_dump_ms=000000` / `options optee r_pc3_gate=1 r_pc3_sec=90`。2t78 仅第一行 `r_dump_ms=1800000`。
- `modules.dep` 同步：2t71 修正 `mtk-kpd.ko: ares_stubs.ko`；新增 wifi_staged 不写 modules.dep（脚本按 order 手动 insmod）。

## 21. 已知问题 / 近期发现

### 21.1 RCU stall（optee gate：2t76a → 2t77）

- **历史**：TEE/mitee/keymaster 并发 SMC。2t60/2t61 的 PC3 只串行 `comm` 含 `mitee` 的主线程 + ≥90s 的 gatekeeper/keymaster 主线程。**2t76a** 在 174.78s 仍 stall：CPU1 `HwBinder:2644_2`（`mtd_mitee@1.2` pid 2644 的 binder 线程）`k14` SMC_RAW_PRE 后无 `k15`、且**无 k17**（未进 PC3）；CPU2 `keymaster@4.0-s` 持 k17 后进 SMC（`k14` 无 `k15`）→ 两者并发 SMC 占满 mTEE ~2 线程 → 卡死 → `rcu_preempt detected stalls`（CPU1/CPU2，1 GP behind，t=15002）→ panic（175.865s）→ fastboot。stall 起点 ≈114.77s（174.78−60）。
- **2t77 修复**：`optee.ko` `da3f6adc…`；新增 `r_pc3_tgid=1`：`pc3_lock = strstr(comm,"mitee") || (r_pc3_tgid && group_leader && strstr(group_leader->comm,"mitee"))` → mitee 进程的 binder 线程等全部进同一 `optee_call_mutex`；k17 `b=4` 标记；banner `2t77`；`r_pc3_tgid=0` 可回退。ABI/CRC/导出/未定义符号与 2t61 完全一致（仅换 ko，可回退 2t76a）。
- **2t77 实测**：banner `R-PC3G: banner 2t77 r_pc3_gate=1 r_pc3_sec=90 r_pc3_tgid=1 first_comm=kworker/7:1`（19.196s）；r1 到 272s 无 stall；r2 到 **507.1s** 无 `rcu_preempt detected stalls`，507.113s RDUMP hrtimer fired → 507.122s `Kernel panic - not syncing: RDUMP timer task dump`（**预期**）→ 5s 后重启；R-OE k17：**cat4=16 条**、cat3=32 条 → tgid gate 确实命中。（日志覆盖说明：r1 dmesg 采样 0–36s、123–272s；r2 console-ramoops 仅保留末段 343–507s；272–343s 无 console 覆盖。507s 无 stall 亦由 lead 现场确认。）
- **仍待**：① 2t78（`r_dump_ms=1800000`，30min）长跑确认；② 残留缺口：gatekeeper/keymaster 的 **binder 线程**（`HwBinder:<pid>`，group leader comm 不含 mitee）仍绕过 ≥90s gate → 若再 stall 做 **2t77b**（把 gk/km 的 gate 也按 group_leader 匹配）；③ 2t77 TWRP 未复测（tgid gate 默认对 TWRP 也生效）。
- 证据：`work\2t76a_rcu\console-ramoops-0.txt`、`work\optee_diag\2T76A_RCU_ANALYSIS.md`、`2T77_PC3_TGID_CANDIDATE.md`、`2T77_BUILD.md`、`work\2t77_r1\`、`work\2t77_r2\`。

### 21.2 OVL0_2L frame underflow（白线/花屏，未修）

- **现象**：2t77 运行中偶发 `[DISP][E][IRQ] OVL0_2L: frame underflow! 256 reqs are smi hang; cnt=0..11`，伴随 `composer@2.3-se: [DISP]RPO not use the OVL_2l, change layer_cap`；用户看到**开启动画瞬间白线/花屏**（app 启动动画等时刻）。
- **2t77 r1 实测**（`work\2t77_r1\dmesg_272.txt`）：共 **12 次 underflow** + 12 条 RPO 告警，时间：**210.611–210.661s（4 次）**、**218.574–218.591s（2 次）**、**226.179–226.212s（3 次）**、**253.184–253.217s（3 次）**；`smi hang reqs` 出现 0/5/256/258/260 等，`cnt` 0→11。
- **现状**：未修，未定位根因；不是旧的 HWC ABI 冻结（2t70 已解），也不是旧 OVL `PITCH_MSB(4)` 覆盖 `RDMA_CTRL0`（2t69 已证、2t70 已修）。疑与 RPO/layer_cap 切换时 OVL0_2L 层数/带宽/时序有关（待查）。
- 证据：`work\2t77_r1\dmesg_272.txt`、`work\2t70_alpha_ab\`、`work\optee_diag\2T70_BUILD.md`。

### 21.3 UFS early panic（刷后首启，flaky，未根治）

- **现象**：刷机后第一次 boot，Android 起不来，~78–79s 报 `R-UFSQ: EARLY-PANIC2 fatal UIC error`（`dl_err=1`；`EVT#1 0x80008000` PA_INIT(bit15) → `EVT#2 0x80000001` DL NAC）→ `Kernel panic - not syncing: R-UFS-EarlyPanic2: fatal UIC error` → 5s → fastboot；**再启动通常正常**（2t75：第一次 79s panic，第二次 `sys.boot_completed=1`）。
- **历史**：2t46/2t48/2t49 等类似（~78s）；早期 `apearly` 设计为 fatal UIC 即 panic 保日志；`apearlyfix` 对 PA lane（`val&0x3`）不 panic，只对 DL/NAC/非 lane PA 等 fatal 事件 panic。**2t77 两轮均无 UFS 错误**（r1 至 272s、r2 至 507s），但 flake 未消失。
- **缓解**：当前 DT `relax5s60`（`auto-hibern8-timer=5000ms`、`rpm-autosuspend-delay=60000ms`）+ t10 时序；降低 H8/RPM 切换频率；**未根治**，根因判断为 HS-G4 链路余量 + 6.6 NAC 恢复放大（`work\ufs\REPORT.md`）。
- **证据**：`work\2t75_android\dmesg_boot.txt`（79s 前）、`work\optee_diag\2T75_ANDROID_RESULT.md`、`work\ufs\REPORT.md` §8–§11。

### 21.4 Wi‑Fi Android 未加载（Android 暂不可用）

- **现状**：2t77 Android `modules.load`（135 项）**无任何 wifi/ccci/conninfra 模块**；启动日志无 `wlan`/`conninfra` probe（只有 stock init 的 `.rc` 解析/服务）；`vendor.connsys.driver.ready=no`；`wlan0` 无；**Android Wi‑Fi（及移动数据 ccci）不可用**。`wifi_staged/` 仍在 ramdisk（23 ko+7 fw+脚本），但只有 TWRP root 可手工/自动加载。
- **TWRP 已通**：2t71 加 `clk-mt6893-pg` PG_CONN（`89f43e9e…`，保留 PG_AUDIO）+ DTB 5 条 consys `vcn*` supply（`vcn13/vcn18/vcn33_1_bt/vcn33_1_wifi/vcn33_2_wifi`，phandle 0x11d/0x11b/0x11e/0x11f/0x127）+ `wifi_staged`；2t74 修 `order.txt`、`mt6397`/`mt635x-auxadc` 前置、fw 复制；**2t74 实测 23/23 模块 OK**（`/dev/conninfra_dev=yes`、`/dev/wmtWifi=yes`、`ccmni0..20`；`wlan0=no`，需 Android HAL/wlan_assistant 上电下载固件）；2t75 `load_wifi.sh` 固化前置。
- **为何 Android 不行**：Android normal 分支只有 first-stage `modules.load`（strict，任何 insmod 失败 → `InitFatalReboot`）；无 late-load hook（stock vendor init insmod `/vendor/lib/modules` 4.14 路径；正常启动 adb uid 2000 无 root）。**2t76** 尝试把 23 个 wifi 闭包直接加入 Android `modules.load` → **重启循环**（lead 现场；`work\2t76_bootloop` 无独立 console 日志），2t76a 已回退并保留 staged。
- **后续**：需安全 late-load 方案（vendor/init/UMH/`insmod` 触发点）或逐项验证 Android 闭包顺序/依赖后再试；`wlan0`/扫描/连接需 Android HAL，不能用 TWRP probe 成功代替。
- 证据：`work\wifi\2T71_WIFI_INTEGRATION.md`、`work\optee_diag\2T74_TWRP_WIFI.md`、`2T75_ANDROID_RESULT.md`、`work\2t74_wifi_twrp\load_output2.txt`、`work\2t77_r1\dmesg_early.txt`。

---

### 附：关键日志/证据文件索引（当前基线）

- **2t77（当前）**：`work\2t77_r1\dmesg_early.txt`（0–36s）、`dmesg_140.txt`、`dmesg_now.txt`、`dmesg_272.txt`（至 272s；OVL underflow/RPO）；`work\2t77_r2\console-ramoops-0.txt`（343–507s；RDUMP panic、R-OE k17 cat4）、`dmesg-ramoops-0.txt`；`work\optee_diag\2T77_BUILD.md`、`2T77_PC3_TGID_CANDIDATE.md`。
- **2t78**：`k15\boot_gki66_DUAL2t78relax5s60twrp.img`、`work\optee_diag\2t78_stage\`、`work\twrp_ramdisk_2t78.zst`（已构建未刷）。
- **2t76a RCU**：`work\2t76a_rcu\console-ramoops-0.txt`、`work\optee_diag\2T76A_RCU_ANALYSIS.md`、`work\2t76a_dmesg.txt`。
- **2t75 Android**：`work\2t75_android\dmesg_boot.txt`、`dmesg_90.txt`、`dmesg_130.txt`、`dmesg_audio_wifi.txt`、`logcat_audio_wifi.txt`、`input_devices.txt`、`getevent_event2_c.txt`、`dumpsys_input.txt`；`work\optee_diag\2T75_ANDROID_RESULT.md`。
- **2t74/2t73 TWRP**：`work\2t74_wifi_twrp\load_output2.txt`（23/23）、`dmesg_after.txt`；`work\2t73b_twrp\dmesg_84.txt`（decrypt/UI/camera/SHUB）；`work\optee_diag\2T73_TWRP_FINDING.md`、`2T74_TWRP_WIFI.md`。
- **2t70 显示**：`work\2t70_alpha_ab\dmesg_before.txt`、`sf_device.txt`、`sf_client.txt`；`work\2t70_r01\`；`work\disp_port\drm_2t70\BUILD.md`、`drm_2t71\BUILD.md`、`drm_2t76\BUILD.md`；`work\optee_diag\2T69_BUILD.md`、`STOCK_MAP_ANALYSIS.md`。
- **audio**：`work\audio\2T76_AUDIO_OPTIONS.md`、`2T71_AUDIO_INTEGRATION.md`（§6–§8）、`work\2t75_android\dmesg_audio_wifi.txt`、`logcat_audio_wifi.txt`；`work\audio\2T77_AUDIO_PLAN_A.md`（**已出：A1 候选 + M1–M4 落地计划；未打包/未刷/无新实测**）、`work\audio\2T77_AUDIOPARAM\A1\`、`work\audio\2T77_AUDIOPARAM\{AudioParamOptions.xml,AudioParamOptions_vext.xml}`。
- **wifi**：`work\wifi\2T71_WIFI_INTEGRATION.md`、`work\wifi\2T71_candidate\staged\`。
- **UFS**：`work\ufs\REPORT.md`（§8–§11.47）、`work\optee_diag\2T75_ANDROID_RESULT.md`、`work\ufs\artifacts\`。
- **GPU / keymaster / charger / camera / sensors**：`work\gpu\REPORT.md`、`work\keymaster\REPORT.md`（§15–§21 + `work\optee_diag\2T61/2T77`）、`work\charger\REPORT*.md`、`work\camera\REPORT.md`（最后 2026-12-18）、`work\sensors_fp\REPORT.md`、`work\sensorhub\REPORT.md`。
- **TWRP / Android**：`work\android\DUAL_MODE_REPORT.md`、`work\2t73b_twrp\`、`work\2t74_wifi_twrp\`、`work\2t75_android\`。
- **流程/环境/历史**：`ITERATION_PROMPT.md`、`ITERATION_COMMANDS.md`、`ITERATION_HISTORY.md`；旧版 `driver_adapt.md` 备份：`docs\driver_adapt_20261218.md`。
