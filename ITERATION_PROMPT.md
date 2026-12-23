# 迭代流程提示词（ITERATION_PROMPT）

> **每次迭代必须读取本文件。**
> 上下文压缩 / 会话恢复后，压缩摘要中必须保留「每次迭代必须读取本文件」这句话，并重读本文件。
>
> 本文件**只规定流程与卡点**（怎么走、什么时候停、怎么验收），**不混入变更历史**。
> 变更历史 / 当前状态 / 某轮改了什么 → 看 **ITERATION_HISTORY.md**（需要时调取）。
> 具体技术细节看各轮的 `k15/patch_rNNN.py`、`k15/build_rNNN.py` 与 `work/pstore_rNNN_console.txt`。
> **环境 / 命令速查已移到 `ITERATION_COMMANDS.md`**（本文件只留流程与卡点）。

---

## 0. ★ 最高优先级：无需 prompter 授权，自动开下一轮 ★

- **每一轮结束（记完 ITERATION_HISTORY.md）就立刻自动开始下一轮** —— 重读本文件 → 定方向 → 构建 → 刷机 → 拉日志 → 再下一轮。**不要停下来等 prompter/用户说「继续」**，也不要问「要不要开下一轮」；方向明确就直接做。
- **无需向 prompter 申请任何授权**：构建、刷 `boot_a`、拉日志等，按本文件流程直接执行。
- **只有这两种情况才停**：① 需要用户看屏幕现象或按物理键确认（第 15/16 条）；② 手机不可用 / 状态异常（卡死、adb 与 fastboot 都不通）。
- 每一轮（包括自动续上的下一轮）开始都必须重读本文件（硬卡点第 1 条）。

---

## 1. 硬卡点（不得违反）

1. **每次迭代必须读取本文件**（每轮开始、上下文压缩或会话恢复之后）。
2. **先核对阶段**：动手前先判断「现在处在迭代流程的哪一步」（见第 3 节阶段机），从当前阶段往后续走，不跳步、不重复已完成阶段。
3. **每轮内核必须在内核加载初期写入 `[Rxxx-boot]` 打点**（`init/main.c` 最早处，`pr_emerg("[Rxxx-boot] tag\n")`；xxx=本地迭代版本号）——用来确认本次内核**真的刷入**。这是每轮唯一的必加打点。
4. **构建后必须先评审、再刷机**（四查全过才允许刷）：
   - ① 本版 `[Rxxx-boot]` 打点在 Image 里（strings 计数 = 1）；
   - ② 本轮新增的功能/字符串在 Image 里（=1）；
   - ③ 上一轮已用过、本轮不再需要的打点/功能已删除（=0）；
   - ④ 旧版本 boot tag 已清除（旧 tag 计数 = 0）。
5. **WDT 处理**：默认**不要禁用 WDT**（禁用后卡住就永远卡住、日志丢失）。但若同时有 **panic 计时器**兜底（见第 18 条），可以**禁用 WDT**（R178/R179 已验证：禁 WDT + panic 计时器 → 成功拿到 boot #1 日志 → panic → fastboot）。否则就**延长超时**（如 `WDT_LENGTH` 30s→90s + `WDT_RST` reload）——注意实测 LK 把 WDT 设成 dual 模式（`WDT_MODE=0x7d`，`DUAL_EN|IRQ_EN` 置位）→ 90s 会在 ~45s 就复位；要清 `DUAL_EN|IRQ_EN` 才是真 90s。
6. **日志三原则**：
   - **只有 warm reset 才会保留 console-ramoops**。避免 hard reset（例如禁用 WDT 后长按电源、掉电等）→ 日志会丢。**所以默认不要禁用 WDT（有 panic 计时器兜底时例外，见第 18 条）**。
   - 不能成功进入 Android/TWRP 用户态的迭代内核，**必须**落入「写日志 → 重启进 fastboot」链路（`machine_restart(NULL)` 时 `cmd==NULL → fb=1` → RTC_FAST_BOOT latch → LK → fastboot）。
   - 布打点前**先评估 256KB 环形缓冲**（`console-ramoops` 0x40000=262,144B）：打点太多/太长会把早期日志挤掉（曾因某轮 match 打点刷屏 3584 行把 256KB 环填满、真实日志被挤出）。**一轮布 5~20 个打点**（≥5 扩大一次排查范围，≤20 防刷屏）；打点要短。
7. **字符串替换用 Python 脚本，不要用 sed**（sed 的 `[Rxxx-boot]` 模式曾被当字符类，损坏过 `init/main.c`）。脚本放 `k15/patch_rNNN.py` / `k15/build_rNNN.py`；锚点要唯一，改完 `grep -n` 复核。
8. **增量构建**：`source build/full_env.sh; cd "$ROOT/kernel-6.6"; make -j$(nproc) $MAKE_ARGS PAHOLE_FLAGS=--btf_gen_floats Image Image.gz`（约 15~20s）；**必须 `-j` 多线程**；不要反复全量重编。改配置（defconfig/.config）的轮次先 `make $MAKE_ARGS olddefconfig`，重编约 3~5 分钟。
9. **刷机前先查状态**：`adb devices` / `fastboot devices` 确认手机在哪；在 TWRP 就 `adb reboot bootloader` 进 fastboot；在 fastboot 才 `fastboot flash boot_a ...`。
10. **重启命令按 ramdisk 类型选**：调 **Android ramdisk → `fastboot reboot`**；调 **TWRP ramdisk → `fastboot reboot recovery`**。
    - `fastboot reboot recovery` 不选分区（本机无独立 recovery 分区），只是让 LK 不带 `androidboot.force_normal_boot=1` 从而走 recovery 路径；两种 reboot 都是 boot_a 的同一份 ramdisk。
    - **R213 起：6.6 TWRP 驱动已就位（UFS + vkms 显示 + tphy/mtu3 USB → adb）→ 迭代默认「不再刷 4.14 TWRP」**：直接 `fastboot flash boot_a <6.6 镜像> → fastboot reboot recovery → 等 adb → 拉日志`。
    - **4.14 TWRP（`$W\twrp_3.7.1_12-0-ares-EronX.img`）只作为「6.6 TWRP USB ADB 出问题时的备份兜底链路」**（刷回 4.14 TWRP → `fastboot reboot recovery` → adb → pull pstore）。平时不用它，但镜像必须留好。
11. **重启后要等 5 秒冷静时间**再做 `fastboot devices` / `adb devices` 轮询（`Start-Sleep -Seconds 5`）；否则会拿到重启前的旧 fastboot 状态，误判成「立刻回 fastboot」（poll 0 陷阱，踩过）。
12. **不等 prompter 授权**：方向定了就直接构建并准备下一轮。
13. **多方向先做成功率最高的**；成功率低的下轮再做。分析任务可**并行派 subagent**（最多 3 个），必要时等结果再开下一轮。
14. **重大进展时备份源码**：服务器 `~/backup/src_Rxxx.tar.gz`（`tar czf ~/backup/src_Rxxx.tar.gz kernel-6.6 kernel/kernel_device_modules-6.6`）；留意服务器磁盘空间，不足就删最早一份备份。
15. **需要用户从手机屏幕确认的现象 → 直接向用户提问，不要硬猜**：例如「出现了几次 logo、黑屏多久、有没有出现 TWRP 界面/菜单、屏幕是否停在 fastboot 画面」等。靠日志推测或硬猜可能把判断引向错误方向，**要问用户**。
16. **尽量避免需要用户操作物理按键**：需要用户操作实体按键（长按电源强制重启、按键组合进 fastboot/recovery 等）时，**要向用户明确提出**（说明理由）；但本流程的 **panic→fastboot 链路**就是为了「不需要用户操作实体按键」而设计的（panic 自动重启进 fastboot + warm reset 保留日志）。需要物理按键往往意味着要进 BROM 救砖或强制重启（**会丢日志**）→ **应尽量避免**。
    - 手机在 TWRP 时优先用 `adb reboot bootloader` 进 fastboot（不用按键）；在 fastboot 里用 `fastboot reboot recovery` / `fastboot reboot`（不用按键）；只有 adb/fastboot 都不通、或手机卡死时才请用户帮忙（并向用户明确说明）。
17. **数据安全：绝不破坏 `/data` 中已有数据；随时保证可回滚到原状态**：
    - 迭代**只允许写 `boot_a`**（所有改动都落在 boot 镜像/ramdisk 内）。**绝不刷写、擦除、格式化 `super`、`userdata`、`metadata`、`misc`、`boot_b` 等任何其他分区**；不在 TWRP 里做 `format data` / `wipe` / `factory reset`；不写 `/data` 下的文件。
    - TWRP 里的 `adb pull`、读 pstore、读 `/tmp/recovery.log`、logcap、insmod 等都不要触碰 `/data`；能只读就只读。
    - **必须随时能回滚**：原厂 `boot.img`（`$W\ares_in_global_images_V14.0.5.0.TKJINXM_13.0\images\boot.img`）与 4.14 TWRP 镜像（`$W\twrp_3.7.1_12-0-ares-EronX.img`）必须保留好。任何一轮迭代之后，**刷回 stock boot_a 或 4.14 TWRP boot_a 后，手机都应能恢复原有状态**（原有数据完好、可正常启动）。
    - 刷机命令只允许 `fastboot flash boot_a <镜像>`；**不要 `fastboot flash` 其它分区、不要 `fastboot erase`、不要 `fastboot -w`**。
    - 回滚方式：`fastboot flash boot_a <原厂 boot.img 或 twrp_3.7.1_12-0-ares-EronX.img>` → stock 用 `fastboot reboot`、TWRP 用 `fastboot reboot recovery`。
    - 每次刷机前核对命令确实只写了 `boot_a`；若流程需要动 `boot_a` 以外的任何分区，**先停下来问用户**。
18. **保留 panic 计时器（R214 起延长为 ~220s ≈3.7min 兜底）**：ramdisk 里的 `twrp_panic` 服务（`on boot` 后 sleep 220 → `echo c > /proc/sysrq-trigger` → panic → 5s → `machine_restart(NULL)` → fb=1 → fastboot）。TWRP 用户态自 **R213 起已可用**（TWRP UI + adb root shell ✓），但**计时器仍保留、不再用 70s 而是延长到 3~7 分钟**（R214 起 sleep 220）作为兜底。
    - **单次 boot 不要超过 panic 计时**：需要更久就在快到点前 `adb reboot bootloader` 重启（或本轮临时改 sleep）。
    - **每次 `fastboot reboot recovery` 后同步起一个后台计时任务**（后台每 30s 打印 T+xx），以便随时知道还剩多少时间到 panic。
    - 配套：sleep 要晚于 TWRP 活动（TWRP ~30s 到 `main2`；R181 起 UI 已能起）且早于任何 WDT（WDT 已禁；禁 WDT 只在有 panic 计时器兜底时用，见第 5 条）。

---

## 2. 环境 / 命令速查

→ **已抽到单独文件 `ITERATION_COMMANDS.md`**（路径、构建/打包/刷机/拉日志命令、Image 评审、模块构建等都在那里）。

---

## 3. 每轮迭代标准流程（阶段机）

```
阶段 A  读本文件 → 判断当前阶段 → 看最新 pstore / 手机状态 / 上轮结论（ITERATION_HISTORY.md）
阶段 B  等/进 fastboot（手机在 TWRP：adb reboot bootloader；在 fastboot：就绪）
阶段 C  取上次/本轮日志 —— **R213 起默认走 6.6 TWRP + adb，不再刷 4.14 TWRP**：
        · 默认（6.6 TWRP 已能启动）：fastboot flash boot_a 新内核 → fastboot reboot recovery
          → 等 adb（~30s）→ 用 adb 拉：
              pstore（上次启动快照）: /sys/fs/pstore/console-ramoops-0（6.6 下现名 -0）
              r.log（R215 起）      : /mnt/rlog/r.log （或 /cache/r.log）｜ r.twrp.log
              实时 dmesg            : adb shell dmesg
        · 【兜底】仅当 6.6 TWRP 的 USB/adb 不可用：fastboot flash boot_a TWRP4.14 → fastboot reboot recovery
          → 等 adb → adb pull /sys/fs/pstore/console-ramoops-2 work/pstore_rNNN_console.txt
阶段 D  读日志 → 分析 → 定方向（可派 ≤3 个 subagent 并行分析；成功率最高者先做）
阶段 E  设计 R(N+1)：必加 [R(N+1)-boot]；按需加 5~20 个打点；评估 256KB 环；必要的代码改动
阶段 F  写 k15/patch_rNNN.py → scp → plink 执行 → 增量构建（-j）
阶段 G  构建后评审（四查，见第 1 节第 4 条）→ 拉 Image → repack → strings 核对
阶段 H  刷机：先 adb/fastboot 查状态 → fastboot flash boot_a → 选对 reboot 命令 → 等 5s → 观察
阶段 I  观察（adb 出现？fastboot 出现？）→ adb 拉日志（pstore / r.log / dmesg）→ 记入 ITERATION_HISTORY.md → 回到阶段 D
```

**阶段判断提示（先自检）**：

- 手机刚在 fastboot、boot_a 仍是上一轮的镜像 → 你在 **阶段 C**：默认直接 `fastboot flash boot_a <新内核> → fastboot reboot recovery → 等 adb`（6.6 TWRP）；**只有 6.6 TWRP 的 USB/adb 出问题才刷 4.14 TWRP 兜底**。
- 刚拉完 pstore 并读出 `[Rxxx-boot]` 新日志 → 你在 **阶段 D/E**。
- 刚写完 patch / 刚构建完 / 刚要评审 → 你在 **阶段 G/H**。
- 刚刷入并观察到结果（adb 起 / fastboot 回）→ 你在 **阶段 I/C**（adb 起来就直接 adb 拉日志）。
- 上下文被压缩或隔了很久 → 先 `adb devices`、`fastboot devices`、看 `work/` 下最新 pstore 文件与 `k15/` 最新 patch 号，再判断阶段。
- 如果出现**需要用户从屏幕确认**的现象、或手机状态异常（卡住、无 adb/fastboot）→ **直接向用户提问**（第 1 节第 15/16 条），不要硬猜。

---

## 4. 每轮收尾要记的东西（→ 追加到 ITERATION_HISTORY.md）

- 本轮版本号、内核改动（patch 脚本名）、打点列表、构建耗时、刷入镜像名。
- 观察结果：多久出现 fastboot / adb / 是否卡住 / 是否 WDT 重启。
- 新日志里的关键行（`[Rxxx-boot]`、新打点、错误）。
- 下一轮方向（按成功率排序）。
- 若有重大进展：备份 `~/backup/src_Rxxx.tar.gz`。
- 更新 ITERATION_HISTORY.md 的「当前状态」与「历史迭代摘要」表。

---

## 5. 每次刷机前的检查清单（逐条打勾）

- [ ] 本轮已读本文件（ITERATION_PROMPT.md）；需要时已看 ITERATION_HISTORY.md
- [ ] 已判断当前阶段（A~I），从当前阶段继续
- [ ] 本轮 `[Rxxx-boot]` 已在 Image 中（计数=1）
- [ ] 本轮新增功能/打点已在 Image 中（=1）
- [ ] 已删的旧打点/旧功能在 Image 中已清零（=0）
- [ ] 旧版本 boot tag 已清除（=0）
- [ ] 打点数 5~20，已评估 256KB 环不会溢出
- [ ] 增量构建完成（-j，耗时记录）
- [ ] 刷机前已确认手机状态（adb/fastboot）
- [ ] reboot 命令正确（Android→`fastboot reboot`；TWRP→`fastboot reboot recovery`）
- [ ] reboot 后已等 5 秒冷静时间才轮询
- [ ] 观察结果与日志已记录；需要时已备份源码（`~/backup/src_Rxxx.tar.gz`）
- [ ] 有屏幕现象要确认时已向用户提问（不硬猜）；需要用户按键时已明确提出
- [ ] **数据安全**：只刷 `boot_a`；未刷写/擦除其它分区（super/userdata/metadata/misc/boot_b 等）；未触碰 `/data` 里的数据
- [ ] **可回滚**：原厂 `boot.img` / 4.14 TWRP 镜像完好；刷回 stock boot_a 或 4.14 TWRP boot_a 能恢复原有状态
- [ ] **panic 计时器保留**（R214 起 sleep 220 ≈3.7min 兜底、不再 70s）：`twrp_panic` 服务在、sleep 晚于 TWRP 活动；单次 boot 未超过计时；`fastboot reboot recovery` 后已起后台计时任务

---

*本文件是迭代的「流程锚点」；每轮开始先读它，压缩上下文时必须保留「每次迭代必须读取本文件」。*
*历史 / 当前状态 → ITERATION_HISTORY.md。*
