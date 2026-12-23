# 调试 / 诊断打点（telemetry）速查 — 基线 DUAL2t77

> **范围**：当前基线 **DUAL2t77**（`k15\boot_gki66_DUAL2t77relax5s60twrp.img`，sha256 `4b52dfedbb5a7a57254d768077c6da3fe2d0fae8e8a2deb250c172bf48c9c0ac`，2026-12-23 00:51）。候选 **2t78**（`e3cbda4b…`）与 2t77 的**唯一差异**是 `r_android_timer` 的 `r_dump_ms` 500000→1800000（30 分钟）；其它打点/开关/模块相同，2t78 尚未刷机（本文的「2t77 实测」均来自 2t77）。
> **原则**：以「当前镜像里实际有/启用的」为准；每项标注 **实读来源（strings / ramdisk 脚本 / options）→ 2t77 日志实测 / 报告记载 / 未记录**。查不到就写「未记录」，不编造。
> **只读来源**：`work\twrp_ramdisk_2t77.zst`（解包实读 `modules.options`、`modules.load`、`twrp_insmod.sh`、`uiwatchdog`、`load_wifi.sh` 及各 `.ko` strings）、`k15\Image-gki66-2T57-NoTTY0.gz`（vmlinux strings）、`k15\boot_gki66_DUAL2t77relax5s60twrp.img`（cmdline/DTB）、`work\2t77_r1\*`、`work\2t77_r2\*`、`work\2t76a_rcu\console-ramoops-0.txt`、`driver_adapt.md`、`ITERATION_HISTORY.md`、`work\ufs\REPORT.md`、`work\disp_port\REPORT.md`、`work\disp_port\drm_2t70\BUILD.md`、`drm_2t71\BUILD.md`、`drm_2t76\BUILD.md`、`work\optee_diag\2T57..2T77*.md`、`work\keymaster\REPORT*.md`、`work\android\DUAL_MODE_REPORT.md`、`work\gpu\REPORT.md`、`work\audio\*.md`、`work\wifi\2T71_WIFI_INTEGRATION.md` 等。**未构建、未刷机、未修改其它文件。**
> 生成：2026-12-23（Asia/Shanghai）。

## 0. 一页速读

| 层 | 主要 tag | 当前开关 / 触发 | 2t77 状态 |
|---|---|---|---|
| 内核 vmlinux | **R-PTL**（33 类记录）、**R-OE**（k0–k17，per-CPU ring 32）、**R-SPIN/R-SPIN2**、**R-CORE**、**R-LRU** | R-PTL/R-OE 仅在 **RCU stall** 或 **RDUMP**（`r_dump_ms=500000`）时 dump；R-CORE/R-LRU/R-SPIN 在事件点直接 printk | R-PTL 342 行 / R-OE 266 行（2t77 r2 dump；合计 267 含 r1 battery ready 1）；R-CORE 2；R-LRU 110；R-SPIN/R-SPIN2 0 |
| DRM 模块 | **R-ABI70**、**R-ALPHA71**、**R-ACHK**、**R-SGDBG**、**R-DSI66/67/68/69/69L**、**R-DRM2**、**R-DISP9/11**、**R-TE** | R-ACHK/R-SGDBG `pr_err` 常开；R-ALPHA71 ≥70s 后限额采样；R-DSI66–69/69L 首次 CRTC0 timeout；R-DRM2 PRIME import 失败 ≥90s 后 ≤6 次；`drm.debug=0x10` 另开 DRM atomic 调试 | R-ABI70 2、R-ALPHA71 54、R-ACHK 2397、R-SGDBG 188、R-DISP9 136、R-DISP11 2；DSI66–69/DRM2/TE 0 |
| optee | **R-PC3G**（banner/engaged；k17）、**R-FSRPC**、**R-SUPPTO/D/EINTR/EINTR-RECV**、R-OE hooks | `r_pc3_gate=1 r_pc3_sec=90`；tgid 门默认开；R-SUPP* 仅慢 wait/超时/信号；R-FSRPC 为 `pr_debug`（默认静默） | banner 1（2t77 19.196s）；k17 cat4=16/cat3=32（r2 dump）；R-SUPP*/R-FSRPC 0 |
| UFS | **R-UFSQ**（EVT#/FIRST-UIC-ERR/FULL-DUMP/throttled/EARLY-PANIC2）、**R-UFS-PA**、**R-UFS-EarlyPanic2** | R-UFSQ pr_emerg：首次错/前 2 次 full dump/每 ≥5s throttled/致命错 panic；R-UFS-PA dev_info（仅 dmesg）；当前 UFS ko=apearlyfix | R-UFS-PA 6；R-UFSQ 0（2t77 无 UFS 错） |
| system_heap | **R-CMA**、**R-CMA-POOL**、**R-CMA-SMALL**、**R-CMA-OD**、**R-DMA32F**、RDUMP（system_heap 版） | `r_cma_prealloc` 默认 1（Android）；TWRP 传 `r_cma_prealloc=0`；system_heap `r_dump_ms=000000` 只 init 跑一次后 skip | R-CMA-POOL 68 / R-CMA-SMALL 25 / R-CMA-OD 5 / R-CMA 9 / R-DMA32F 1；RDUMP skip 1（4.884s） |
| r_android_timer | **R-ANDROID3**（armed / TIMEOUT / procs / v18 / v19 / killed / gsort）、**RDUMP**、**R-UMH**、**R-WDT**、R-DIAG、R-PROC、R-TASK、R-UMH-PROPS | `timeout_ms=150000 diag=0 state_interval_ms=0 r_dump_ms=500000 mitee_kill=0 task_diag=0 state_helper=0`；`miric_kill` 默认 1、`gsort_rm` 默认 1、`dump_filtered=1` | R-ANDROID3 54（killed 52；无 TIMEOUT 行）；RDUMP 507.113s；R-UMH 17（n=0..260）；R-WDT 3；R-TASK/R-PROC/R-DIAG/R-UMH-PROPS 0 |
| 其它模块 | **R-CHG1**、**R-BL**、**R-SH1d**、**R-GPU**、**R-ADB**（mtu3）、R-DISP1/2/3/5/16/17、R-CAM1 | 各自 probe/设置/异常点；多数无开关、无显式限流 | R-CHG1 63、R-BL 35、R-SH1d 2、R-ADB 1；R-GPU/R-CAM1 0 |
| TWRP / 脚本 | **R-DISP2-INMOD**（含 R-SH1e、R-CHG1、R270-AUDIO、SHUB、R-CAM1/2、KM-*、RECOVERY wait、KM-GUARD）、**R-SH1f**（uiwatchdog）、**RLOG**、**R-DISP2**（r.log 标记）、**R-WIFI2T71**（手动 staged）、R-DUAL GUARD | `twrp_insmod.sh` / `uipanic` / `rlog` / `km_retry` / `waitdrm` 只在 **TWRP 分支**运行；`load_wifi.sh` 仅手动 root 执行，**不随 Android 启动** | 2t77 的日志是 Android 正常启动，R-DISP2-INMOD/R-SH1f/RLOG/R-WIFI2T71=0；2t77 TWRP 分支未复测 |
| 已退役 | R-BT、R-SUPPW、R-OVLDBG、R-MOD、R-KGLOG、R-NOSKIP、R-HUNG、R-PTLH、R-IRQOFF、R-LRUTEST、R-LRUACQ、R-PTEHOLD、R-EVT2 等 | 见 §6 | 不在当前镜像 / 未加载 / 仅历史轮次 |

**状态图例**：`✅ ON` = 当前启用且 2t77 日志实测命中；`🟡 条件` = 已编译/已挂 armed，满足条件才出（2t77 未触发）；`⏸ OFF` = 代码在，但当前开关/参数关闭或 gate 未到；`📦 TWRP` = 仅 TWRP/脚本分支；`❌ 不在当前镜像`；`♻️ 已退役`。

---

## 1. 当前镜像 / 开关 / 读法

### 1.1 身份与关键组件（2t77 实读）

| 对象 | 值 / sha256 | 备注 |
|---|---|---|
| boot 镜像 | `k15\boot_gki66_DUAL2t77relax5s60twrp.img`，`4b52dfedbb5a7a57254d768077c6da3fe2d0fae8e8a2deb250c172bf48c9c0ac` | 2t78=`e3cbda4b…`，仅 `r_dump_ms` 不同；2t78 未刷 |
| kernel | `k15\Image-gki66-2T57-NoTTY0.gz`，`c587c746bfb7b67bfe5ef965d52a8b0a8d1e3c1116ea6917308324da983b8bda`（12,291,864B） | 2t57 起 kernel 固定；2t77 DTB 206,445B `90011e0c…` |
| ramdisk zst | `work\twrp_ramdisk_2t77.zst`，`c516846b4ac9975146d19115bb53c28f5b3de0322f13f365c7a80b0a734d7b25`（65,004,839B） | cpio 292,367,436B；`modules.load` **135** 个首阶段模块 |
| `optee.ko` | `da3f6adc6ddc9e7fd99e98201c9fcddae01ce140a667f41062b1f842800c7d64`（1,373,008B） | 2t77 的 R-PC3G/tgid 版 |
| `mediatek-drm.ko` | `be7d47d97c8213d0c45b88bd4b5c07ecaeed0fcd865e15a5b5cb005a6102f497`（45,379,704B） | 2t76a/2t77 的 alpha 修复版 |
| `r_android_timer.ko` | `050736f118edabd4d0a9eecdceb9c62f7f270308f9b8d849acc9024d2a413776`（368,576B） | v19 skip + 3 修复 |
| `ufs-mediatek-mod.ko` | `41c2aedfda6503d029849cae8fe9cc8c0040731140817369f3991bd42f9aca80`（1,933,480B） | apearlyfix（含 quiet + lane 修复 + early panic） |
| `system_heap.ko` | `be0c9cce450cef01d4ea3372a79946add69d649579b17bafbfcb7cbd83779993`（1,411,592B） | R-CMA/R-DMA32F/旧 RDUMP |
| `scp.ko` | `cbe174bbd6a1e07085b39f0b0d0da328f5f82fafd0a2d284ebcaaebb8deffcf3`（2,339,624B） | 仅 R-SH1d×2；R-SH2 未触发；SCP 固件未加载 |
| `blocktag.ko` | `b44db7976fd035d6322633221f15c377d97b979581b67f0e90d535ca40c40b9f`（1,713,544B） | 无独立 R-BTAG tag；btag worker 见 `btag_ufs_work` |
| `r_kglog.ko` | 在 ramdisk，**不在 `modules.load`** → 未加载 | 故 R-KGLOG* 0 |
| WiFi staged | `lib/modules/wifi_staged/`：23 ko + 7 fw + `order.txt` + `README.txt` + `load_wifi.sh`（34 文件） | **不随 boot 加载**；仅手动 TWRP root 执行 `load_wifi.sh` |

> 2t77 的 `dmesg` 实测文件：`work\2t77_r1\`（early 0–36s、140s、now、272s）与 `work\2t77_r2\`（`console-ramoops-0.txt` 3,241 行 / 527,690 B、`dmesg-ramoops-0.txt` 6,886 B；r2 在 507.113s RDUMP panic）。下文「2t77 计数」若无特别说明，是这些文件的合计（含重复 slice），仅供量级参考。

### 1.2 cmdline（实读 359B，2t57–2t77 不变；2t78 同）

```
bootopt=64S3,32N2,64N2 buildvariant=user cma=256M random.trust_cpu=on random.trust_bootloader=on androidboot.selinux=permissive log_buf_len=4M printk.devkmsg=on firmware_class.path=/vendor/firmware softlockup_panic=0 watchdog_thresh=60 rcupdate.rcu_cpu_stall_timeout=60 drm.debug=0x10 loglevel=4 rcupdate.rcu_normal=1 slub_debug=- ramoops.console_size=0x80000
```

| 开关 | 当前值 | 对 telemetry 的影响 |
|---|---|---|
| `console=null`（builtin + DTB） | 内置/DT | tty0/ttyS0 均不输出；日志只进 kernel ring + **console-ramoops 512K**；2t77 r2 `console-ramoops-0.txt` 只保留 343.4–507.1s |
| `loglevel=4` | 4 | console 只收 `<4`（emerg/alert/crit/err）；`pr_info`/`dev_info`（R-UFS-PA、R-CHG1 batt update 等）**只在 dmesg**；`pr_debug` 默认不出 |
| `log_buf_len=4M` | 4M | `dmesg` 环形 4M；**会被 `drm.debug=0x10` 等大流量冲掉早期记录** |
| `drm.debug=0x10` | DRM_UT_ATOMIC | 打开 `[drm:drm_atomic_*]` 调试：**2t77 r1 日志中 84,563 行 `[drm:drm_atomic`**！严重占 ring；`R-*` 打点不靠它（R-ACHK/R-SGDBG 等是 `pr_err`） |
| `rcupdate.rcu_cpu_stall_timeout=60` | 60s | RCU stall 触发时间（2t76a：174.778s 报 stall；stall 起点≈114.8s） |
| `rcupdate.rcu_normal=1` | 1 | 普通 GP 不加速；`R-PTL: RCUMODE` 可看 exp/normal/gp_is_exp |
| `watchdog_thresh=60` / `softlockup_panic=0` | 60 / 0 | 软锁不自动 panic（lockup 报告仍会触发 R-PTL dump） |
| `slub_debug=-` | 关 | `SLUBW` 惰性；2t77 仍出 8 行（val=0 owner=-1 居多） |
| `ramoops.console_size=0x80000` | 512K | console-ramoops 大小；`ramoops.mem_size=0xe0000`、`pmsg_size=0x10000` |
| `ramoops.mem_address=0x48090000` | — | pstore 位置；`/sys/fs/pstore/console-ramoops-0`（Android 读需 root/TWRP） |
| `audit=0` | — | 压 avc 日志 |
| `firmware_class.path=/vendor/firmware` | — | WiFi fw 路径（staged 用） |

### 1.3 `modules.options`（2t77 实读，逐字）

```
options r_android_timer timeout_ms=150000 diag=0 state_interval_ms=0 r_dump_ms=500000 mitee_kill=0 task_diag=0 state_helper=0
options system_heap r_dump_ms=000000
options optee r_pc3_gate=1 r_pc3_sec=90
```

> **2t78 = 仅第一行 `r_dump_ms=500000` → `1800000`**；其余 options 相同。2t78 未刷，RDUMP 预期 ~1807s（未验证）。

### 1.4 参数开关总表（当前值 / 默认值 / 作用）

| 模块.参数 | 当前值 | 默认（若未写） | 作用 / telemetry 影响 |
|---|---|---|---|
| **r_android_timer.timeout_ms** | `150000` | — | boottimer 150s 到点：`R-ANDROID3: TIMEOUT 150000 ms`；`v19 system_server present` 时跳过 state/panic |
| **r_android_timer.diag** | `0` | — | 周期诊断（`R-DIAG` / 周期 KMSG dump）关闭；**timeout 的 TIMEOUT/procs/v18/v19 仍会打**（2t76a 实测） |
| **r_android_timer.diag_interval_ms** | 未写（=`10000`） | 10000 | 若 diag=1，每 10s 一次；`R-ANDROID3: boottimer armed...` 的 `diag_interval_ms=10000` 可确认 |
| **r_android_timer.state_interval_ms** | `0` | — | state helper 周期关闭（0） |
| **r_android_timer.r_dump_ms** | `500000` | — | **RDUMP** 500s（v19/2t77 的 507.113s）；2t78=1800000 |
| **r_android_timer.mitee_kill** | `0` | — | 不杀含 mitee 的任务；`R-ANDROID3: killed ... mitee=0` |
| **r_android_timer.miric_kill** | 未写（=`1`） | 1 | 默认杀 MI_RIC；`R-ANDROID3: killed MI_RIC=1 mitee=0 ... (total N)` 每 ~5s 一条（2t77 实测 52 条；total 递增） |
| **r_android_timer.gsort_rm** | 未写（=`1`） | 1 | 默认用 UMH 删 gsort；`R-UMH: n=.. rc=..`；`gsort link present -> rm helper rc=0` |
| **r_android_timer.task_diag** | `0` | — | 不打 `R-TASK`/`R-TASK-END`（2t77 0 行） |
| **r_android_timer.task_extra** | 未写（=`0`） | 0 | 不读 `d_path`/`access_process_vm` 扩展（2t77 无 osarg 行） |
| **r_android_timer.state_helper** | `0` | — | 不跑 state helper → 无 `R-PROC`/`R-UMH-PROPS`（2t77 0 行） |
| **r_android_timer.dump_filtered** | 未写（=`1`） | 1（boot 行显示 `dump_filtered=1`） | timeout dump 过滤（只留关键 task/日志） |
| **r_android_timer.post_delay_ms** | 未写（=`3000`） | 3000（报告 2t17） | timeout 后 `msleep(3000)` 再 panic（v19 skip 时不走） |
| **system_heap.r_dump_ms** | `000000` | — | 0：delayed work 只 init 跑一次（~3.8–4.9s），`skip, not android` 后返回，**不 BCB、不后续 dump/panic**（2T63_BUILD 明确） |
| **system_heap.r_cma_prealloc** | 未写（=`1`） | 1 | Android first-stage 默认预占 CMA 大/小池；**TWRP `twrp_insmod.sh` 显式 `r_cma_prealloc=0`**（防 10.4MB dumb buffer 失败）；2t77 Android 可见 20 大块+24 小块 |
| **optee.r_pc3_gate** | `1` | —（options 显式；默认值未记录） | PC3 `optee_call_mutex` 门控开：mitee comm、≥90s gatekeeper/keymaster |
| **optee.r_pc3_sec** | `90` | —（options 显式；默认值未记录） | gatekeeper/keymaster 从 uptime≥90s 起才进 PC3 门 |
| **optee.r_pc3_tgid** | 未写（=`1`） | 1（2t77 banner 实测 `r_pc3_tgid=1`） | 额外把 group_leader comm 含 mitee 的线程（如 `HwBinder:2644_2`）纳入 PC3（cat=4） |
| `r_pc1`（历史 PC1） | **不存在** | — | 当前 `optee.ko` 只有 `r_pc3_gate/r_pc3_sec/r_pc3_tgid` 三个 params；2t77 optee strings 无 `r_pc1`/PC1；DUAL2az 时代的 PC1 不在此镜像（§6） |
| `r_kglog` | 未加载 | — | `r_kglog.ko` 不在 `modules.load` → R-KGLOG 0 |
| `wifi_staged` | 未加载 | — | 仅手动执行 `load_wifi.sh`；2t77 Android 无 WiFi |

> 计数值：2t77 各 tag 的实测行数见 **附录 A**。

### 1.5 读法 / 持久化边界

- **首选**：`adb shell dmesg`（需 root；2t77 Android user build 无 adb root → 实际通过 TWRP/pstore 拉）；**panic 后**：TWRP `adb pull /sys/fs/pstore/console-ramoops-0`、`dmesg-ramoops-0`；或 `work\2t77_r2\` 已保存的样本。
- **console-ramoops 512K 只存 console 可见输出**：`pr_info`/`pr_debug` 的 R-UFS-PA、R-CHG1 batt update 等不在里面，只在 `dmesg`。TWRP 拉 `dmesg` 最完整（但会受 4M ring 覆盖）。
- **R-PTL / R-OE 不是常开流**：只在 (a) **RCU stall**（2t76a 174.778s）或 (b) **RDUMP**（2t77 r2 507.113s）dump 一次（`snapshot #1` 防重入）。平时 grep 不到是正常的。
- **先报警告**：`R-PTL` 的 `age_j`、`HOLD`、`EVT`、`WAITW` 多数是「最后一次记录」，不是持续时长（见 §2.2）；`R-OE` 跨 CPU `ts` 只作近似（§2.3）。
- **4M ring 压力**：`drm.debug=0x10` 在 2t77 r1 生成 **84,563 行** `[drm:drm_atomic*]`；R-ACHK 2,397 行；分析 RCU/UFS 前先确认这些是否把关键早期日志冲掉。**减少噪声优先改 cmdline `drm.debug=0`**（未在本任务验证）。
- **`pr_debug` 类**（R-FSRPC 等）默认不打印；需 dynamic debug 或看旧轮次；不要因 2t77 0 行就断言代码不在（strings 里有）。

---

## 2. 内核 vmlinux 插桩（2t77 实际含）

### 2.1 内核 tag 清单（strings 实读 + 2t77 实测）

| tag | 来源（文件/函数） | 触发 / 限流 | 2t77 状态 |
|---|---|---|---|
| **R-PTL**（33 类记录） | `mm/pgtable-generic.c` 的 `r_ptl_dump()` + 各 hook（`r_evt_*`、`r_ptl_*`、`r_oe_*` 等）；RCU stall/softlockup/RDUMP 调用 | **RCU stall**（`rcu_cpu_stall_timeout=60`）或 **RDUMP**；每次 dump 有 snapshot 防重入；固定小 ring（见下） | ✅ ON；2t77 r2 342 行；2t76a 174.778s 也 dump |
| **R-OE**（k0–k17） | `mm/pgtable-generic.c` `r_oe_rec/r_oe_dump/r_oe_init` + `optee.ko` `supp.c` hooks | 与 R-PTL 同触发；**每 CPU ring 32**；2t77 r2 `n=256` | ✅ ON；2t77 r2 266 行（合计 267） |
| **R-SPIN** | `mm/pgtable-generic.c` `__pte_offset_map_lock()` pte 锁自旋计时 | 自旋 **>2s** 触发 `pr_emerg` + panic（2t77 字符串 `ptl spin %llu ms`；历史 2ei 实测 2000ms panic） | 🟡 条件；2t77 0 行（未触发） |
| **R-SPIN2** | `kernel/locking/qspinlock.c` `queued_spin_lock_slowpath` 各等待点计时 | 慢路径自旋 **>30s**（当前字符串 `slowpath spin >30s`；历史版本阈值曾为 2s）→ 打印 + rec；`dump#` | 🟡 条件；2t77 0 行 |
| **R-CORE** | `drivers/gpu/drm/drm_atomic.c` 的 `r_core_dbg()`（22 处 core check，`pr_err("R-CORE: "+...)`） | core check 失败时；无预算 | ✅ ON；2t77 2 行 @29.773s |
| **R-LRU** | `mm/swap.c` `lru_cache_disable()` 入口 `pr_emerg("R-LRU: caller=...")` | 每次 `lru_cache_disable()` 调用；无预算 | ✅ ON；2t77 110 行（最早 0.145s） |
| R-BT / R-RBT | —（2t50/2t51 的 R-BT 已从源码树移除；R-RBT 未找到） | — | ❌ 不在当前；见 §6 |
| R-FSRPC / R-UFSQ / R-ANDROID3 / RDUMP / R-UMH / R-SUPP* / R-DSI* / R-ACHK 等 | **不在 vmlinux**；在 `optee.ko` / `ufs-mediatek-mod.ko` / `r_android_timer.ko` / `mediatek-drm.ko` 等 | 见 §3 | 以模块表为准 |

### 2.2 R-PTL 全记录表（33 类；字段按 2t77 实际 format 字符串）

> 来源：2t77 `Image-gki66-2T57-NoTTY0.gz` strings 实读（37 处 `R-PTL` 字符串，合并为 33 类记录）；语义结合 `work\ufs\REPORT.md` §9.5/§10.5、`work\disp_port\REPORT.md` §72.139–72.150、`2T57_BUILD.md` 与其后报告。**2t77 r2 实测行数**见「2t77」列。

| # | 记录 / format（字段） | 含义 / 触发 | 2t77 实测 |
|---:|---|---|---|
| 1 | `==== snapshot #%lu pte-lock table (jiffies=%lu nr_cpu=%d) ====` | dump 起点：快照号、snap jiffies、cpu 数 | 1 |
| 2 | `RCUMODE exp=%d normal=%d gp_is_exp=%d` | 当前 RCU 模式：是否有 expedited/normal GP 在跑、当前 GP 是否 expedited（只读状态） | 1；`exp=1 normal=1 gp_is_exp=1` |
| 3 | `EXITK cpu=%d age_j=%lu pstate=0x%lx irqs_en=%d pid=%d comm=%s` | 每 CPU 最后一次 exit-to-user 记录（pstate/irqs_en 为当时状态；`age_j` 距记录） | 8 |
| 4 | `EXITK2 ...`（同字段） | `entry-common.c exit_to_kernel_mode()` 的 `__exit_to_kernel_mode(regs)` 后记录；与 EXITK 对比看「最后一次出内核/回用户」 | 8 |
| 5 | `EVT exp age_j=%lu cpu=%d pid=%d comm=%s caller=%pS` + `EVT exp frame[%d] %pS` | 最后一次进入 `synchronize_rcu_expedited()`（`kernel/rcu/tree_exp.h`）；caller/frame 为栈 | 9 |
| 6 | `EVT lru_disable age_j=%lu cpu=%d pid=%d comm=%s caller=%pS` + `EVT lru_disable frame[%d] %pS` | 最后一次进入 `lru_cache_disable()`（`mm/swap.c`）；2t77 caller 常见 `__alloc_contig_migrate_range` | 9（+frames） |
| 7 | `EVT lru_count=%d` | lru_cache_disable 计数/状态；报告判读：0=已恢复（该轮不是 lru 慢路径） | 1 |
| 8 | `EVT lru_hist cpu=%d age_j=%lu pid=%d comm=%s lock=%px` | lru_lock 获取历史（每 CPU 多条；2t77 dump 64 行 = 8×8） | 64 |
| 9 | `EVT lru_acq cpu=%d age_j=%lu pid=%d comm=%s lock=%px val=0x%x` | lru_lock 成功获取（含 lock word）；2t77 该记录 0 行（未命中/未输出） | 0 |
| 10 | `EVT lru_clr cpu=%d age_j=%lu pid=%d comm=%s last_hold_j=%lu` | lru_lock 释放（配平 acq）；含上次持有 jiffies | 8 |
| 11 | `EVT lru_hold cpu=%d age_j=%lu pid=%d comm=%s` | lru hold 起点记录；未触发 | 0 |
| 12 | `LRUHOLD cpu=%d age_j=%lu pid=%d comm=%s lock=%px val=0x%x owner_cpu=%d holder_pid=%d holder_comm=%s holder_age_j=%lu` | 把 `EVT lru_hist` 与 `s_acq` 对齐找 holder；`holder_pid=-1` 变体=未找到 | 0（2t77 无 LRUHOLD） |
| 13 | `LRUVAL cpu=%d age_j=%lu lock=%px val=0x%x owner_cpu=%d` | 每条 lru_hist 的 lock word 值 | 64 |
| 14 | `EVT pc cpu=%d age_j=%lu fbc=%px count=%lld caller=%pS` | 最后一次 `percpu_counter_add_batch`（`lib/percpu_counter.c`）；fbc=batch 指针；count=`*(s64*)(fbc+8)` 计数 | 8；如 `caller=add_mm_counter` |
| 15 | `SLUBW cpu=%d age_j=%lu lock=%px val=0x%x owner_cpu=%d pid=%d comm=%s` | SLUB slowpath 锁记录（`r_slub_lock_rec`；val/owner 由 lock word 解码） | 8；2t77 多 `val=0x0 owner_cpu=-1` |
| 16 | `EVT hrt cpu=%d age_j=%lu cnt=%d` | 每 CPU 8s hrtimer 心跳（`r_hrt_last/cnt`）；`age_j` 距上次心跳、`cnt` 心跳次数；判该 CPU 是否仍在跑 | 8；2t77 cpu0 `cnt=63` |
| 17 | `EVT irqoff cpu=%d age_j=%lu age_on_j=%ld off_now=%d pid=%d comm=%s pc=0x%x caller=%pS` | 最后一次 `r_irqoff_rec`；`age_on_j`=irqon_last 的 age（0→-1）；`off_now=1` 才硬（irqoff_last > irqon_last，当前仍 off）；`0` 可能 restore 到仍关的 flags；`-1` 模糊 | 8（+irqoff1 8） |
| 18 | `EVT irqoff1 cpu=%d caller1=%pS` | irqoff 的 caller1（返回地址 1，需 frame pointer；区分 spin_lock_irqsave 的调用者） | 8 |
| 19 | `EVT irqon cpu=%d age_j=%lu flags=0x%lx caller=%pS` | 最后一次恢复 IRQ 记录（`r_irqon_rec`）；与 irqoff 配对 | 8 |
| 20 | `WAIT cpu=%d lock=%px val=0x%x pid=%d comm=%s age_j=%lu` | pte 锁等待记录（`__pte_offset_map_lock()` `spin_is_locked` 分支）；拿到锁时清 | 0 |
| 21 | `HOLD cpu=%d lock=%px val=0x%x pid=%d comm=%s age_j=%lu` | 该 CPU 最近一次拿到 pte 锁（**unlock 不清**；不是仍持有） | 0 |
| 22 | `WAITW cpu=%d age_j=%lu x=%px lock=%px val=0x%x owner_cpu=%d pid=%d comm=%s ra0=%pS ra1=%pS` | **被唤醒后、重新拿 `x->wait.lock` 前**的记录（`completion.c`）；每 CPU 最后一条、返回后不清；`val` 是当时 cache 的 lock word，不是现在 | 8；2t77 多 val=0 owner=-1 |
| 23 | `SUPPREQ age_j=%lu func=0x%x num=%lu pid=%d comm=%s` | optee supp 请求 ring（optee `supp.c` 调 `r_supp_rec`；内核 ring）；2t77 16 行 | 16 |
| 24 | `SUPEVT age_j=%lu kind=%d a=0x%lx b=0x%lx c=0x%lx d=0x%lx pid=%d comm=%s` | optee supp 事件 ring（`r_supevt_rec`）；2t77 48 行；kind 的逐值映射报告未完整列表（历史观察：kind1→5→6→7→8→9→2→3 请求周期、10→11→12→20→21→22 supplicant、13 wait 返回） | 48 |
| 25 | `FSRPC age_j=%lu sub=%lu sz=%lu path=%s pid=%d comm=%s` | optee FS RPC 记录（`r_fsrpc_save`）；`path` 在 2t77 样本中为乱码（`P�_��`），**不要依赖 path**；sub/sz/pid/comm 可用 | 8；2t77 path 乱码 |
| 26 | `DTASK pid=%d comm=%s state=0x%x` | D 态白名单任务（kworker/R-ufs_*、mivr_thread、fidoca_mitee、mlipayd_mitee…；仅 `TASK_UNINTERRUPTIBLE` + 白名单） | 19 |
| 27 | `DTASK3 done otherD=%d` | 额外全 D 态任务 show_stack 完成后的计数（2t77 19 条 DTASK + 1 条 DTASK3） | 1 |
| 28 | `DTHR pid=%d comm=%s state=0x%x` | D 态线程相关记录（2t77 3 行；报告未单列其筛选条件/字段语义） | 3 |
| 29 | `UFSREQ t_in_age_j=%lu dur_j=%lu msgcode=0x%x rpmb_type=%u ret=%d pending=%d pid=%d comm=%s` | `ufs_bsg_request()` ring（16）；2t77 dump 0 行（2r3 时 `/dev/ufs-bsg` 不存在；2t77 未复核节点） | 0 |
| 30 | `RPMBREQ t_in_age_j=%lu dur_j=%lu cmd=%u ret=%d pending=%d pid=%d comm=%s` | `rpmb-mtk.c` ioctl 包装 ring（16）；`cmd`：1=PROGRAM_KEY0,3=WRITE,4=READ,0x55=PROGRAM_KEY3,5/6/7/8=SOTER_WRITE/READ/GET_CNT/GET_WR_SIZE（报告 §72.145） | 16；2t77 `cmd=6 ret=0 pending=0` |
| 31 | `CURTASK cpu=%d pid=%d comm=%s` | dump 瞬间各 CPU 当前任务（2t77 仅 1 行 cpu0） | 1 |
| 32 | `holder stack cpu=%d pid=%d comm=%s age_j=%lu:` / `lru_holder_stk cpu=%d pid=%d comm=%s` | 长持有 pte/lru 锁的 holder 栈 dump 标题（`sched_show_task`）；2t77 未触发 | 0 |
| 33 | `dump end snap=#%lu snap_j=%lu now_j=%lu lag_j=%lu` | dump 结束；`lag_j`=now−snap；2t77 `lag_j=3` | 1 |

**R-PTL 读法 / 陷阱（最重要）**

1. **`age_j` 不是持续时间**：`EVT exp`/`EVT lru_disable` 只在入口 `r_evt_*_rec()` 记录、退出不清零（`REPORT.md` §9.5）；`age_j`=距**最后一次进入**。`HOLD` 是最后一次拿到 pte 锁的时刻、unlock 不清；`WAITW` 是**被唤醒后重新拿锁前**的瞬间（`completion.c:96-97`）；`EVT irqoff` 是最后关中断记录（`off_now` 才区分是否仍 off，`-1` 模糊）。**别把 age 当 hang 时长**。
2. **WAIT/WAITW 的 `val`** 是记录时缓存的 lock word，不是现值；2t77 大量 `val=0x0 owner_cpu=-1` → 当时无 wait.lock 争用。
3. **`DTASK` 白名单**（`r_is_dtask_comm()`）只列特定 D 态任务；没有 `tee-supplicant` 不代表它不在 D（需 DTASK3/栈）。`DTASK3` 才输出额外全 D 态任务。
4. **`R-OE` 在前、R-PTL 在后**：`r_ptl_dump()` 先打 snapshot 头，再 `r_oe_dump()`，再其余；若 console/ramoops 拥堵/ENOSPC，后面可能被截断；R-OE 也不保证持久化。
5. **R-PTL 的 ring 有界**：2t77 r2 单次 dump 的计数见附录 A；更多事件会覆盖。`EVT lru_hist`/`LRUVAL` 为 8 CPU × 8 条；`SUPPREQ` 16、`SUPEVT` 48、`FSRPC` 8、`DTASK` 19+、`WAITW` 8、`RPMBREQ` 16；更早的被覆盖。
6. **`R-OE` 跨 CPU `ts` 仅近似**：同一 CPU 用 `seq` 严格递增；跨 CPU 的 `ts` 来自 `ktime_get_mono_fast_ns()`，不保证严格全序/无 skew；`age_ms` 是 dump 时 `now−ts`。每 CPU ring 32，`wrap` 给覆盖数。
7. **读 2t77 r2 实例**：`CURTASK cpu=0 swapper/0`、`EVT irqoff cpu=0 age_j=0 off_now=0 caller=do_idle` → CPU0 正常 idle；`WAITW` 多为 `wait_for_vfork_done`/`wait_for_completion_state`（Android 用户态线程）；`SUPPREQ func=0x6/0x1`、`SUPEVT kind=3` 说明 keymaster 在跑正常 supp 周期；**这不等于 stall 根因**——要结合连续 k14/k15/k17（§2.3）与活栈。

### 2.3 R-OE（optee 有序记录，k0–k17）

**格式**（2t77 vmlinux 实读）：
```
R-OE: ==== per-CPU optee record battery (2t57) begin ====
R-OE: HB cpu=%d age_ms=%ld cnt=%d recs=%u idx=%u wrap=%u
R-OE: c=%d s=%u k=%u id=%llu ts=%llu age_ms=%lld a=0x%x b=0x%x c=0x%x pid=%d
R-OE: dump end n=%d now_ns=%llu
```
- `c`=CPU；`s`=该 CPU 的递增预约号（同 CPU 顺序证据）；`k`=kind；`id`=请求号（u32 atomic_inc；optee 侧 `req->r_oe_rid`；k17 的 id 是 **CID**，与 k1–k11 的 RID 不同）；`ts`=monotonic ns（跨 CPU 近似）；`age_ms`=dump 时距 ts；`a/b/c`=kind 字段；`pid`=当前 pid；`comm` 不在该行（需按 pid/日志/其他记录关联）。
- `HB`：复用既有 8s per-CPU hrtimer 心跳；`cnt`=心跳次数、`recs`=保留条数（32）、`idx`=累计、`wrap`=已覆盖数（2t77 cpu0: cnt=63 recs=32 idx=3740 wrap=3708）。**HB 是「该 CPU 记录器还活着」的粗判**。
- `battery ready (2t57) cpus=8 recs=32`：late_initcall 自检 + kind=0 INIT；2t77 3.031s 出现。
- **限流/边界**：每 CPU 32 槽、全局最多 8×32=256 条；dump 约 ≤270 行（begin+8 HB+≤256 记录+end）；`n`=实际有效条数（2t77 r2 `n=256`，所有槽均满）；被覆盖的旧记录不可恢复。dump 仅由 RCU stall/RDUMP 触发。`ts` 跨 CPU 只作近似，**不能当严格因果/配对**。

**kind 表（k0–k17；2t57 起；k16 2t58 加；k17 2t60 加；2t77 的 cat=4 是新增）**

| k | 名称 | a / b / c | 2t77 备注 / 读法 |
|---:|---|---|---|
| 0 | INIT | num_online_cpus / 32 / 0 | `R-OE: battery ready` 自检 + 一条 kind=0 INIT 记录；2t77 3.031s battery ready 有；r2 dump 的 256 条里未见 k0（按 ring 应为旧记录被覆盖；k0 所在 CPU 未记录） |
| 1 | THRD_ENTER | func / num_params / (supp->ctx != NULL) | optee_supp_thrd_req 入口；c=1 表示有 supp 上下文 |
| 2 | ENQ_PRE | func / num_params / 0 | 入队前 |
| 3 | NOTIFY_PRE | !list_empty(reqs) / reqs_c.done / req_id | 在 `complete(&supp->reqs_c)` 前 |
| 4 | NOTIFY_POST | 同上（complete 后） | 与 k3 成对看唤醒是否发生 |
| 5 | WAIT_ENTER | func / num_params / 0 | 进入 wait 前 |
| 6 | WAIT_EXIT | `__w`（0=timeout；>0=成功，值为剩余 jiffies）/ `req->c.done` / waited_j | k5 后无 k6 = 卡在 wait；2t77 有 `a=0x4e2`（1250=5s 剩余）→ 成功 |
| 7 | SEND_PRE | ret / `req->c.done` / in_queue | supp 发送前 |
| 8 | SEND_POST | ret / 0 / 0 | |
| 9 | RECV_ENTER | !list_empty(reqs) / req_id / reqs_c.done | supplicant 取请求前 |
| 10 | RECV_POP | func / id / req_id | 成功 pop 到请求 |
| 11 | RECV_WAIT_EXIT | __w / reqs_c.done / !list_empty | supplicant 等 reqs_c 返回 |
| 12 | SMC_WRAP_ENTER | offs / 0 / 0 | `optee_smc_do_call_with_arg` 入口（wrapper） |
| 13 | SMC_WRAP_RET | rc / code（0 正常；1 arg err；2 rpc_arg err；3 tee_shm_get_pa err）/ 0 | wrapper 返回；k13 无 k12 需查乱序/覆盖 |
| 14 | SMC_RAW_PRE | `param.a0`（SMC func id）/ 期望 CPU（上次 k16 res.a3；无则 0xffffffff）/ bit0 首次 resume、bit1 expected online、bits16..31 rpc_seq | **k14 后无 k15 = SMC 未返回** |
| 15 | SMC_RAW_POST | `res.a0`（SMC 返回/状态）/ 0 / 0 | 与 k14 配对；返回后才会继续 |
| 16 | SMC_RPC_RET（2t58） | `res.a0`（RPC 返回 id = 0xffff0000｜func）/ 期望 CPU（res.a3）/ bit0 CPU 合法、bit1 online、bit2 FOREIGN_INTR、bit3 CMD、bit4 ALLOC、bit5 FREE、bit6 other、bits16..31 rpc_seq | 看 RPC 回包与 expected CPU |
| 17 | PC3 phase（2t60；2t77 cat4） | a：**0 WAIT / 1 ACQUIRED / 2 PRE_UNLOCK / 3 POST_UNLOCK**；b：**1 mitee / 2 gatekeeper-gate / 3 keymaster-gate / 4 tgid-leader（2t77）**；c=0；**id=CID** | 仅 `pc3_lock` 路径，一次最多 4 条；`a=0` 无 `a=1` = 等锁；`a=1` 无 `a=3` = 持锁中；**2t77 r2：cat4=16、cat3=32**（k17 共 48 条） |

**2t77 实例（r2 dump）**
```
R-OE: HB cpu=0 age_ms=0 cnt=63 recs=32 idx=3740 wrap=3708
R-OE: c=0 s=3708 k=15 id=262 ts=194152643395 age_ms=312954 a=0xffff0004 b=0x0 c=0x0 pid=3247
R-OE: c=0 s=3715 k=17 id=262 ts=194158043395 age_ms=312949 a=0x2 b=0x4 c=0x0 pid=3247
R-OE: dump end n=256 now_ns=507107235414
```
- 上面 k17 `a=0x2`(PRE_UNLOCK)/`b=0x4`(tgid-leader) 说明 2t77 的 tgid 扩门确实命中过（cat=4）。
- **怎么判**：先看有没有 `banner 2t77 r_pc3_gate=1 r_pc3_sec=90 r_pc3_tgid=1`（2t77 19.196s 有）；再看 k17 cat 分布；再看某 CPU 的 k14 有无 k15、k14 的期望 CPU 是否等于另一 CPU 的 k14（并发 SMC）；k17 `a=0→1` 延迟看等 PC3 多久；`k12→k13` 是否闭合；k5→k6、k1→k8 等 supp 周期是否闭合。**注意 ring 32 覆盖**：2t77 r1/r2 只保留了最后 32 条/CPU，不能据「没看到 k14/k15」断言没发生。
- `R-PC3G: engaged tgid-leader ...` 是 optee 首次命中时的一条 `pr_info`（`atomic_t r_pc3_engaged_tg`，仅首条）；2t77 的已有 dmesg/console 窗口**未捕获**该行（banner 有；k17 cat4 有 → 命中事实成立，行本身按报告应在，未记录原文）。

### 2.4 R-SPIN / R-SPIN2

- **R-SPIN**（`mm/pgtable-generic.c` `__pte_offset_map_lock()`）：把 pte 锁 `spin_lock` 换成 `spin_trylock` 计时循环；`d>2e9 ns`（2s）→ `pr_emerg("R-SPIN: ptl spin %llu ms: lock=%px val=0x%x cpu=%d pid=%d comm=%s dump#%d")` + **panic**（`R-SPIN: pte lock spin > 2s`）。**2t77 0 行** → 未发生 pte 锁 >2s 自旋。
- **R-SPIN2**（`kernel/locking/qspinlock.c` `queued_spin_lock_slowpath`）：4 个等待点计时；当前格式 `slowpath spin >30s lock=... val=... cpu=... pid=... comm=... dump#%d`，随后 `rec cpu=... frame[i] ...`、`rec cpu=... age_j=... last_age_j=... lock=... val=...`。**2t77 0 行**。历史 2dy 2s 阈值版本曾命中 lru_lock；当前字符串为 30s，阈值若需确认以源码为准（报告未逐版列出）。
- 读法：`lock` 与 `R-PTL` 的 `WAIT/WAITW/HOLD/LRUHOLD` 对照；`val` 的 owner 编码（`R-PTL` 的 `owner_cpu=((val>>18)&0x3fff)-1`）可看持锁者；但两个 tag 都触发得很少（2t77 为 0）。

### 2.5 R-CORE（DRM core check）

- 位置：`drivers/gpu/drm/drm_atomic.c` 的 `r_core_dbg()`（`p15_rcore.py` 把 22 处 `drm_dbg_atomic` core check 改成 `pr_err("R-CORE: "+...)`；2t77 kernel 仍含）。
- 触发：DRM core `drm_atomic_check` 的各类 check 失败时（无预算、`pr_err` 在 loglevel=4 可见）。
- 2t77 实例（29.773s，composer）：
```
R-CORE: [CRTC:118:crtc-0] active without enabled
R-CORE: [CRTC:118:crtc-0] atomic core check failed
```
- 读法：配合 `R-ACHK: drm_atomic_helper_check ret=%d`、`R-ACHK: plane[...] check_plane_state ret=...` 看是哪层拒绝；R-CORE 是 **core 自身**的 check 文本，非 `mediatek-drm` 模块的 R-* 前缀；2t77 这两行**没有阻止**后续显示（display 仍工作），不要看到就判死。

### 2.6 R-LRU

- 位置：`mm/swap.c` `lru_cache_disable()` 入口 `pr_emerg("R-LRU: caller=%pS cpu=%d pid=%d comm=%s")`（2t77 vmlinux strings 有；`kern_lru_patch.py`）。
- 触发：**每次** `lru_cache_disable()`；无预算/无节流 → 高频（2t77 110 行，最早 0.145s `swapper/0`，随后 init/HwBinder 的 `__alloc_contig_migrate_range`）。
- 用途：直接看谁在调 `lru_cache_disable`（CMA/alloc_contig 路径）；若 RCU stall 时大量出现，结合 `R-PTL: EVT lru_disable` / `R-SPIN2`。2t77 实例：
```
R-LRU: caller=__alloc_contig_migrate_range+0x58/0x234 cpu=0 pid=1 comm=swapper/0
```

### 2.7 内核侧已不在当前镜像（摘要，详见 §6）

- **R-BT**（2t50/2t51 的 all-CPU backtrace；2t57 起源码树恢复 `.bak_pre2t50`，`grep r_ptl_allstacks`=0；2t77 vmlinux `R-BT`=0）。
- **R-RBT**：在 vmlinux、模块与报告里均未找到（疑为 R-BT 误写）；**未记录**。
- **R-FSRPC** 不在 vmlinux（在 optee.ko，当前是 `pr_debug`；见 §3.2）；**R-UFSQ** 在 ufs ko；**R-ANDROID3/RDUMP/R-UMH** 在 timer ko；**R-ACHK/R-ALPHA71/R-ABI70/R-DSI*** 在 DRM ko。


---

## 3. 模块打点（2t77 实际加载/存在）

### 3.1 加载状态（`modules.load` 135 + TWRP extras + staged）

- **Android first-stage**（`lib/modules/modules.load`，135 项）：包含 `optee`、`mediatek-drm`、`system_heap`、`ufs-mediatek-mod`、`blocktag`、`r_android_timer`、`scp`、`mali_kbase_mt6893`、`mtk_gpufreq_mt6893`、`leds-mtk`/`leds-mtk-disp`、`mt6360-core`、`ares_battery_psy`、`ares_primary_chg`、`mtu3`、`focaltech_touch`、`clk-mt6893-pg`、`clk-mt6893-mm`、`aee_hangdet` 等。
- **不在 `modules.load`**：`r_kglog`（存在但未加载）、`clk-mt6893-cam_m/ra/rb/rc`（TWRP `twrp_insmod.sh` extras 加载；`R-CAM1` 块）；WiFi 23 ko 在 `wifi_staged/`（手动）。
- **TWRP 分支**：`twrp_insmod.sh` 另加载 display 闭包/充电/USB/audio/SHUB/camera 等 extras；其日志前缀 `R-DISP2-INMOD` 与 `R-*` 见 §4。

### 3.2 DRM（`mediatek-drm.ko`，`be7d47d9…`）— 13 个 tag

> 2t77 strings 实测：`R-ABI70, R-ALPHA71, R-ACHK, R-SGDBG, R-DSI66, R-DSI67, R-DSI68, R-DSI69, R-DSI69L, R-DRM2, R-DISP9, R-DISP11, R-TE`。**`R-MOD`/`R-OVLDBG` 不在当前**（§6）。

#### R-ABI70 — HWC ABI 兼容（2t70 修复）
- 来源：`mediatek-drm` ioctl caps/session/layer 兼容层（2T70_BUILD）；`R-ABI70` 首次结果记录。
- 2t77 实测（仅 2 行，boot 24.610/25.251s）：
```
R-ABI70: caps kdata=52 flag_off=4 hw=26757 flags=0x147 hrt=1 mml=0 ret=0
R-ABI70: session kdata=68 legacy_prefix=16 id=0x10000 vsync=6088 phys_um=70200x152100 ret=0
```
- 字段：`kdata`=内核 buffer 大小（caps 52B / session 68B）；`flag_off=4`；`hw`=HWC 版本/硬件字段（26757）；`flags=0x147`（`hrt=1 mml=0` 等位）；`hrt`/`mml`；`ret`=0 成功。session：`legacy_prefix=16`（stock HWC 16B 输出前缀）、`id=0x10000`、`vsync=6088`、`phys_um=70200x152100`、`ret=0`。
- 其他格式（2t77 未触发）：`layer legacy size=128 native=288 mml_ptr_present=%u/%u/%u (not followed)`、`layer start abi=%u displays=%u layers=%d/%d/%d/%d`、`layer result abi=%u ret=%d hrt_idx=%u hrt_num=%d`、`illegal map bank=%pa comp=%u state_comp=%u idx=%u lye=%u ext=%u max=%d frame=%u`、`blob match requested=%u found=%u ref=%d ddp=%u planes=%u/%u/%u/%u/%u`、`legacy rejected incompatible mmsys/MML/SPHRT`。
- 触发/限流：caps、session **每次 boot 首次结果各一条**（2t77 只有 2 行；报告原文「首次结果记录」，具体 once 机制未逐行注明）；layer/illegal map/blob 在对应路径触发（2t77 0）。**不是**高流量 tag。
- 读法：`ret!=0` → ABI 包装失败；`legacy_prefix=16` 确认 session 给 stock HWC 留了 16B；`blob match` / `illegal map` 用于 layering/MML 映射问题（2t69 `blob_empty` 见 R-DSI69L）。

#### R-ALPHA71 — OVL alpha 合成采样（2t71 加、2t76 扩 alpha 修复）
- 来源：`mtk_disp_ovl.c` `mtk_ovl_layer_config` 等；**缓冲的 CRTC0 / MT6885 OVL 层**；2t76 起仅对 verified legacy fd + 两个显式 vendor alpha 属性（`props & 3 == 3`）应用 stock alpha；`R-ALPHA71` 仍保留并加 `legacy_applied / tag / CONST_BLD` 输出。
- 采样规则（`work\disp_port\drm_2t71\BUILD.md` 第 5 行、`drm_2t76\BUILD.md`）：**仅 uptime ≥70s 启用**；**仅状态变化时记录**；**两条/entry**；两行各自 **15s 预算**（6 条普通 / 8 条 alpha 或 blend 变化）；**每 boot ≤144 entries**。2t77 54 行（27 entries；最早 139.0s）。
- 格式：
```
R-ALPHA71: ms=%llu txn=%llu plane=%u/%u z=%u bank=%pa idx=%u lye=%u/%u fmt=%#x mod=%#llx tag=%u has_a=%u legacy_fd=%u legacy_write=%#x base_a=%#x base_blend=%u vendor_a=%u/%u
R-ALPHA71: txn=%llu plane=%u compiled_con=%#x aen=%u alpha8=%u man=%u const=%u final_blend=%u legacy_applied=%u premult_arg=%u pitch_reg=%#x stock_compare_aen=%u alpha8=%u man_from_bit0=%u stock_no_const_write=1
```
- 字段：`ms`=uptime ms；`txn`=submit txn id（`txn=0`=未关联）；`plane=%u/%u`（两索引；报告称物理/扩展索引与 OVL bank）；`bank`=OVL 基址；`fmt/mod/tag`=FourCC/modifier/stock private tag；`has_a/legacy_fd/legacy_write`（`0x3`=两个 vendor alpha 属性都写）；`base_a/base_blend`；`vendor_a=AEN/alpha8`；第二行：`compiled_con`、`aen`、`alpha8`、`man`、`const`、`final_blend`、`legacy_applied`、`premult_arg`、`pitch_reg`、`stock_compare_aen`、`man_from_bit0`、`stock_no_const_write=1`。
- 2t77 实例（139.004s，触摸渐隐）：
```
R-ALPHA71: ms=138998 txn=2393 plane=5/78 z=0 bank=0x0000000014000000 idx=5 lye=2/1 fmt=0x34324241 mod=0xa00000000000001 tag=1 has_a=1 legacy_fd=1 legacy_write=0x3 base_a=0xffff base_blend=2 vendor_a=1/255
R-ALPHA71: txn=2393 plane=5 compiled_con=0x28031ff aen=1 alpha8=255 man=1 const=0 final_blend=2 legacy_applied=1 premult_arg=1 pitch_reg=0x344 stock_compare_aen=1 alpha8=255 man_from_bit0=1 stock_no_const_write=1
```
- 读法：`legacy_applied=1` + `man=1` + `const=0` + `alpha8` 应随 vendor alpha（153→132→112→91）变化（2t76a 用户确认画面/小圆点正常）；`legacy_applied=0` 走原生路径；2t77 实测 `legacy_applied=1`、`alpha8=255`（该层）、`man_from_bit0=1`。`vendor_a=1/255`、`base_a=0xffff`、`base_blend=2` 说明 OVL 原本只读 base alpha（H1）。

#### R-ACHK — DRM atomic check 打点（当前 `pr_err` 常开，量大）
- 来源：`mtk_drm_drv.c:2040`（`R-ACHK: enter allow_modeset=`）、`mtk_drm_plane.c`（plane check 失败）、`mtk_drm_drv.c` atomic check 返回/DUMP（`P[]/C[]/N[]`）；2t42 clean 曾改 `pr_debug`，**当前 2t77 是 `pr_err`**（2t77 r1 2397 行），loglevel=4 仍出。
- 触发：**每次** atomic_check 入口（无预算）；失败时追加 plane/ret/DUMP；2t77 2397 行几乎全是 `enter allow_modeset=1`（2t77 无失败行）。
- 格式（常用）：
```
R-ACHK: enter allow_modeset=%d
R-ACHK: plane[%d:%s] check_plane_state ret=%d crtc=%d src=%dx%d dst=%dx%d fb=%dx%d mode=%dx%d
R-ACHK: plane[%d:%s] gem null fmt=0x%x -> -EFAULT
R-ACHK: plane[%d:%s] get_crtc_state err=%ld
R-ACHK: drm_atomic_helper_check ret=%d
R-ACHK: ===== DUMP allow_modeset=%d =====
R-ACHK: P[%d] %s id=%d crtc=%s fb=%ux%u fmt=0x%x mod=0x%llx src=%u,%u,%u,%u dst=%d,%d,%ux%u rot=%u alpha=%u blend=%u zpos=%u
R-ACHK: C[%d] %s id=%d en=%d act=%d mode=%dx%d@%d clk=%d mchg=%d achg=%d cchg=%d pchg=%d ovlp=%llu lye=%llu pres=%llu sfpres=%llu dispmode=%llu hwbl=%llu skipcfg=%llu
R-ACHK: N[%d] %s id=%d idx=%u crtc=%s csc_bl=%llu nits=%llu
R-ACHK: ===== DUMP END =====
```
- 读法：`enter allow_modeset=` 频次=atomic_check 频次；若 25Hz/秒级刷屏（TWRP 曾 3029 行/140s；Android 2t77 2397 行）先考虑日志洪水；`plane... ret!=0` 或 `drm_atomic_helper_check ret!=0` → 找对应 `R-CORE:` 行；`P[]/C[]/N[]` 是失败时快照。
- **注意 2t77**：`R-ACHK: enter allow_modeset=1` 2397 行；`R-ACHK` 无开关；想静音需重编（2t42 clean）或改 loglevel 无效（pr_err）。

#### R-SGDBG — PRIME import 的 sg 连续性诊断
- 来源：`mtk_drm_gem.c:648` `mtk_gem_prime_import_sg_table`；`pr_err` 常开。
- 格式：`R-SGDBG: import nents=%u addr=0x%llx size=%lu`
- 2t77 实例（188 行；去重 187，nents 全部=1）：`R-SGDBG: import nents=1 addr=0xd5200000 size=10608640`。
- 读法：`nents=1` 且 addr 在 32-bit/DMA32 范围 → 单段可；`nents>1` / `addr` 高 → 看 `R-DMA32F`/`R-CMA`；与 `R-DRM2` site 2 失败、`mtk_mm_heap_map_dma_buf map fail` 配；无预算。

#### R-DSI66 / R-DSI67 / R-DSI68 / R-DSI69 / R-DSI69L — 首次 CRTC0 CMDQ 超时诊断
- 来源：`mtk_disp_ovl.c`/`mtk_dsi.c`/`mtk_drm_crtc.c` 等（2t66–2t69）；`pr_err`。**2t77 0 行**（无 cmdq timeout）。
- **触发**：`R-DSI66/67/68` = **首次 CRTC0 CMDQ timeout** 快照（2t66/67/68）；`R-DSI69/69L` = 首次超时或首次受限输出时统一打印一次（2t69）。无周期/无预算（一次性）；之后同 boot 不重复（首次）。
- 关键格式：
```
R-DSI66: now_ns=%llu clk_ref=%d DSI registers skipped
R-DSI66: mutex=%d en=%#x cfg=%#x sof=%#x mod0=%#x mod1=%#x inten=%#x intsta=%#x
R-DSI66: raw_irq n/last_ns te=%lld/%lld frame=%lld/%lld cmd=%lld/%lld dsi=%lld/%lld
R-DSI67: CRTC%d timeout now_ns=%llu
R-DSI67: mutex %pa id=%d IRQ unobservable / RDMA %pa registers/IRQ unobservable / no RDMA in current CRTC path; unobservable
R-DSI68: OVL %pa now_ns=%llu en=%#x sta=%#x src=%#x ext=%#x path=%#x roi=%#x addcon=%#x flow=%#x inten=%#x intsta=%#x
R-DSI68: plane frame=%u ns=%llu id=%u fb=%u->%u why=%#x fmt=%#x mod=%#llx dst=%d,%d,%u,%u src16=%u,%u,%u,%u
R-DSI68: mmsys %pa now_ns=%llu valid=%08x/... ready=%08x/...
R-DSI69: OVL %pa layer_max=%d rdma_ctrl0=%#x rdma_ctrl1=%#x lc_con=%#x
R-DSI69: map seq=%llu plane=%u fb=%u bank=%#x comp=%u state_comp=%u idx=%u raw_lye=%u/%u final=%u/%u fallback=%u limit=%u
R-DSI69: write seq=%llu #=%u src=%u layer=%u off=%#x pc=%pad addr=%#x val=%#x mask=%#x append_rc=%d
R-DSI69: pkt=%p seq=%llu base=%pad alloc_sc=%llu frame=%u gen_ns=%llu submit_attempt_ns=%llu mbox_submit_sc=%llu trigger_sc=%llu irq_sc=%llu cb=%u err=%d maps=%u writes=%u
R-DSI69L: %s count=%d nonzero=%d last=%d last_nonzero=%d
R-DSI69L: %s count=%d requested=%u found=%u
```
- 2t69 实例（判读样本，供格式参考）：`R-DSI69L: lye_call count=0`、`caps_call=1 ret=-14`、`info_call=1 ret=-14`；`R-DSI69L: blob_empty count=880 requested=878 found=0`；`R-DSI69: map ... comp=31 state_comp=0 fallback=1 ... limit=2`；`R-DSI69: write seq=846 #0 src=1 layer=0 addr=0x140010c0 val=0x1` / `#1 src=4 layer=4 addr=0x140010c0 val=0x100000`（PITCH_MSB 覆盖 RDMA_CTRL0 的 root cause 证据）。
- 读法：先看 R-DSI66/67/68 定位是哪一级（DSI/RDMA/mutex/OVL/MMSYS）；R-DSI69 看 map/write 的 0x140010c0 覆盖与 5-plane 冲突；R-DSI69L 区分 ioctl 没调（count=0）vs copy 失败（last=-14/EFAULT）vs blob_empty。2t77 不触发（无 cmdq timeout）。

#### R-DRM2 — DRM 状态 ring + summary（仅 PRIME import 失败）
- 来源：`mediatek-drm.ko`（`gem/fb/plane/drv/crtc`）；`r_drm2_ring[256]`；`spin_trylock_irqsave`（拿不到锁丢该条，不等待）；`seq` 是 submit 计数，**不是 join key**。
- 触发：**平时零 printk**；仅在 **PRIME import 失败（site=2）** 时调 `r_drm2_summary()`：**uptime ≥90s、距上次 ≥5s、每 boot ≤6 次、每次 ≤16 行**；输出 `==== summary why=... up_s=... cur_seq=... n=... tot=... ====` + `R-DRM2: seq=... site=... a=0x... b=0x... c=0x...` + `summary end`。
- sites（2T62_BUILD）：1 import 成功（inode/size）；2 import 失败（errno/inode/size → summary）；3 fb init 成功；4 plane atomic check（index1）；5 plane atomic update（index1）；6 atomic_check 入口；7 helper check 后（ret）；8 commit 入口；9 state_free（仅销毁）；10 finish_page_flip（POST，flip 完成点）；site11（plane disable）**未含在 FINAL**。
- 2t77：**0 行**（无 PRIME import 失败；且 2t77 的 `R-SGDBG nents=1` 全成功）。读法：`why`/`up_s`、`tot` 看总记录；`n≤16` 是最后快照；结合 `R-SGDBG`/`R-CMA`/`mtk_mm_heap_map_dma_buf` 找 import 失败。

#### R-DISP9 / R-DISP11 — 显示 probe/bind 诊断
- 来源：`mtk_drm_probe`/`mtk_drm_bind`/component/`ovl probe` 等（2t70/2t71 的 probe 日志）；`R-DISP9` 在 2t77 136 行，`R-DISP11` 2 行；`R-DISP9` 大多是 boot probe（5.15s 起），不是周期打点。
- 关键格式：`R-DISP9: mtk_drm_probe enter node=%pOF`、`mtk_drm_bind enter`、`kms_init M4U=%d iommu_present=%d`、`helper STAGE=%d M4U=%d CMDQ=%d MMQOS=%d`、`ovl probe enter`、`component_master_add_with_match ret=%d`、`ddp_comp_init ok comp_id=%d node=%pOF`；`R-DISP11: %s: no mtk-dre30-support on disp_aal0, default 0`。
- 2t77 实例：`[5.151] R-DISP9: mtk_drm_probe enter node=/dispsys_config@14116000`；`[5.229] R-DISP11: disp_mdp_aal_probe: no mtk-dre30-support on disp_aal0, default 0`。
- 读法：看 probe/bind 是否走通、M4U/IOMMU/CMDQ/MMQOS 状态；`R-DISP11` 是 AAL 缺 DT 的提示（default 0，不是错误）。2t77 显示正常。

#### R-TE — fps/te 相关（字段可见；触发/限流未记录）
- 2t77 strings：`R-TE target_fps:%u fps_level:%u dirty:%u min_fps:%u`、`R-TE fps_level_old:%u min_fps_old:%u`（另有 `R-TE` 裸串）。**2t77 0 行**；报告/文档未查到其触发条件与限流（**未记录**）。按格式看是 fps level/min_fps 变化时的调试输出；未确认是否默认启用/或仅特定路径。**不要把它当已启用**（本次仅能确认字符串在镜像中）。

#### R-MOD / R-OVLDBG — 不在当前（见 §6）
- `R-MOD`：2t62 的 `format_mod_supported` 放行补丁名，不是独立输出行；当前 `mediatek-drm.ko` 无 `R-MOD` 字符串。
- `R-OVLDBG`：2t43/45 的 OVL alpha 探针（v1/v2），2t71 起换 R-ALPHA71；当前 0。

### 3.3 optee（`optee.ko`，`da3f6adc…`）— 6 个 tag + R-OE hooks

#### R-PC3G — PC3 串行化门（`optee_smc_do_call_with_arg` 的 `optee_call_mutex`）
- 参数：`r_pc3_gate=1`、`r_pc3_sec=90`、`r_pc3_tgid` 默认 1（2t77 banner 实测）。
- 门规则：`comm` 含 `mitee` → cat=1；`r_pc3_tgid && group_leader->comm` 含 `mitee` → cat=4（2t77 新增）；`r_pc3_gate && uptime≥90s` 且 `comm==gatekeeper@1.0-` → cat=2、`keymaster@4.0-s` → cat=3。只有进门的 SMC 才会 `r_oe_rec(17, cid, phase, cat, 0)`（k17）。
- 输出（3 种 engaged 行）：
```
R-PC3G: banner 2t77 r_pc3_gate=%u r_pc3_sec=%u r_pc3_tgid=%u first_comm=%s
R-PC3G: engaged gatekeeper pid=%d comm=%s uptime_j=%llu gate=%u sec=%u
R-PC3G: engaged keymaster pid=%d comm=%s uptime_j=%llu gate=%u sec=%u
R-PC3G: engaged tgid-leader pid=%d tgid=%d comm=%s leader=%s gate=%u sec=%u
```
- 触发/限流：banner 在 optee 初始化时 1 条（2t77 **19.196s** `first_comm=kworker/7:1`）；gatekeeper/keymaster engaged 首次（是否仅首次报告未逐字说明）；**tgid-leader 仅首次一条**（`atomic_t r_pc3_engaged_tg`）；每次命中都有 k17（≤4 条/次）。2t77 日志：**banner 1 条；engaged 行未捕获**；r2 k17 **cat4=16 / cat3=32**。
- 读法：banner 确认 3 个参数；k17 `a=0→1` = WAIT→ACQUIRED；`a=1` 后无 `a=2` = 持锁穿过 SMC/等 supp；k17 cat 区分谁拿的锁；配合 k14/k15 看是否还有绕过 PC3 的并发 SMC。**`r_pc3_tgid=0` 可回退 2t61 行为；`r_pc3_gate=0` 去掉 gk/km 门**（未在本文验证）。

#### R-FSRPC — optee 文件系统 RPC（当前 `pr_debug`，默认静默）
- 来源：`optee.ko` `r_fsrpc_save`；格式 `R-FSRPC sub=%lu np=%u sz=%lu va=%px path=%.64s`（无 pid/comm；2t77 未触发，整串实读）。
- 触发：optee 走 FS RPC 时；2t36 起把 `pr_err` 改为 `pr_debug`（2t36 BUILD）→ **`loglevel=4` 下不显示**；2t77 0 行；**不是已删除**（strings 有）。要恢复看：旧轮次（2t35 及以前）或 dynamic debug（未记录具体命令/未验证）。
- 读法：`sub`/`sz`/`va`/`path` 看 TEE 请求的文件；2t77 `R-PTL: FSRPC`（不同 tag！）仍会 dump，但 path 乱码。

#### R-SUPPTO / R-SUPPD / R-SUPPEINTR / R-SUPPEINTR-RECV — supp wait 超时/慢/信号
- 来源：`optee.ko` `supp.c`（2t48 quiet / 2t56 A+B 的当前版；`r_pc3_gate` 同一 ko）。
- 当前 2t77 strings：`R-SUPPTO`、`R-SUPPD`、`R-SUPPEINTR`（when=pre/post）、`R-SUPPEINTR-RECV`；**无 `R-SUPPW`**（2t41 的旧诊断，已不在）。
- 格式：
```
R-SUPPTO cpu=%d pid=%d comm=%s req=%px func=%u np=%u in_queue=%d done=%u ret=%u ctx=%px req_id=%d wait_lock=%08x waited_j=%lu list_empty=%d reqs_done=%u
R-SUPPD cpu=%d pid=%d comm=%s req=%px func=%u done=%u ret=%u waited_j=%lu
R-SUPPEINTR when=pre/post __w=%d pid=%d comm=%s req=%px func=%u np=%u ctx=%px sigp=%d sigpnd=%lx blocked=%lx waited_j=%lu
R-SUPPEINTR-RECV __w=%d pid=%d comm=%s req_id=%d reqs_done=%u list_empty=%d sigp=%d sigpnd=%lx blocked=%lx
```
- 触发/限流：`R-SUPPTO` = `optee_supp_thrd_req` 5s timeout（当前 quiet 版 `wait_for_completion_interruptible_timeout(&req->c, 5*HZ)` 超时；`waited_j`=已等 jiffies）；`R-SUPPD` 仅 `waited_j≥1s` 的慢 wait；`R-SUPPEINTR` 在 wait 返回 `<0`（EINTR）时 pre/post；`R-SUPPEINTR-RECV` 在 tee-supplicant 的 `optee_supp_recv` wait 被信号打断。**2t77 全部 0 行**（未出现 5s 超时/≥1s 慢 wait/信号）。
- 读法：`R-SUPPTO` 出现时看 `in_queue`（1=还在队列）/`done`/`ret`/`wait_lock`/`req_id`/`list_empty`/`reqs_done`；`R-SUPPEINTR` 看 `sigpnd/blocked/ctx`（`ctx` 非 NULL → 不可中断重等 5s）；`R-SUPPEINTR-RECV` 看 supplicant 被信号打断。当前 `waited_j` 与 `R-OE k6/k11` 可互证**（2t54/55 的 EINTR 假说；2t56 加了打点但 2t57 转 R-OE）。**2t77 没有超时行 ≠ wait 永远正常**（`R-OE k14→k15` 没闭合才是硬证据；R-SUPP* 只是辅助）。

#### R-OE hooks（optee 侧）
- `supp.c` 的 `r_oe_rec(kind,...)` 写 k1–k11、k14–k17；`r_oe_rid` 请求号；`r_oe_cid_next/seq`。R-OE 的打印/ring 在内核（§2.3）；optee 无 `R-OE:` 文本（`strings` 只有 r_oe_* 符号）。**当前启用**；2t77 r2 n=256。

### 3.4 UFS / blocktag（`ufs-mediatek-mod.ko` `41c2aedf…`）

#### R-UFS-PA — PA adapt 读前/读后（`dev_info`，仅 dmesg）
- 来源：`ufs-mediatek-mod` 的 `ufs_mtk_pre_pwr_change`/`configure_adapt`/`readback`（2t14 起）；2t77 6 行（3.631–3.808s）。
- 格式：`PA_LOCALVERINFO ret=%d ver=0x%x`；`pre_link hw_ver.major=%d`；`req gear[%d,%d] lane[%d,%d] pwr[%d,%d] rate=%d; cur gear[%d,%d] pwr[%d,%d] rate=%d; hw_ver.major=%d`；`FORCE PA_INITIAL_ADAPT gear_tx=%d major=%d pre_adapt=%d (get_ret=%d)`；`configure_adapt(INITIAL) ret=%d`；`readback PA_TXHSADAPTTYPE=%d (ret=%d)`。
- 2t77 实例：`ver=0x5`、`major=3`、`req gear[4,4] lane[2,2] pwr[1,1] rate=2; cur gear[1,1] pwr[5,5] rate=0`、`FORCE ... gear_tx=4 major=3 pre_adapt=3 (get_ret=0)`、`configure_adapt(INITIAL) ret=0`、`readback PA_TXHSADAPTTYPE=3 (ret=0)`。
- 触发：boot `pre_pwr_change` + 每次 post-error re-init；`dev_info`（loglevel=4 不进 console，**dmesg 有**）；无预算。2t18 更正：**`readback=3` 正常（NO_ADAPT），不是写失败**；`major=3` 是好/坏 boot 同路径；don't 用它判 flake。
- 读法：看 `major`（2 vs 3）与 `gear`；2t77 `major=3` 正常；`readback` 除非 ret!=0 否则不判错。

#### R-UFSQ — UFS 错误风暴节流/首错 (pr_emerg；2t77 0 行)
- 来源：`ufs-mediatek-mod`（`ufs_mtk_event_notify` / `ufs_mtk_dbg_register_dump` 的 quiet 版；当前 `apearlyfix`）。
- 格式与触发/限流（`work\ufs\REPORT.md` §11.10/11.13/11.14）：
```
R-UFSQ: EVT#%d evt=%d val=0x%x uptime=%llds state=%d gear=[%d,%d] saved_err=0x%x saved_uic_err=0x%x out_reqs=0x%lx errors=0x%x uic_error=0x%x
R-UFSQ: FIRST-UIC-ERR uptime=%lus saved_err=0x%x saved_uic_err=0x%x state=%d gear=[%d,%d] dl_err=%llu pa_err=%llu nl_err=%llu tl_err=%llu dev_reset=%llu host_reset=%llu
R-UFSQ: FULL-DUMP #%lu uptime=%lus saved_err=0x%x saved_uic_err=0x%x dl_err=%llu pa_err=%llu dev_reset=%llu host_reset=%llu
R-UFSQ: throttled calls=%lu uptime=%lus first_err_age=%lus saved_err=0x%x saved_uic_err=0x%x dl_err=%llu pa_err=%llu nl_err=%llu tl_err=%llu dev_reset=%llu host_reset=%llu
R-UFSQ: force reset for PA lane err reg=0x%x
R-UFSQ: EARLY-PANIC2 fatal UIC err evt=%d val=0x%x uptime=%llds state=%d gear=[%d,%d] saved_err=0x%x saved_uic_err=0x%x out_reqs=0x%lx errors=0x%x uic_error=0x%x
```
- 触发/限流：`EVT#` 前 **16** 个 UIC 事件逐条 pr_emerg（`evt=0`=PA_ERR、`evt=1`=DL_ERR；2t46 实例 `EVT#1 val=0x80008000`、`EVT#2 val=0x80000001`）；`FIRST-UIC-ERR` 首次错（一次）；`FULL-DUMP #1/#2` 前 2 次且非 EH-in-progress → 走原完整 dump；之后**每 ≥5s** 一行 throttled（不再 full dump）；`EARLY-PANIC2` 致命错（DL `(0x2000|0x1|0x2)` → NAC/TCx/bit13；PA `&0x1F` 非 lane；NL/TL/DME/FATAL）→ **panic**；`force reset for PA lane err` 在 lane 位 PA 错（`reg & 0x3`，lane0/lane1/both）→ force reset + delayed EH，不 panic；bit15-only（`0x80008000`）**不致命**。
- 2t77：**0 行**（无 UFS 错；`R-UFS-PA` 正常）；2t46 实例 `R-UFSQ: EARLY-PANIC2 ... val=0x80000001` @78.83s；2t14/15 lane1-only 0x80000002 风暴。
- 读法：先找 `FIRST-UIC-ERR uptime`（onset），`gear=[4,4]`；再看 `EVT#` 的 `val`（0x80000001=NAC、0x80008000=PA_INIT bit15、0x80000002=lane1、0x80000003=lane0+1、0x80008001=NAC+PA_INIT）；`throttled` 看 dl/pa/dev_reset 增长；完整 dump 只前 2 次。`R-UFSQ: EARLY-PANIC2` 是内核 panic 导火索；`R-UFS-EarlyPanic2: fatal UIC error` 是 panic 文案。

#### R-UFS-EarlyPanic2
- `R-UFSQ: EARLY-PANIC2 ...`（上面）之后 panic 文案 `R-UFS-EarlyPanic2: fatal UIC error`（`R-UFS-E` 前缀）；不是独立可 grep 的诊断流。

#### R-UFSREQ / R-RPMBREQ（注意：tag 是 `R-PTL:`，不是 `R-UFS*`）
- `R-UFSREQ`：`ufs_bsg_request()` ring，16；格式 `R-PTL: UFSREQ t_in_age_j dur_j msgcode rpmb_type ret pending pid comm`；2t77 dump **0 行**（2r3 时 `/dev/ufs-bsg` 不存在；2t77 未复核节点）。
- `R-RPMBREQ`：`rpmb-mtk.c` `rpmb_ioctl_ufs_wrap` ring，16；`cmd` 映射同 §2.2 #30；2t77 16 行（`cmd=6 ret=0 pending=0 pid=369 tee-supplicant`）。它是 **RPMB ioctl 进入/退出**，不是 UFS 错误；看 `pending=1`/`dur_j` 找卡住 ioctl。
- **R-BTAG**：没有独立 tag；`blocktag.ko` 的 `btag_ufs_work` 是 MTK blocktag worker（~1/s），不是错误路径；用 `R-PTL: EVT exp` + 栈可看到它；没有 `R-BTAG:` 输出（**未记录**）。
- 相关：`R-PTL: EVT lru_disable`/`R-SPIN2` 的 lru_lock 争用常由 HWC/CMA 触发；与 UFS 风暴是两条线（`work\ufs\REPORT.md` §9.5）。

### 3.5 system_heap（`system_heap.ko`，`be0c9cce…`）— R-CMA* / R-DMA32F / 旧 RDUMP

- **R-CMA**（`R-CMA: size=%lu served_by=%s phys=0x%llx`；另 `R-CMA: size=%lu NO contiguous CMA block (big left=%d small left=%d) -> page-pool fallback, nents>1`）：大块 heap 分配；2t77 `R-CMA:` 9 行；示例 `size=10608640 served_by=big_pool phys=0xdd600000`。
- **R-CMA-POOL**（`preallocated %d blocks of %lu bytes`、`block[%d] page=%p phys=0x%llx`、`take size=%lu page=%p phys=0x%llx left=%d`、`pool full drop page=%p`、`empty for size=%lu`、`cma_alloc stop at %d`、`prealloc disabled by r_cma_pool=0 (TWRP mode)`）：2t77 20 块 × 10,608,640B 预占（`preallocated 20 blocks`；4.239–4.517s）；68 行。**TWRP 传 `r_cma_prealloc=0` → 不预占**（R-CMA-POOL 的 TWRP 行为；2t73 修 TWRP CMA 池）。
- **R-CMA-SMALL**（`block[%d] page=%p phys=...`、`take size=%lu page=%p phys=%llx left=%d`、`preallocated %d blocks of %lu bytes`）：2t77 24 块 × 1,048,576B；25 行。
- **R-CMA-OD**（`alloc size=%lu count=%lu phys=0x%llx`、`release skipped kind=3 pages=%u`）：按需分配/释放；2t77 5 行。
- **R-DMA32F**（`ZONE_DMA32-safe allocator active; order_flags=%#x/%#x/%#x orders=%u/%u/%u`、`pool alloc order=%u gfp=0x%x phys=...`、`HIGH page phys=... order=... gfp=...`、`fallback order=...`）：2t77 1 行 @4.222；用于判 <4GB / 连续池分配。
- **system_heap RDUMP**（`RDUMP: bcb...`、`RDUMP: hb stage=%d`、`RDUMP: skip, not android...`、`RDUMP: task pid=...`、`RDUMP: dump done cnt=...`、`RDUMP: second dump`、`RDUMP: forcing panic`、`RDUMP: forced panic after task dump` 等）：**`r_dump_ms=000000` → 仅 init 跑一次（2t77 4.884s `RDUMP: skip, not android (no zygote/system_server)`），之后 no BCB/no dump/no panic**（2T63_BUILD 第 107 行）。**当前不是活跃的 RDUMP 源**；活跃 RDUMP 是 timer（§3.6）。
- 触发/限流：CMA pool 在 `system_heap` init 预占（Android 默认）；`take` 每次大/小分配；无预算/无节流（但 `R-CMA-POOL` 预占阶段 line 多）。`R-CMA-POOL` 初始 20 大块 + 24 小块（2t77 实测）；`R-CMA:` 9 行（8 行 `size=` + 1 行 heap 说明）：`R-CMA: size=10608640 served_by=big_pool phys=0xdd600000` 是正常分配路径（非错误）；只有 `NO contiguous CMA block ... -> page-pool fallback, nents>1` 才是回退。
- 2t77 读法：`R-CMA-POOL: preallocated 20` 与 `R-CMA-SMALL preallocated 24` 是正常；`R-CMA ... NO contiguous CMA block` 是回退；`R-CMA-POOL: empty` 要小心（可能紧随 page-pool fallback）；`R-SGDBG nents=1` + `R-CMA served_by=big_pool` 是正常显示分配路径。

### 3.6 r_android_timer（`050736f1…`）— R-ANDROID3 / RDUMP / R-UMH / R-WDT / R-TASK 等

#### R-ANDROID3 — boottimer、MI_RIC 清理、timeout dump
- boot 3.11s：`R-ANDROID3: boottimer armed timeout_ms=150000 diag=0 diag_interval_ms=10000 state_interval_ms=0 dump_filtered=1`（2t77）。
- **killed**：`R-ANDROID3: killed MI_RIC=%d mitee=%d at uptime %lus (total %d)`；`miric_kill` 默认 1 → 每 ~5s 杀 MI_RIC（`mitee=0` 因 `mitee_kill=0`）；2t77 52 行（total 递增）；`killed` 仅说明发了 SIGKILL，**mitee 若已 D 态不会立刻死**（历史 2t46）。
- **gsort**：`R-ANDROID3: gsort link present (tick %d) -> rm helper rc=%d`（2t77 12.326s tick 9 rc=0）；`gsort link GONE (tick %d) -> MI_RIC open will fail fast`；`R-UMH: n=.. rc=..` 对应 rm helper。
- **TIMEOUT**（2t76a 实例）：`R-ANDROID3: TIMEOUT 150000 ms: init=%d zygote=%d system_server=%d servicemanager=%d logd=%d vold=%d adbd=%d keystore2=%d hwservicemanager=%d tee-supplicant=%d keymaster_comm=%d gatekeeper=%d apexd=%d netd=%d statsd=%d`；随后 `R-ANDROID3: procs: %s`；`v18 mitee_kill=0 -> skip GPU/DRM dumps (keep FILTERED only)`；`v19 system_server present -> boot completed, skip timeout state/panic`；`R-ANDROID3: boot timeout`（panic 文案，仅未 skip 时）。**2t77 日志未见 TIMEOUT 行**（原因未记录；不能据此说 timer 没 armed——boot 行有）。
- 其他：`R-ANDROID3: diag target = %s (wrote %zu bytes)`、`diag probe %s -> rc=%d`、`diag write ... failed`、`state helper tag=%s rc=%d`、`===== %s KMSG DUMP ...`/`===== END ...`（diag/state helper 控制）；`R-ANDROID3: vmalloc diag buffer failed`。
- 2t77 计数：R-ANDROID3 54（killed 52 + armed + gsort）；**无 TIMEOUT**。触发：boot/每秒 tick/5s kill/150s timeout。

#### RDUMP（r_android_timer 版）— 500s 全量 dump
- boot 3.113s：`RDUMP: kernel timers armed on 8 cpus, 500000 ms`、`RDUMP: hrtimers armed on all online cpus, 500000 ms`、`RDUMP: kernel timer armed 500000 ms`（三条）。
- 2t77 r2：**507.113s** `RDUMP: hrtimer fired (cpu=0)` → `R-PTL: ==== snapshot #1 ...` → `R-OE: ...` → R-PTL 全表 → 507.1228 `RDUMP: timer dump complete, panicking` → `Kernel panic - not syncing: RDUMP timer task dump`（`RDUMP: timer fired (cpu=...)` 为 timer_list 路径；2t77 r2 是 hrtimer 路径）。
- 触发：`r_dump_ms=500000`；每 boot 一次；2t78 改 1800000（30 分钟）；`RDUMP: skip, not android` 只出现在 system_heap 旧 RDUMP（4.884s），**不是** timer RDUMP；timer RDUMP 无 skip 字段（2t77 到点即 dump+panic）。
- 读法：RDUMP 前先看 `hrtimer fired (cpu=0)` 与 `snapshot #1`；之后 R-OE/R-PTL 是同一时刻快照；`RDUMP: timer dump complete, panicking` 是正常收尾。2t77 r2 的 RDUMP 时 `R-OE dump n=256`、`R-PTL RCUMODE exp=1 normal=1 gp_is_exp=1`、`EVT irqoff ... off_now=0`、`CURTASK cpu=0 swapper/0` → 说明当时 CPU0 idle 正常；**RDUMP 不是 stall 证据**。

#### R-UMH / R-UMH-PROPS / R-PROC
- `R-UMH: armed (start 5s, period 1s, max 300)`（3.113s）；`R-UMH: n=%d rc=%d`：gsort rm helper 计数；2t77 n=0..260（早期 rc=-2，gsort 出现后 rc=0；n 每约 1s 增，打印在 n=0–4 及之后每 10 个；`R-UMH: n=120 rc=0` @131.110s；报告未逐值解释 rc）。**当前启用**（gsort_rm 默认 1）。
- `R-UMH-PROPS ...`、`R-PROC: ...`：由 state helper 的脚本 `echo ... > /dev/kmsg` 产生（`R-PROC` 是脚本内 tag；`R-UMH-PROPS` 也是）；**`state_helper=0` → 2t77 0 行**。不是 R-PTL/R-OE。
- 读法：`R-UMH: n=.. rc=-2` = 早期负错误码（gsort 未出现；报告未逐值解释）；`rc=0` 后表示 rm 成功；若 n 停住 → helper 卡（但 2t77 n 持续增长到 260）。

#### R-TASK / R-TASK-END
- `R-TASK: pid=%d comm=%s state=0x%x utime=%llu stime=%llu syscall=%d x0=%llx x1=%llx x2=%llx x3=%llx x8=%llx`；`R-TASK: pid=%d comm=%s fd=%lu path=%s`；`R-TASK: pid=... osarg ...`；`R-TASK-END: total %d tasks`；`R-TASK-END: pid=...`。
- 触发：`task_diag=1` 时 timeout/diag 的 task dump；`task_extra=1` 才做 d_path/access_process_vm；**当前 task_diag=0、task_extra=0 → 2t77 0 行**。
- 读法：若开启，看 D 态任务、syscall/x8、futex/等；`R-TASK-END: total` 是数量；2t77 未启用。

#### R-WDT — 30s 硬件看门狗
- `R-WDT: pre mode=0x%x len=0x%x rst=0x%x`；`R-WDT: armed %d s -> mode=0x%x len=0x%x`；`R-WDT: request_irq(465) -> %d`；`R-WDT: pre-timeout IRQ (bark) cpu=%d`；`R-WDT: bark dump done, panicking`；`R-WDT: pre-timeout bark`；`R-WDT: ioremap fail`。
- 2t77：`pre mode=0x34 len=0xf000 rst=0x0`、`armed 30 s -> mode=0x7d len=0xf000`、`request_irq(465) -> -22`（bark IRQ 注册失败，2t77 无 bark；WDT armed 30s）。**启用**（无开关）；`R-WDT` 由 timer 喂；若 dump 路径停喂/卡住，30s 后 HW WDT 复位（2t20 934s 是旧 system_heap RDUMP skip 后停喂的实例，不是当前 timer RDUMP 实测）。
- 读法：看 armed 30s；`request_irq -22` 是已知（无 bark）；bark 命中会先 dump 再 panic；没有 bark 不代表 WDT 没开。

#### R-DIAG / R-DIAG 相关
- `R-DIAG` 是 timer 的过滤关键字/字符串（`===== R-DIAG %s uptime=%lus =====`）；`diag=0` → 2t77 无周期 diag。`R-DIAG` 不是独立高价值流；要看则 `diag=1`（未验证）。

#### R-KGLOG（不在当前）
- `r_kglog.ko` 在 ramdisk（R-KGLOG/R-KGLOG-BEGIN/END、R-GPU strings）但**不在 modules.load** → 2t77 0；历史 DUAL 轮次用于 45/75/120/180/240/270/288s 递归 kmsg dump（500 行/次，4MB buffer）。**不改当前开关**（要启用需把它加入 load 或手动 insmod；未做）。

### 3.7 其它模块（present；多为 probe/异常点）

| tag | 来源 / 模块 | 触发 / 限流 | 2t77 | 读法 / 示例 |
|---|---|---|---|---|
| **R-CHG1** | `ares_battery_psy.ko`、`mt6360-core.ko`、`ares_primary_chg.ko`（+ `twrp_insmod.sh` 的 `R-DISP2-INMOD: R-CHG1:` 段） | boot/probe、batt update（`pr_info`，dmesg only）、script 的充电栈检查 | 63 行 | 驱动：`battery power_supply registered`、`batt update: online=%d status=%d soc=%d vbat=%d ibat=%d temp=%d`、`primary_chg already registered/stub`、`dummy busy; reuse`；脚本：`early: status=.. cap=..`/`after charger stack: psy=[...]`/`core:`/`irq:`/`tc:`；看充电栈是否探测/健康 |
| **R-BL** | `leds-mtk.ko`、`leds-mtk-disp.ko` | 背光设置（early/set） | 35 行 | `R-BL: early=%d max=%d (repeat %d x %d ms)`、`R-BL: set comm=%s b=%d`、`R-BL: hw set comm=%s b=%d flag=0x%x`；2t77 `early=1500 max=2047 repeat 36×5000ms`，`b=1500` 后正常 |
| **R-SH1d** | `scp.ko` | SCP probe；`R-SH1`/`R-SH2` 是 SCP 自载固件系列 | 2 行（`R-SH1d`） | `R-SH1d: scp_init enter`、`R-SH1d: scp node available (normal path)`；`R-SH2` 0（未自载；SCP 固件未加载）；`R-SH1f` 是脚本 uiwatchdog，**不是 SCP** |
| **R-GPU** | `mali_kbase_mt6893.ko`（WA blob 缺失/不支持）、`mtk_gpufreq_mt6893.ko`（tolerated abort） | GPU probe/WA/abort；无预算 | 0 | 2t77 0 行（无 WA 缺失/无 gpufreq abort）；不是当前 stall 线索 |
| **R-ADB** | `mtu3.ko` | UDC parent rename | 1 行 | `R-ADB: udc parent rename -> 0 name=musb-hdrc`；只在 boot |
| **R-DISP1 / R-DISP2** | `clk-mt6893-pg.ko` | probe：iomap_mm / dummy register | R-DISP1 **1**（3.860s `ret=-1`）；R-DISP2 0 | `R-DISP1 iomap_mm ret=-1 (mmsys/mdpsys bases are set, other subsystems skipped)`：2t77 显示正常；文案含义是其它子系统跳过；报告未单独解释 ret=-1（见 §7.2）；`R-DISP2 dummy %s register failed: %ld` 看 dummy 注册失败；看 clk-pg probe |
| **R-DISP3** | `clk-mt6893-mm.ko` | probe | 2t77 **1**（3.872s，57 gates） | `R-DISP3 registered 57 mmsys gates at legacy (4.14 DT) ids` |
| **R-DISP5** | `aee_hangdet.ko` | stub 加载 | 2t77 **1**（4.115s） | `R-DISP5 no-op stub loaded (original crashy module skipped)`；stub 正常 |
| **R-DISP16 / R-DISP17** | `focaltech_touch.ko` | touch probe / LDO 电源前后 | R-DISP16 **1**（5.414s）；R-DISP17 **10**（5.615–5.617s） | `R-DISP16: pinmux raw done: mode0=00001111 mode20=00000010 ...`；`R-DISP17`: `MT6360 LDO bank found on i2c bus 5` + 4 组 before/after（LDO1/VMC、LDO2/VTP、LDO3/VFP、LDO5/VMCH；8 行）+ `touch i2c avdd gpio27 high`（共 10 行）→ 看触摸供电 |
| **R-CAM1** | `clk-mt6893-cam_m/ra/rb/rc.ko` + `twrp_insmod.sh` | camera clk probe / TWRP extras | 2t77 Android 0（TWRP 脚本） | 模块 strings `R-CAM1`；脚本 `R-CAM1: start` / `camera-isp:` / `drv:`（见 §4） |
| R-ADB（timer 内） | `r_android_timer.ko` 内裸串 | 过滤/关键字（非打印格式） | 0 | 不是一条独立日志；忽略 |

> 2t77 中 `R-ADB` 唯一命中来自 mtu3；`R-DISP1/3/5/16/17` 的实测行数见上表；`R-GPU/R-CAM1` 为 0（未触发；CAM 由 TWRP `twrp_insmod.sh` extras 加载，Android 不跑）。


---

## 4. ramdisk / 用户态脚本打点（TWRP 分支 / 手动）

> 这些脚本在 **TWRP 分支**由 `/system/bin/sh` 或 init 服务执行；**Android 正常启动不跑**。2t77 的 `work\2t77_r1/r2` 是 Android 日志，故本组均为 0 行；2t77 的 TWRP 分支未复测（2t74 是最后一次 TWRP WiFi；2t73b 是 TWRP 解密）。脚本内容为 **2t77 ramdisk 实读**。

### 4.1 `twrp_insmod.sh` — `R-DISP2-INMOD`（总前缀）

- `log() { echo "<6>R-DISP2-INMOD: $*" > /dev/kmsg; }`；**所有**脚本日志都带此前缀（包括 R-CHG1/R270-AUDIO/R-CAM1/SHUB 等子标签）。`<6>` = info → 只有 dmesg（loglevel=4 不进 console）；TWRP 拉 `dmesg`/`/cache/r.log` 可见。
- 阶段 / 关键消息（实读；按脚本顺序）：
  - `R-DISP2-INMOD: FINAL3 start: fast boot (O1/O2/O4/O7) uptime=...`
  - `R-DISP2-INMOD: insmod <module> rc=<rc> <out>`（每个模块）
  - `KM1 tee nodes after <n>ms: [...]`、`KM2 stage1: boottype=... rpmb=... mcstub=...`、`stage1 done: by-name=...`
  - `i2cclk: ...`（写 clk_prepare_enable 并回读）
  - `FINAL3: display ready: dri=[...]`、`FINAL3: input ready: input=[...]`
  - `R-CHG1: charger stack start/ early/ dyndbg/ after charger stack/ health/ health restart/ core/ irq/ after late_sync/ tc/ final ...`（见 §3.7 与 §4.1）
  - `FINAL3: fast section done: udc=... usbprop=...`
  - `SHUB: start 4 extras` / `SHUB: extras done`
  - `R270-AUDIO: start 14 extras` / `extras done` / `diag: cards=[...]` / `asoc=[...]` / `deferred=[...]` / `afe=[...]`
  - `R-CAM1: start` / `camera-isp:` / `drv:`；`R-CAM2: start 5 extras` / `extras done`
  - `R-SH1e: insmod all done -> twrp.insmod.done=1 uptime=...`
  - `FINAL1: input/kpd/fp/cam/i2cdev/spi/input_devs`、`KM1 final: km=...`、`deferred:`、`R-CHG1: final ...`、`done`
- 读法：`insmod <m> rc!=0` 直接看该 ko；`twrp.insmod.done` 是 Android/TWRP 脚本阶段完成的标志；`KM1/KM2/KM4` 是 keymaster/gatekeeper/tee-supplicant 的启动包装；`R-SH1e` 的“insmod all done”只在 TWRP 分支。
- 限流：无；但 `log` 只在 TWRP；`<6>` 不刷 console（dmesg 有）。

### 4.2 KM / tee / gatekeeper / waitdrm / retry

| 脚本（2t77 ramdisk） | 输出（前缀均为 `R-DISP2-INMOD:`，除非另注） | 含义 / 读法 |
|---|---|---|
| `twrp_km_retry.sh` | `KM-RETRY: decrypt failed -> retry $n/$MAX (store=$STORE), reboot recovery`；`KM-RETRY: decrypt failed, retry limit $MAX reached (store=$STORE) -> giving up`；`KM-RETRY: decrypt success -> retry counter reset`；`KM-RETRY: poll timeout (no decrypt result seen)` | TWRP 解密失败重试（cap 3）；看 `retry n/3`、`success`、`giving up` |
| `twrp_waitdrm_recovery.sh` | `RECOVERY wait: TIMEOUT after $((i*50))ms card0=... event0=... kmstarted=... gkstarted=...`；`RECOVERY wait: after $((i*50))ms card0=ok event0=ok kmstarted=1 gkstarted=1 km=... gk=... supp=... -> exec recovery`；`KM-GUARD: hal startup seen=yes wait=${w}00ms; extra sleep 2.5s`；`R-DUAL GUARD: BCB contains wipe args -> clearing BCB before exec recovery` | TWRP 启动前等 card0/touch/KM/GK/supp；`RECOVERY wait TIMEOUT` → 60s 内没就绪、不盲起；`KM-GUARD` 看 HAL 是否启动；`R-DUAL GUARD` 清 BCB wipe args |
| `twrp_km_start.sh` / `twrp_gk_start.sh` | `KM2 km wrapper: tee0ok rpmb0ok boot_type=... after ...ms; insmod.done=...`；`KM4 gk wrapper: ...` | 等 tee0/rpmb0/boot_type；`KM2`=keymaster, `KM4`=gatekeeper |
| `twrp_teesup_start.sh` | `KM2 teesup wrapper: /dev/tee0 ready after ...ms; waiting rpmb0+boot_type`；`KM1 teesup wrapper: /dev/tee0 NEVER appeared (...ms) - not starting`；`KM2 teesup wrapper: rpmb0=yes/NO boot_type=... after ...ms` | tee-supplicant 启动条件；看 tee0/rpmb0/boot_type |
| `twrp_insmod.sh` | `R-SH1e: insmod all done -> twrp.insmod.done=1 uptime=...`；`KM1 final: km=...`；`KM1 tee nodes after ...` | R-SH1e 时间变体（timing；注释名，实际日志仍 `R-DISP2-INMOD:`） |
| `twrp_uipanic.sh` | 见 §4.3 | |

- **注意**：当前 ramdisk **没有** `R-KM2:`、`R-KM:`、`R-TWRP:` 前缀；2t44 候选的 `R-KM2: persist mounted=...` 未进入 2t77（脚本全文无 `persist`/`R-KM`）。当前 grep 用 `R-DISP2-INMOD:.*(KM|RECOVERY|R-DUAL)`。

### 4.3 `twrp_uipanic.sh` — `R-SH1f` uiwatchdog（60s TWRP UI 兜底）

- init.rc：`service twrp_uipanic ...` → `start twrp_uipanic`（2t77 实读）。
- 逻辑：每 1s 查 `/tmp/recovery.log` 是否出现 `I:Set page: '(decrypt_pin|main|main2|trydecrypt|decrypt)'`；出现 → `setprop twrp.ui.loaded 1` + 取消 60s；60s 未出现 → `sysrq-c`（+12s `sysrq-b` 兜底）。
- 输出（`R-DISP2-INMOD: R-SH1f: ...`）：
```
R-SH1f: uiwatchdog start (60s TWRP-UI timer; cancels on first Set page)
R-SH1f: uiwatchdog: TWRP UI loaded after ${i}s -> 60s timer CANCELLED
R-SH1f: uiwatchdog: TWRP UI NOT loaded after ${i}s -> sysrq-c (+12s sysrq-b fallback)
```
- 与 **R-SH1d**（SCP）无关；与旧 `twrp_panic` 220s 定时器独立（脚本注释：legacy 220s twrp_panic timer）。

### 4.4 `twrp_rlog.sh` / `R-DISP2` / `RLOG`

- init.rc：`service twrp_rlog ...` → `start twrp_rlog`；**启用**（TWRP）。
- `log()` 输出 `RLOG: ...` 到 `/dev/kmsg`：`RLOG: service up (dmesg -w pid=... -> ...)`、`RLOG: rescue block node present: ...`、`RLOG: rlog target ready: ...`、`RLOG: appended N bytes from ... to .../r.log (now ... bytes)`、`RLOG: WARN: disp.log not creatable (inode?) - r.log only`、`RLOG: FATAL: cannot mount rescue / /cache; r.log unavailable this round`。
- 文件标记：`# ===== BOOT ... (R-DISP2 append-mode) =====` 追加到 `r.log`；`disp.log` 也有 `(R-DISP2)` 标记。`R-DISP2` 不是 kmsg 前缀，是 rlog 文件标记/脚本名；grep 文件时用 `R-DISP2|RLOG`。
- 用途：TWRP 黑屏/卡死时 `r.log`（append，0.3s 复制 kmsg；脚本依次尝试 `/mnt/rlog`、`/cache`，以 `RLOG: rlog target ready` 为准）保留上一次/本次 log；Android 不跑。

### 4.5 `load_wifi.sh` — `R-WIFI2T71`（手动 staged，不自动）

- 位置：`lib/modules/wifi_staged/load_wifi.sh`；`log()` 同时写 `/dev/kmsg` 和 stdout，前缀 **`R-WIFI2T71:`**。
- 运行条件：**TWRP root（`id -u`=0）**；Android user adb 无 root → 脚本会 `need root ... aborting`；不随 boot 加载（避免 `modules.load` 的 libmodprobe fatal → bootloader）。
- 流程：`PREREQ already loaded/OK/FAIL mt6397/mt635x-auxadc` → `firmware /vendor/firmware present: n/7`（或 `WARN: /vendor/firmware missing ...`；`staged fw copied to /vendor/firmware`）→ `staged loader START dir=... uid=0 uptime=...` → 逐个 `OK <module>` / `FAIL <module> insmod rc=<rc> — STOP (dependent modules NOT loaded)` → `ALL 23 MODULES LOADED OK` 或 `STOPPED on first failure; see dmesg tail ...` → `post: /dev/conninfra_dev=yes/no /dev/wmtWifi=yes/no wlan0=yes/no`。
- 2t74 实测（`work\2t74_wifi_twrp\load_output2.txt`）：先手工加载 `mt6397`/`mt635x-auxadc` 后 **23/23 成功**；2t77 当前 ramdisk 含同样的 23 ko + 7 fw（34 文件）；**2t77 未上机/未运行**（Android 无 WiFi）。`R-WIFI2T71` 0 行（Android 日志）。

### 4.6 `r_dump.sh`（旧用户态 RDUMP helper）— 当前未启用

- ramdisk 有 `system/bin/r_dump.sh`（输出 `RDUMP: skip, bc=...`、`RDUMP START waited=...`、`RDUMP === ...`、`RDUMP DONE`）；但 2t77 `init.rc` 的服务列表**没有**启动它 → **未启用**；2t77 Android 的 RDUMP 来自 timer；`RDUMP: skip, not android`（4.884s）来自 system_heap 旧 RDUMP，不是本脚本。历史 2cr/2df 的 `RDUMP: early bcb / task pid...` 是 system_heap 旧 RDUMP；当前由 timer RDUMP 取代（§3.6）。

### 4.7 `R-DUAL` / `R-DUAL GUARD`

- `prop.default` 中 `# R-DUAL: data-safety guards...` 是注释；`twrp_waitdrm_recovery.sh` 输出 `R-DUAL GUARD: BCB contains wipe args -> clearing BCB before exec recovery`（TWRP 防自动 wipe）；`twrp_insmod.sh` 的 TWRP 路径也有 R-DUAL 保护（脚本注释）。当前没有 `R-DUAL` 独立周期 tag；grep `R-DUAL`。

### 4.8 `R-TWRP` / `R-KM2` 等

- **未在当前 ramdisk 找到 `R-TWRP`、`R-KM2`、`R-KM:` 前缀**；2t44 的 `R-KM2: persist mounted=...` 未并入 2t77；`R-TWRP` 在 vmlinux/ramdisk scripts 中 0 命中（**未记录/不存在**）。TWRP 侧请用 `R-DISP2-INMOD` / `RLOG` / `R-SH1f` / `R-CHG1` / `R-WIFI2T71`。

---

## 5. 判读速查表 / 典型时间窗 / 常见组合

### 5.1 典型时间窗（2t77 实测 + 2t76a 样本；2t78 仅 RDUMP 推后）

| 时间（uptime） | 正常预期 / 触发 | 2t77 实测 |
|---|---|---|
| 0–5s | `R-LRU`（lru_cache_disable）、`R-CMA`/`R-CMA-POOL`/`R-CMA-SMALL`/`R-DMA32F`、`R-WDT` armed、`R-UMH` armed、`R-ANDROID3` armed、`RDUMP` armed、`system_heap RDUMP skip`、`R-DISP9`/`R-DISP11`、`R-DISP1/3/5/16/17`、`R-CHG1`、`R-BL` | R-LRU 0.145s 起；R-CMA 4.22–4.52s；R-DISP1 3.86；R-DISP3 3.87；R-DISP5 4.12；R-ANDROID3 3.11；R-WDT 3.11；R-UMH 3.11；RDUMP 3.11；system_heap RDUMP skip 4.884 |
| 5–15s | `R-SH1d`、`R-DISP16/17`、`R-BL` early、R-CHG1、R-CAM1(TWRP only)、R-ABI70（HWC 起） | R-SH1d 6.349；R-DISP16 5.414；R-DISP17 5.615；R-ABI70 caps 24.610 / session 25.251 |
| ~19s | `R-PC3G: banner 2t77 ...`（optee init） | 19.196s（first_comm=kworker/7:1） |
| 24–30s | `R-ABI70`、`R-CORE` 首次；R-ACHK 持续；`R-ALPHA71` 尚未开（<70s） | R-CORE 29.773（2 行）；R-ALPHA71 最早 139.0s |
| ≥70s | `R-ALPHA71` 开始采样（70s gate） | 139.0s 起 54 行；`legacy_applied=1` |
| ≥90s | `R-DRM2` 才允许 summary（仅 PRIME 失败）；PC3 gk/km gate 生效 | R-DRM2 0（无 PRIME 失败）；PC3 cat3=32（r2） |
| 75–80s | **UFS early panic 窗口**（若 UFS DL NAC/PA 触发 `R-UFSQ EARLY-PANIC2`；2t46 78.83；2t54/55 b2 79.0；2t56 b2 77.97） | 2t77 无 UFS 错（未触发） |
| 150s | `R-ANDROID3: TIMEOUT 150000 ms`（若未 boot complete；2t76a 实际 168.93s 因 arm 18.93s） | 2t77 **无 TIMEOUT 行**（原因未记录；boottimer armed 有） |
| ~165–180s | RCU stall（`rcu_cpu_stall_timeout=60`；2t76a 174.778s 报）→ R-PTL/R-OE dump → `Kernel panic - not syncing: RCU Stall` | 2t77 r1/r2 未 stall（r1 到 272s；r2 到 507s） |
| 500s | timer RDUMP（`r_dump_ms=500000`）→ R-OE/R-PTL dump → panic | armed 3.113s → **507.113s** fire（实际间隔 504s，比 500s 晚 ~4s；原因未记录）；2t78 预计 ~1807s（未刷） |
| 每 5s / 每 8s / 每 30s | `R-ANDROID3: killed MI_RIC...`（~5s）/ `R-OE HB`/`EVT hrt`（8s）/ `R-WDT` 30s 喂狗 | killed 52 行；R-OE HB 8；EVT hrt 8；R-WDT armed 30s |

### 5.2 常见组合（从现象直接 grep）

| 现象 | 先看 | 再确认 |
|---|---|---|
| RCU stall / 卡死 | `rcu: INFO: rcu_preempt detected stalls` → `R-PTL: ==== snapshot` → `R-OE: ==== begin`；`R-PTL: RCUMODE`、`WAITW`、`EXITK2`、`EVT irqoff off_now=1`、`CURTASK`；`R-OE` k14/k15/k17 | 不要只看 `age_j`；`off_now=0/-1` 不代表没关中断；`HOLD`/`WAITW` 非当前；看 `R-PC3G` k17 cat 与 k14→k15 未闭合；看 `dmesg` 是否被 drm.debug/R-ACHK 洪水冲掉 |
| boot 到 150s 仍没起来 | `R-ANDROID3: TIMEOUT`、`procs:`、`v18`/`v19`；`RDUMP` 是否到点 | v19 `system_server present` → 只 skip state/panic（不是失败）；`R-TASK` 需 `task_diag=1` |
| UFS early panic | `R-UFSQ: EVT#`、`EARLY-PANIC2`、`R-UFS-PA`；`gear`/`val` | `0x80008000`（bit15）不致命；`0x80000001` NAC 致命；`0x80000002` lane1；`readback=3` 正常；`R-UFS-PA` 只在 dmesg |
| optee supp / PC3 | `R-PC3G: banner`（参数）；`R-OE k17`（cat=1/2/3/4；phase 0→1→2→3）；`R-PTL: SUPPREQ/SUPEVT/FSRPC`、`WAITW` | `R-SUPPTO/D/EINTR` 当前 0；`R-FSRPC` pr_debug 不显示；用 k14/k15/k17 + `R-OE k6/k11` |
| display / CMDQ / 黑屏 | `R-ABI70` caps/session；`R-ALPHA71` legacy_applied；`R-ACHK`；`R-CORE`；`R-SGDBG`；`R-CMA`/`R-DMA32F`；`R-DSI66–69/69L`；`R-DRM2` | `R-ACHK` 2397 行是正常噪声；`R-CORE` active without enabled 在 2t77 出现但显示仍正常；`R-SGDBG nents=1` 正常；`R-DSI*` 只在 timeout 才出 |
| TWRP 黑屏/卡死 | `R-DISP2-INMOD`（最后一条 `insmod`）、`R-SH1f`（60s uiwatchdog）、`RLOG`、`KM-RETRY`、`RECOVERY wait`、`R-DUAL GUARD` | TWRP 分支才有；看 `twrp.insmod.done`、`twrp.ui.loaded`；`R-CMA-POOL` 在 TWRP 应 `r_cma_prealloc=0`；`R-WIFI2T71` 手动 |
| WiFi 不加载 | `wifi_staged` 文件 + `R-WIFI2T71`（手动） | Android 不会自动加载；TWRP root 执行 `load_wifi.sh`，先 `mt6397`/`mt635x-auxadc`；2t74 23/23 |
| keymaster/decrypt | TWRP `R-DISP2-INMOD: KM-RETRY/ KM-GUARD/ RECOVERY wait`；Android `R-PC3G` k17、`R-OE` k14/k15 | 当前无 `R-KM2`；`R-FSRPC` 静默；R-PC3 gate `r_pc3_gate=1 r_pc3_sec=90` |

### 5.3 常用 grep（PowerShell；按需换文件）

```powershell
# 2t77 r2 的 R-OE / R-PTL 全 dump（最常用）
Select-String -Path work\2t77_r2\console-ramoops-0.txt -Pattern 'R-OE: |R-PTL: ' | ForEach-Object Line
# 只看 R-OE 记录（k=...）；按 kind 统计
Select-String -Path work\2t77_r2\console-ramoops-0.txt -Pattern 'R-OE: c=' | ForEach-Object Line
(Select-String -Path work\2t77_r2\console-ramoops-0.txt -Pattern 'R-OE: c=.* k=17 ').Count
# R-OE k14/k15 并发、k17 cat 分布
Select-String -Path work\2t77_r2\console-ramoops-0.txt -Pattern 'R-OE: c=.* k=1[45] '
Select-String -Path work\2t77_r2\console-ramoops-0.txt -Pattern 'R-OE: c=.* k=17 '
# R-PTL 关键记录
Select-String -Path work\2t77_r2\console-ramoops-0.txt -Pattern 'R-PTL: (RCUMODE|EVT irqoff|WAITW|EXITK2|SUPPREQ|SUPEVT|FSRPC|DTASK |CURTASK|dump end)'
# RCU stall / RDUMP 时间点
Select-String -Path work\2t77_r1\dmesg_*.txt -Pattern 'rcu_preempt detected stalls|R-PTL: ==== snapshot|RDUMP:'
# PC3G / optee
Select-String -Path work\2t77_r1\dmesg_early.txt -Pattern 'R-PC3G:'
# UFS（2t77 无；历史文件用）
Select-String -Path work\*2t4[6-9]*\*.txt -Pattern 'R-UFSQ:|R-UFS-PA:|R-UFS-EarlyPanic2'
# DRM
Select-String -Path work\2t77_r1\dmesg_now.txt -Pattern 'R-ABI70|R-ALPHA71|R-ACHK|R-SGDBG|R-CORE|R-DSI6|R-DRM2'
# timer / boot
Select-String -Path work\2t77_r1\dmesg_early.txt -Pattern 'R-ANDROID3|RDUMP:|R-UMH|R-WDT'
Select-String -Path work\2t76a_rcu\console-ramoops-0.txt -Pattern 'R-ANDROID3: (TIMEOUT|procs|v18|v19)|R-PTL: ==== snapshot'
# 计数 / 时间窗
Select-String -Path work\2t77_r1\dmesg_*.txt -Pattern 'R-CMA|R-DMA32F|R-CHG1|R-BL|R-LRU' | Group-Object Pattern
# TWRP 日志（有 TWRP dump 时）
Select-String -Path work\2t74_wifi_twrp\*.txt -Pattern 'R-DISP2-INMOD|R-SH1f|RLOG|R-WIFI2T71|KM-RETRY|RECOVERY wait'
```

> 拉日志：Android `adb shell dmesg > work\dmesg_2tNN_rNN.txt`（需 root；2t77 user 无 root）；panic 后 TWRP `adb pull /sys/fs/pstore/console-ramoops-0 work\console_ramoops_2tNN_rNN.txt`、`dmesg-ramoops-0`。`console-ramoops` 只含 console 可见；`dmesg` 更全但受 4M ring + drm.debug 洪水影响。

---

## 6. 已退役 / 不在当前镜像的打点

| tag | 历史位置 / 状态 | 当前证据（2t77） |
|---|---|---|
| **R-BT**（all-CPU R-BT backtrace） | 2t50/2t51（all-CPU smp IPI）；2t50 因共享 `csd_lock` 被硬卡 CPU 卡住失败；2t57 起从源码树移除（`.bak_pre2t50` 恢复；`grep r_ptl_allstacks`=0） | vmlinux `R-BT`=0；模块 0；**已退役** |
| **R-RBT** | 未找到；疑 R-BT 误写 | vmlinux/模块/报告均 0；**未记录** |
| **R-SUPPW** | 2t41 的 optee 5s 超时诊断（`R-SUPPW/D/TO`，328 行）；2t48 起 quiet 版去掉 R-SUPPW | 当前 `optee.ko` 无 `R-SUPPW` 字符串；改为 `R-SUPPD`（慢 ≥1s）/`R-SUPPTO`/`R-SUPPEINTR`；2t77 0 行 |
| **R-MOD** | 2t62 的 `format_mod_supported` 放行补丁（`p17_rmod.py`）；不是输出行 | `mediatek-drm.ko` `R-MOD`=0；**无此打印** |
| **R-OVLDBG** | 2t43/2t45 的 OVL alpha 探针（v1/v2）；2t71 起换 R-ALPHA71 | `mediatek-drm.ko` `R-OVLDBG`=0；2t77 0 行 |
| **R-KGLOG / R-KGLOG-BEGIN / R-KGLOG-END** | `r_kglog.ko`（历史 DUAL 轮次 45/75/120/…s 递归 kmsg dump，4MB buffer） | `r_kglog.ko` 在 ramdisk 但**不在 modules.load** → 未加载；2t77 0；**要启用需手动 insmod/改 load（未做）** |
| **R-NOSKIP / v9 强制 state dump** | 2t13 旧 timer（`R-NOSKIP` 源；timeout 必 state dump+panic）；2t37 起 v19 skip | 当前 `r_android_timer.ko` 无 `R-NOSKIP`；已有 v18/v19；2t77 0 |
| **R-HUNG**（hung task panic） | 2dv 等早期实验；`kernel/hung_task.c` 已 revert；当前 timer v19 另有机制 | vmlinux 0；2t77 0 |
| **R-PTLH**（holder stack） | 2ei/2dq 等 heavy RPTL 的 holder stack/PTLH；当前 vmlinux 无 `R-PTLH`（holder stack 走 `R-PTL: holder stack`） | vmlinux 0；2t77 0 |
| **R-IRQOFF**（旧 2t 早期 tag） | 已改名为 `R-PTL: EVT irqoff/irqon/irqoff1`；当前无独立 `R-IRQOFF` | vmlinux 0；2t77 0 |
| **R-LRUTEST** | 2ei 等的 lru_lock 实验 tag | vmlinux 0；2t77 0 |
| **R-LRUACQ** | 2el/2em 的 lru_lock acq 记录；当前改为 `R-PTL: EVT lru_acq/lru_clr`、`LRUHOLD/LRUVAL` | vmlinux 0；2t77 0；当前有 `lru_hist/LRUVAL` |
| **R-PTEHOLD** | 2et 的 pte hold 诊断；当前 `HOLD`/`WAIT` | vmlinux 0；2t77 0 |
| **R-EVT2** | 早期 EVT2（2dv/2dz）；当前是 `R-PTL: EVT exp/lru_*` + RCUMODE | vmlinux 0；2t77 0 |
| **R-TWRP** | 未找到；ramdisk scripts 0 命中 | 0；TWRP 用 `R-DISP2-INMOD`/`RLOG`/`R-SH1f` |
| **R-KM2 / R-KM:** | 2t44 候选（persist/KM guard v2）的 `R-KM2: persist mounted=...`；当前脚本无 | 当前脚本 0 命中；改用 `R-DISP2-INMOD: KM-*`；未记录是否曾实测 |
| **R-DMA32**（无 F） | 不是独立 tag；`R-DMA32F` 的子串 | 2t77 只有 `R-DMA32F` |
| **R-WAIT**（无 W） | 旧 2q2 的「WAITW」/「WAIT」；当前 `WAIT`（pte）与 `WAITW`（completion）均在 | 不是退役；见 §2.2 |
| **R-FSRPC** | **不是退役**：`optee.ko` 仍有；2t36 起 `pr_debug` 静默 | 2t77 strings 有；0 行；见 §3.3 |
| **R-SUPPTO/D/EINTR** | 当前有；2t77 未触发（非退役） | 见 §3.3 |
| R-ADB（timer 内裸串） | `r_android_timer.ko` 过滤/关键字表；不是输出流 | 2t77 唯一 R-ADB 来自 mtu3；不要当 timer tag |
| vendor 驱动自带 `R-*` | `zsmalloc`（R-NG）、`wlan_drv_gen4m_6893`（R-DCM/R-INT/R-Q_CNT/R-REQUEST）、`wmt_chrdev_wifi_connac2`（R-BUF）等 | 与本文调试线无关；未纳入（**未记录**） |

---

## 7. 覆盖统计与未能确认项

### 7.1 覆盖统计

- **内核 vmlinux**：6 个 tag — `R-PTL`（**33 类记录**，§2.2）、`R-OE`（**18 种 kind** k0–k17，§2.3）、`R-SPIN`、`R-SPIN2`、`R-CORE`、`R-LRU`。
- **模块**：约 **50 个 tag** — DRM 13（ABI70, ALPHA71, ACHK, SGDBG, DSI66, DSI67, DSI68, DSI69, DSI69L, DRM2, DISP9, DISP11, TE）；optee 6（PC3G, FSRPC, SUPPD, SUPPTO, SUPPEINTR, SUPPEINTR-RECV）；UFS 3（UFSQ, UFS-PA, UFS-EarlyPanic2；另 R-UFSREQ/R-RPMBREQ 在 R-PTL）；system_heap 6（CMA, CMA-POOL, CMA-SMALL, CMA-OD, DMA32F, RDUMP）；timer 9（ANDROID3, RDUMP, UMH, UMH-PROPS, PROC, TASK, TASK-END, WDT, DIAG）；其它 13（CHG1, BL, SH1, SH2, GPU, ADB, DISP1, DISP2, DISP3, DISP5, DISP16, DISP17, CAM1）。
- **脚本**：约 **16 个前缀/子标签** — R-DISP2-INMOD, R-SH1e（日志）、R-SH1f, RLOG, R-DISP2, R-DUAL GUARD, R-DUAL, R-WIFI2T71, KM-RETRY, KM-GUARD, RECOVERY wait, R270-AUDIO, SHUB, FINAL3, FINAL1, R-CAM2。
- **合计**：**72 个 tag/前缀**（内核 6 + 模块 50 + 脚本 16）+ **33 类 R-PTL 记录** + **18 种 R-OE kind**；另列 20+ 个已退役/静默项（§6）。
- 2t77 实际命中的 tag（有计数）见附录 A；未命中但存在的（条件/关闭）已逐项标注。

### 7.2 未能确认 / 未记录（不编造）

1. **`R-TE`**：字符串在 `mediatek-drm.ko`（`target_fps/fps_level/...`），但报告/文档无触发条件、限流、字段明细；2t77 0 行 → 触发/限流**未记录**。
2. **`R-ABI70`**：caps/session「首次结果」的具体限流机制/是否每 boot 恰好一次，报告只写「首次结果记录」；2t77 仅 2 行；精确计数器**未记录**。
3. **`R-PC3G: engaged ...`**：2t77 日志窗口只有 banner；engaged 行（gatekeeper/keymaster/tgid-leader）未捕获到原文（k17 cat4=16 已证明 tgid 命中）；该行是否仅首次、是否因 ring/日志窗口丢失，**未记录**。
4. **`R-ANDROID3: TIMEOUT` 在 2t77 缺失**：2t77 boottimer armed=150000 有，r1 到 272s/r2 到 507s 都无 TIMEOUT；2t76a 在 168.93s 有。原因（boot_completed/v19 分支是否提前撤销 timer）**未记录**；不能据此说 timer 未 armed。
5. **`R-PTL` 的 `HOLD/WAIT` 源位置**：`HOLD` 语义/来源在 `REPORT.md` §9.5 有说明（`__pte_offset_map_lock`），`WAIT` 为对应等待；`DTHR` 的筛选条件/字段语义、`EVT lru_hold` 的实现细节未逐项记录。
6. **`R-PTL: FSRPC path`**：2t77 样本为乱码（`path=P�_��`）；不能把 path 当有效字符串；原因/可读条件未记录。
7. **`R-DISP1 iomap_mm ret=-1`**（2t77 1 行）：报告未单独解释；显示正常；**未记录**是否预期。
8. **`R-DRM2`、`R-DSI66–69/69L`、`R-UFSQ`、`R-SUPP*`、`R-FSRPC`、`R-GPU`、`R-CAM1`（Android）**：2t77 未触发/未加载；字段含义来自 strings + 历史报告（2t46/2t62–69 等），未在 2t77 重新验证。
9. **2t77 TWRP 分支**：当前 `R-DISP2-INMOD/R-SH1f/RLOG/R-WIFI2T71` 来自脚本实读 + 2t74/2t73b 历史；**2t77 未跑 TWRP 复测**；2t77 Android 日志自然 0 行。
10. **`R-WIFI2T71`**：2t74 报 23/23 成功（先手工 mt6397/mt635x-auxadc）；2t77 仅确认 ramdisk 内 34 个 staged 文件；**2t77 未实际运行**。
11. **`R-KGLOG`**：`r_kglog.ko` 在 ramdisk 但未加载；历史行为见旧报告；当前**未启用**。
12. **vendor 驱动自带 R-* 字符串**：未逐一纳入（`zsmalloc R-NG`、`wlan R-DCM/R-INT/R-Q_CNT/R-REQUEST`、`wmt R-BUF` 等）；非本调试线，未记录。
13. **`R-PTL` 某些 ring 的精确容量**：2t77 dump 的行数（SUPPREQ 16、SUPEVT 48、FSRPC 8、DTASK 19、WAITW 8、RPMBREQ 16、EVT hrt 8、EVT irqoff 8、LRUVAL 64、EVT lru_hist 64 等）已实测；源码里是否还有未触发的槽位/上限，未逐一核对 → 以 2t77 count 为准。
14. **2t78**：未刷；仅 `r_dump_ms=1800000` 与 2t77 不同；RDUMP 预期 ~1807s，其余打点预期相同；**未验证**。

---

## 附录 A：2t77 实测 tag 计数（`work\2t77_r1\*` + `work\2t77_r2\*`）

> 说明：合计包含 r1 的多个 dmesg 快照（early/140/now/272）与 r2 的 console-ramoops；同一行可能被多个快照重复计入，故只用于「是否命中/量级」。**按整行去重后**：`R-ACHK` 2149、`R-ANDROID3: killed` 51（总数 53）、`R-SGDBG` 187、`R-CHG1` 61，其余与 raw 相同；`R-PTL`/`R-OE` 主要来自 r2 的 507.113s dump。

| tag | 2t77 合计 | 备注 / 出处 |
|---|---:|---|
| `R-PTL` | 342 | r2 dump：RCUMODE 1、CURTASK 1、DTASK 19、DTASK3 1、DTHR 3、EVT exp 9、EVT hrt 8、EVT irqoff 8、irqoff1 8、EVT irqon 8、EVT lru_clr 8、EVT lru_count 1、EVT lru_disable 9、EVT lru_hist 64、EVT pc 8、EXITK 8、EXITK2 8、FSRPC 8、LRUVAL 64、RPMBREQ 16、SLUBW 8、SUPEVT 48、SUPPREQ 16、WAITW 8、dump end 1 |
| `R-OE` | 267 | begin 1 + HB 8 + c 256 + dump end 1 + battery ready 1（r2 n=256；k17 cat4=16/cat3=32） |
| `R-LRU` | 110 | 0.145s 起；`__alloc_contig_migrate_range` 等 |
| `R-CORE` | 2 | 29.773s，composer |
| `R-ACHK` | 2397 | 全部 `enter allow_modeset=1`（无失败行） |
| `R-SGDBG` | 188 | `nents=1` / `size=10,608,640` 等 |
| `R-ABI70` | 2 | caps 24.610s；session 25.251s |
| `R-ALPHA71` | 54 | 27 entries；139.0s 起 |
| `R-DISP9` | 136 | 5.15s 起 probe/bind；`R-DISP11` 2 |
| `R-PC3G` | 1 | banner 19.196s；engaged 未捕获 |
| `R-UFS-PA` | 6 | 3.631–3.808s |
| `R-UFSQ` / `R-UFS-EarlyPanic2` | 0 | 2t77 无 UFS 错 |
| `R-CMA`（含子 tag） | 107 | R-CMA-POOL 68、R-CMA-SMALL 25、R-CMA-OD 5、`R-CMA:` 9 |
| `R-DMA32F` | 1 | 4.222s |
| `R-ANDROID3` | 54 | killed 52 raw（去重 51）；armed 1；gsort 1；**无 TIMEOUT** |
| `RDUMP` | 10 | 3.11s armed；507.113 hrtimer fired；507.122 dump complete/panic；4.884 system_heap skip |
| `R-UMH` | 17 | armed + n=0..260（rc=-2→0） |
| `R-WDT` | 3 | pre/armed/request_irq -22 |
| `R-CHG1` | 63 | 驱动 + 脚本（脚本只在 TWRP；2t77 Android 为驱动） |
| `R-BL` | 35 | leds early/set/hw |
| `R-SH1d` | 2 | 6.349/6.352s；`R-SH2` 0 |
| `R-ADB` | 1 | mtu3 4.001s |
| `R-DISP1` | 1 | 3.860s `iomap_mm ret=-1` |
| `R-DISP3` | 1 | 3.872s 57 gates |
| `R-DISP5` | 1 | 4.115s stub |
| `R-DISP16` / `R-DISP17` | 1 / 10 | 5.414–5.617s |
| `R-TASK/R-TASK-END/R-PROC/R-UMH-PROPS/R-DIAG/R-TE/R-GPU/R-CAM1` | 0 | 开关关闭 / 未触发 / TWRP only |
| `R-SPIN` / `R-SPIN2` | 0 | 未触发 |
| `R-BT` / `R-OVLDBG` / `R-MOD` / `R-KGLOG` / `R-SUPPW` / `R-NOSKIP` / `R-HUNG` / `R-PTLH` / `R-IRQOFF` / `R-LRUTEST` / `R-LRUACQ` / `R-PTEHOLD` / `R-EVT2` | 0 | 不在当前/未加载（§6） |

**2t77 r2 R-OE 关键数**：`HB` 8 行（cpu0 `cnt=63 recs=32 idx=3740 wrap=3708`）；`n=256`；k17 `cat4=16 cat3=32`；k15 示例 `a=0xffff0004`、k16 `c=0xe0007`、k14 `a=0x32000003 c=0xe0003`（keymaster pid=3247）。

---

## 附录 B：来源索引（供复核）

- 镜像/ramdisk：`k15\boot_gki66_DUAL2t77relax5s60twrp.img`（`4b52dfed…`）、`k15\boot_gki66_DUAL2t78relax5s60twrp.img`（`e3cbda4b…`）、`work\twrp_ramdisk_2t77.zst`、`k15\Image-gki66-2T57-NoTTY0.gz`（`c587c746…`）。
- 2t77 日志：`work\2t77_r1\dmesg_early.txt` / `dmesg_140.txt` / `dmesg_now.txt` / `dmesg_272.txt`；`work\2t77_r2\console-ramoops-0.txt` / `dmesg-ramoops-0.txt`；`work\2t76a_rcu\console-ramoops-0.txt`（TIMEOUT/R-PTL/R-OE 样本）。
- 2t77 产物/构建：`work\optee_diag\2T77_BUILD.md`、`2T77_PC3_TGID_CANDIDATE.md`、`2T76A_RCU_ANALYSIS.md`、`2T74_TWRP_WIFI.md`、`2T73_TWRP_FINDING.md`、`2T57_BUILD.md`（R-OE 原始设计）、`2T63_BUILD.md`（system_heap RDUMP=0）、`2T66/67/68/69_BUILD.md`（R-DSI66–69）、`2T70_BUILD.md`、`2T71_BUILD.md`。
- DRM 构建：`work\disp_port\drm_2t70\BUILD.md`、`drm_2t71\BUILD.md`、`drm_2t76\BUILD.md`；`work\disp_port\REPORT.md` §72.161–72.220（2t14–2t56）；§72.139–72.150（R-PTL 各记录）。
- UFS：`work\ufs\REPORT.md` §9.5（age 语义）、§10.5（WAITW/EXITK/DTASK 语义）、§11.10–11.46（R-UFSQ/PA、R-BT、R-PTL 记录、RPMBREQ 等）。
- optee：`work\ufs\REPORT.md` §11.43–11.46（SUPP*、EINTR）；`work\optee_diag\2T77*`、`2T76A*`。
- 其它：`work\keymaster\REPORT*.md`、`work\android\DUAL_MODE_REPORT.md`（R-ANDROID3/UMH/R-TASK 历史）、`work\gpu\REPORT.md`（R-GPU/R-OVLDBG）、`work\audio\*.md`（R270-AUDIO/R-CHG1 历史）、`work\wifi\2T71_WIFI_INTEGRATION.md`、`work\twrp_ramdisk_2t77.zst` 脚本实读。
- 相关手册：`driver_adapt.md`（§11/§12 patch 清单、§21 已知问题）、`ITERATION_HISTORY.md`（§0/§1/§2/§5、附录 A/B/C）。

---

*本手册只覆盖「调试/诊断打点」；修复细节/轮次历史见 `ITERATION_HISTORY.md` 与 `driver_adapt.md`。若字段/触发与后续镜像不符，以新镜像的 strings + 实跑日志为准。*
