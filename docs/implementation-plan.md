# rtl8189ftv-mac80211 实现计划

本文档规划 RTL8189FTV（RTL8188F SDIO）原生 `mac80211` 驱动的实现路线。背景、硬件参数、构建环境和硬性约束见 [README.md](../README.md) 与 [Agent.md](../Agent.md)。

当前状态：**M0–M9 全部完成并验证**（构建骨架、SDIO 寄存器/芯片识别、上电与固件下载、eFuse 与 MAC/BB/RF/信道、mac80211 注册、RX/扫描、TX/STA、AP 与硬件 CAM 加密、稳定性/性能与清理、AMPDU 与硬件 TX report、AP 吞吐修复）——后续剩余优化项为省电、LED/电源管理及更多客户端长稳。

---

## 1. 总体策略

- 从最小可验证闭环开始，按里程碑逐层推进：构建骨架 -> SDIO 读写 -> 固件下载 -> 硬件初始化 -> RX -> TX -> STA/AP。
- 只从 `../rtl8189ES_linux` 提取硬件寄存器表、上电序列、固件下载逻辑与 TX/RX 描述符位域，不移植其专有协议栈。
- 协议层全部交给 `mac80211`；驱动专注于总线、固件、MAC/BB/RF、密钥、收发和电源。
- 每个里程碑都必须在 Orange Pi Zero Plus 实板上验证，再进入下一阶段。
- 开发文档统一放在 `docs/` 下。

---

## 2. 阶段划分

### M0：构建骨架与模块框架（已完成）

**目标**：能够以秒级速度编译出 `.ko`，在开发板上完成 `insmod` / `rmmod`，且不影响现有系统。

**产出文件**

- `Makefile`、`Kbuild`
- `core/rtl8189ftv.h`：公共结构、常量与声明
- `core/rtl8189ftv_core.c`：模块初始化/退出骨架
- `transport/sdio/rtl8189ftv_sdio.c`、`transport/sdio/rtl8189ftv_sdio.h`：SDIO 驱动注册与 probe/remove 骨架

**任务**

1. 编写独立 `Makefile`，封装以下环境变量与 kbuild 参数，避免每次手敲长命令：
   - `OPENWRT=$HOME/projects/openwrt`
   - `KDIR=$OPENWRT/build_dir/target-aarch64_cortex-a53_musl/linux-sunxi_cortexa53/linux-6.12.122`
   - `STAGING=$OPENWRT/staging_dir/target-aarch64_cortex-a53_musl`
   - `TOOLCHAIN=$OPENWRT/staging_dir/toolchain-aarch64_cortex-a53_gcc-14.3.0_musl/bin`
   - `SYMVERS=$OPENWRT/build_dir/target-aarch64_cortex-a53_musl/linux-sunxi_cortexa53/symvers/mac80211.symvers`
2. 设置 `NOSTDINC_FLAGS`（包含 `mac80211-backport`、`mac80211` 与 `-include backport/backport.h`）和 `KBUILD_EXTRA_SYMBOLS=$SYMVERS`。
3. 实现 `make`、`make clean`，确认构建产物只生成在项目目录内。
4. 注册最简单的模块 init/exit，打印版本与驱动名称，不访问硬件。
5. 在板上验证加载/卸载与模块依赖。

**验收标准**

- 构建机执行 `make` 成功生成 `rtl8189ftv.ko`。
- `scp` 到 `root@192.168.1.1:/tmp/` 后，`insmod`、`rmmod` 成功。
- `dmesg` 出现预期的探针日志，无 oops/WARN，无未知符号错误。
- 确认模块 `vermagic` 与 6.12.122 一致。

**风险与备注**

- 若出现 `Unknown symbol ieee80211_alloc_hw`，检查 `KBUILD_EXTRA_SYMBOLS` 与 backports 头文件路径。
- 本阶段不要开始写协议逻辑或大量寄存器操作。
- OpenWrt Dropbear 通常没有 `sftp-server`，OpenSSH 9+ 上传需使用 `scp -O`。

**验证记录（2026-12-21）**

- 使用 `aarch64-openwrt-linux-musl-` 工具链与 `mac80211.symvers` 交叉编译成功，`vermagic=6.12.122 SMP mod_unload aarch64`。
- 上传到 `root@192.168.1.1:/tmp/rtl8189ftv.ko` 后，板上识别到 `/sys/bus/sdio/devices/mmc0:0001:1`（`0x024c:0xf179`）。
- 连续 5 次 `insmod` / `rmmod` 成功；`dmesg` 均显示 `rtl8189ftv: probe 024c:f179` 与 `rtl8189ftv: remove`，无 oops/WARN。

---

### M1：SDIO 枚举、寄存器读写与芯片识别（已完成）

**目标**：驱动成功绑定 `0x024c:0xF179`，能稳定读写芯片寄存器，并确认目标芯片为 8188F 系列。

板上设备实际枚举为 `/sys/bus/sdio/devices/mmc0:0001:1`（DT 节点 `mmc@1c10000/wifi@1`，即 `&mmc1` 下的 `wifi@1`）。

**产出文件**

- `transport/sdio/rtl8189ftv_sdio.c`：SDIO 驱动注册、probe/remove、地址转换、寄存器访问、IRQ 占位
- `core/rtl8189ftv.h`：设备结构体、SDIO 地址常量、寄存器常量

**任务**

1. 实现 `struct sdio_driver`，匹配 `SDIO_DEVICE(0x024c, 0xF179)`。
2. 在 `probe()` 中依次：
   - `sdio_claim_host(func)` / `sdio_release_host(func)`
   - `sdio_enable_func(func)`
   - `sdio_set_block_size(func, 512)`
   - 设置 `drvdata`
3. 实现伪地址转换函数，支持：
   - `0x1025` 本地寄存器（`SDIO_LOCAL_DEVICE_ID`）
   - `0x1026` WLAN 寄存器（`WLAN_IOREG_DEVICE_ID`）
   - `0x1031`–`0x1033` TX HIQ/MIQ/LOQ FIFO
   - `0x1034` RX0 FIFO
4. 封装 `read8/16/32`、`write8/16/32`、`readN/writeN`，统一处理 CMD52/CMD53、错误码与日志。
5. 参考厂商 `ReadAdapterInfo8188FS()` 读取芯片版本/ID 相关寄存器并打印。
6. `remove()` 中完整释放资源，保证重复加载/卸载不失败。

**验收标准**

- `insmod` 后 `dmesg` 显示 SDIO 设备探测成功及正确芯片信息。
- 连续 `rmmod`/`insmod` 5 次无资源泄漏或 probe 失败。
- 寄存器读写返回稳定值，不出现超时或 `0xffffffff`。
- 与厂商驱动相比，至少一组寄存器读回值一致。

**风险与备注**

- 必须确保厂商 `8189fs` 已卸载，否则 SDIO 设备会被旧驱动占用。
- 访问寄存器需持有 `sdio_claim_host()`（除非确认使用无锁上下文），并避免在原子上下文调用。
- 参考 SDIO 驱动结构：Linux `drivers/bluetooth/btmrvl_sdio.c`、SiliconLabs `linux-sdio-driver`。

**验证记录（2026-12-21）**

- 在 `probe()` 中完成 `sdio_enable_func()`、`sdio_set_block_size(512)`，在 `remove()` 中完成 `sdio_disable_func()`。
- 实现伪地址到 SDIO Device ID/offset 的转换，以及 `read8/16/32/n`、`write8/16/32/n` 封装；未上电阶段对 IOREG `< 0x100` 与本地访问使用 CMD52，同时保留上电后的 CMD53 路径。
- M1 阶段未上电时读取 `REG_SYS_CFG` 得到 `0x4415xxxx` 并解析为 `cut=A`；M2 按厂商流程改为先上电再识别，实测正确值为 `0x10441523`（`type=normal`、`cut=B`、`vendor=SMIC`、`rf=1T1R`），因此芯片识别必须在 `power_on` 之后进行。
- 连续 5 次 `insmod` / `rmmod` 成功，`dmesg` 无 oops/WARN，`checkpatch.pl` 通过。

---

### M2：上电序列与固件下载（已完成）

**目标**：完成芯片上电，成功下载 NIC 固件并确认 8051 MCU 启动就绪。

**产出文件**

- `firmware/rtl8189ftv_fw.c`：固件请求、头解析、下载、校验和轮询、MCU ready 检测
- `platform/rtl8189ftv_pwrseq.c`：上电序列解析（或并入 `platform/rtl8189ftv_mac.c`）

**任务**

1. 从 `../rtl8189ES_linux/hal/rtl8188f/Hal8188FPwrSeq.c` 提取 SDIO 上电序列，参考 `hal/HalPwrSeqCmd.c` 实现精简解析器。
2. 实现固件加载：
   - 使用 `request_firmware()` 加载 `rtlwifi/rtl8189ftv_fw.bin`（缺失回退 `rtlwifi/rtl8188fufw.bin`）；
   - 检查 32 字节固件头，签名判断 `(signature & 0xFFF0) == 0x88F0`，跳过头部；
   - 若文件不存在或版本不兼容，准备从厂商 `array_mp_8188f_fw_nic` 导出的备选固件方案。
3. 参考 `rtl8188f_FirmwareDownload()` 实现下载流程：
   - 检查/复位 8051（`REG_MCUFWDL`、`RAM_DL_SEL`）；
   - `_FWDownloadEnable(TRUE)`；
   - CMD53 IO 写入固件；
   - 轮询 `FWDL_ChkSum_rpt` 校验结果；
   - `_FWFreeToGo()` 等待 `MCUFWDL_RDY | WINTINI_RDY`；
   - 关闭下载模式。
4. 为每一步增加明确日志与超时时间，失败时打印阶段和关键寄存器值。
5. 测试上游固件与厂商固件（如需要）在实板上的差异。

**验收标准**

- `dmesg` 显示固件版本、下载成功和 `WINTINI_RDY` 就绪。
- 重启/重载驱动多次，下载流程稳定成功，无校验和错误。
- 若固件文件缺失，驱动返回清晰错误而不是崩溃。

**风险与备注**

- 原厂商内嵌固件为 v0x000e（20306 字节），上游 `rtl8188fufw.bin` 为 v0x0004（21020 字节）；2026-12-22 起默认使用 v5.15.6 导出的 `firmware/rtl8189ftv_fw.bin`（v15.2，20874 字节），缺失时回退 `rtl8188fufw.bin`。
- OpenWrt 默认未安装固件包，测试前需手动将 `firmware/rtl8189ftv_fw.bin` 放到板子 `/lib/firmware/rtlwifi/`。
- 固件下载依赖 SDIO CMD53 批量写，确认 block 边界与长度对齐处理正确。

**验证记录（2026-12-21）**

- 实现 `platform/rtl8189ftv_pwrseq.c`：移植 `card_enable_flow` / `card_disable_flow` 精简解析器，完成 `REG_CR` CMD52/CMD53 一致性检查与 `0x1b8` scratch 寄存器读写测试。
- 实现 `firmware/rtl8189ftv_fw.c`：`request_firmware("rtlwifi/rtl8189ftv_fw.bin")`（缺失回退 `rtl8188fufw.bin`）、固件头解析（32 字节，签名 `0x88f1`）、分页 4 KiB 写入、校验和轮询、`_FWFreeToGo()` 等待 `MCUFWDL_RDY | FWDL_ChkSum_rpt | WINTINI_RDY | RAM_DL_SEL`。
- 实板下载 v15.2 payload 20842 字节，耗时 120 ms；`MCUFWDL=0x070505c6`，`WINTINI_RDY` 置位；旧版上游 v4.0 固件仍可作为 fallback 验证。
- 上电后芯片识别为 `sys_cfg=0x10441523`（`type=normal`、`cut=B`、`vendor=SMIC`、`rf=1T1R`），已修正 M1 未上电读值的误判。
- 连续 5 次 `insmod` / `rmmod`，每次完整执行上电 -> 识别 -> 下载固件 -> 下电，全部成功；`checkpatch.pl` 全部通过。

---

### M3：eFuse、MAC/BB/RF 初始化与信道/功率（已完成）

**目标**：完成芯片初始化，读出有效 MAC 地址与 RF 配置，注册 `ieee80211_hw` 并通过 `iw phy` 展示正确的 2.4 GHz 能力。

**产出文件**

- `platform/rtl8189ftv_efuse.c`
- `platform/rtl8189ftv_phy.c`
- `platform/rtl8189ftv_mac.c`
- `wifi/mac80211/rtl8189ftv_ops.c` 中的 `ieee80211_ops` 基础实现

**任务**

1. 实现 eFuse 读取：
   - 参考厂商 eFuse 物理读流程与 `EFUSE_MAP_LEN_8188F = 512`；
   - 解析 MAC 地址、RF 类型、crystal cap、TX 功率参数；
   - 对无效 MAC 地址做兜底处理并记录警告。
2. 移植初始化表（优先参考内核 `rtl8xxxu/8188f.c` 的精简表，必要时对比厂商表）：
   - MAC：`array_mp_8188f_mac_reg`
   - BB：`array_mp_8188f_phy_reg`、`array_mp_8188f_agc_tab`
   - RF：`array_mp_8188f_radioa`
3. 初始化 LLT 表、TX/RX 队列边界、优先级与页分配（参考 `rtl8188f_InitLLTTable()`、`_InitTxBufferBoundary()`、`_InitQueuePriority()`）。
4. 实现信道切换与功率设置：
   - 参考 `phy_SwChnl8188F()`、`PHY_SetTxPowerLevel8188F()`；
   - 实现 2400/2440/2480 MHz spur calibration；
   - 实现 LC 校准与 crystal cap 设置。
5. 注册 `ieee80211_hw`：
   - 设置 2.4 GHz 频段与信道列表；
   - 设置 802.11n HT 1T1R 能力；
   - 设置 `wiphy->interface_modes`（先支持 STA，后续增加 AP）；
   - 设置 feature flags（信号 dBm、软件加密等，按实际能力逐项确认）。
6. 实现 `start` / `stop` / `config` 回调，其中 `config` 负责信道切换。

**验收标准**

- `iw phy` 显示正确的 2.4 GHz 信道、HT 能力与接口模式。
- `dmesg` 打印出正确的 MAC 地址与 RF 类型。
- 切换信道 1/6/11 时寄存器写入与读回值符合预期。
- `rmmod` 后无资源遗留。

**实现与验证记录**

- 实现 `platform/rtl8189ftv_efuse.c`：SMIC `EFUSE_TEST[11]` 处理、`EFUSE_ACCESS=0x69` 解锁、物理字节读取、两级 header 解析到 512 字节 logical map；解析 `0x11A` MAC、`0x10` TX 功率、`0xB8` channel plan、`0xB9` crystal cap；eFuse MAC 无效时优先 `device_get_mac_address()` 读取 DT `local-mac-address`，两者都无效才 `eth_random_addr()`。
- 实板 eFuse 实际内容：物理 18 字节（section 0/1，`rtl_id=0x8129`），`0x11A` 为 `0xff`；OpenWrt 启动的 U-Boot 从 H5 SID 派生并在 `wifi@1` DT 节点写入 `local-mac-address=12:01:36:7c:3a:04`，驱动读取该 DT MAC 作为稳定地址，仅无 DT MAC 时随机；2026-12-22 按 v5.15.6 PG 默认表修正无效功率段：CCK `0x22`、HT40 `0x27`、`ofdm_diff=+4`、`ht20_diff=+2`（原实现误按 `0xff` 符号扩展为 `-1`），crystal cap 默认 `0x20`，channel plan `0xff`。不要硬编码固定 MAC。
- 实现 `platform/rtl8189ftv_mac.c`：在原 `rtl8xxxu` 表基础上按 Realtek v5.15.6 SDIO/cut-B 同步为 108 项 `array_mp_8188f_mac_reg`，保留 `rtl8189ftv_mac_init_queues()`（SDIO 三队列 page 分配、TX/RX 边界、`REG_TRXDMA_CTRL` 优先级、`PBP=0x11`、`RX_DRVINFO_SZ=4`、自动 LLT 轮询）；补充 `BCNTCFG=0x4413`、`DRVERLYINT=0x05`、`SECONDARY_CCA_CTRL=0x03`、`0x976=0`。实板 LLT 初始化成功。
- 实现 `platform/rtl8189ftv_phy.c`：同步 v5.15.6 SDIO/cut-B PHY/AGC/RadioA 表（207/107 项）、RF 3-wire 读写、crystal cap、LC 校准、TX 功率、20/40 MHz 信道配置；修正 SDIO 专用 RF `0x1B=0x00c6c`、`0x1C=0x00800/0`；按 v5.15.6 补全 spur/notch `C40[28:24]/BIT9`、`D40/D44/D4C`、`D2C BIT28` 并在非 notch 时关闭；**HT40 的主/中心信道语义注意**：v5.15.6 厂商 `set_channel_bwmode()` 把 `center_ch` 传给 HAL（RF/spur/TX power 均中心信道），主线 `rtl8xxxu` 则为 RF 0x18 先写主信道 -> spur(主) -> 最后写中心信道|BW，当前实现采用 `rtl8xxxu` 顺序，后续需按 `docs/vendor-v5.15.6-reference.md` 7.1/14.2 做实板 A/B；BB 表写每条后增加 1 µs 延迟。
- 实现 `wifi/mac80211/rtl8189ftv_ops.c`：注册 2.4 GHz 14 信道、HT20 SGI、1T1R MCS 0–7、可用天线 1T1R、STA/managed 模式，配置 `start` / `stop` / `config` / `add_interface` / `remove_interface` / `configure_filter` / `tx`（M3 仅占位，TX 在 M5 实现）及 mac80211 emulated chanctx 回调。注意 backports 6.18 的 `ieee80211_alloc_hw_nm()` 强制要求 `tx/start/stop/config/add_interface/remove_interface/configure_filter/wake_tx_queue`，且无自有 chanctx 实现时必须显式使用 `ieee80211_emulate_*_chanctx`。
- 实板验证：`iw phy` 显示 2.4 GHz 1–14 信道、HT20 SGI、MCS 0–7、`Available Antennas: TX 0x1 RX 0x1`；默认信道 6 配置读回 `RF_MODE_AG=0x000c06`、`TX_AGC=0x26262626`；添加 monitor 接口后依次设置信道 1/11/6，读回 `0x000c01`/`0x000c0b`/`0x000c06`，`start`/`stop` 正常；连续 5 次 `insmod` / `rmmod` 无 WARN/oops；`checkpatch.pl` 全部通过。

**风险与备注**

- 不要同时盲抄厂商与 `rtl8xxxu` 的表；以 8188F SDIO 实板验证为准。
- eFuse 读取失败时不要硬编码正式 MAC；优先使用 DT `local-mac-address`，仍无效时记录警告并提供随机 MAC 兜底。
- 校准流程耗时与稳定性需实板观察，避免在原子上下文执行。
- M3 的 `tx` / `wake_tx_queue` 为接口占位，实际 TX descriptor、队列发送与流控在 M5 完成；RX 在 M4 完成。

---

### M4：RX 路径与扫描（已完成）

**目标**：接收管理帧并上交 `mac80211`，使 `iw dev wlan0 scan` 能列出周边 AP。

**产出文件**

- `wifi/mac80211/rtl8189ftv_rx.c`
- `wifi/mac80211/rtl8189ftv_ops.c` 中 `configure_filter` / `sw_scan_start` / `sw_scan_complete` 等回调

**任务**

1. 实现 SDIO 中断注册（`sdio_claim_irq` 或线程化 IRQ），使用工作队列处理 RX/TX 完成，避免在硬中断访问 SDIO。
2. 实现 RX FIFO 读取：
   - 通过 `WLAN_RX0FF_DEVICE_ID` 读取；
   - 处理 4 字节长度对齐（`RND4`）；
   - 支持 16 KiB RX DMA 缓冲（`RX_DMA_SIZE_8188F`）。
3. 解析 24 字节 RX status descriptor：
   - `PKT_LEN`、`DRVINFO_SIZE`、`RX_RATE`、`BW`、加密/CRC 状态等；
   - 剥离 descriptor 与 driver info；
   - 对 C2H 事件单独处理，不上交 `mac80211`。
4. 提交合法帧：`ieee80211_rx_irqsafe()`（或合适上下文下的 `ieee80211_rx`）。
5. 实现 RX 过滤与 `sw_scan_start` / `sw_scan_complete`，先支持被动/主动扫描。
6. 增加可开关的调试打印（避免刷屏）：记录收到的帧长度、类型、速率与校验状态。

**验收标准**

- `iw dev wlan0 scan` 能稳定发现周边 2.4 GHz AP。
- 扫描多次无中断风暴、超时或内核 WARN。
- 抓取到 Beacon/Probe Response 后能正确解析并上报。
- 中断屏蔽/恢复逻辑正确，`rmmod` 时无 IRQ 残留。

**实现与验证记录**

- 实现 `transport/sdio/` 本地寄存器 CMD52 读写（HIMR/HISR/RX0_REQ_LEN）、`WLAN_RX0FF` RX FIFO 读取（`seq` 轮转、`RND4`、>512 字节按块对齐）与 `sdio_claim_irq` / `sdio_release_irq` 封装。
- 实现 `wifi/mac80211/rtl8189ftv_rx.c`：
  - SDIO IRQ 回调在 host 已 claim 状态下直接写 `HIMR=0` 屏蔽中断并调度 workqueue；worker 读取 `HISR`、清除错误位、循环读取 `RX0_REQ_LEN` 与 RX FIFO，结束后恢复 `HIMR=RX_REQUEST`；
  - 解析 24 字节 RX descriptor（pkt_len/crc/icv/drvinfo_sz/security/shift/phy_stats/swdec/rpt_sel/rate/bw/tsfl），按 8 字节对齐遍历聚合缓冲区中的多个帧；
  - C2H（`rpt_sel=1`）只计数/调试输出，不上交 mac80211；
  - PHY status 解析 CCK/OFDM RSSI 与 short GI；合法帧通过 `ieee80211_rx_irqsafe()` 上报；
  - RX 过滤：`REG_RCR`、`REG_MAR`、`REG_RXFLTMAP0/1/2`，并实现 `FIF_BCN_PRBRESP_PROMISC` / `FIF_CONTROL` / `FIF_OTHER_BSS` 等切换。
- 实现 `sw_scan_start` / `sw_scan_complete` 回调与 `configure_filter` 接入；`start` 中启用 RX 中断，`stop` 中关闭中断并 `cancel_work_sync()`。
- 修复 M3 遗漏的接收使能：`REG_CR` 置 `MACTXEN|MACRXEN`（BIT6|BIT7）、`REG_FPGA0_RF_MODE` 置 CCK/OFDM 使能（BIT24|BIT25），并在初始化时设置 `REG_MSR=station`；同时配置 SDIO RX 聚合（`REG_TRXDMA_CTRL.BIT2`、`REG_RXDMA_AGG_PG_TH=0x010f`、`REG_RXDMA_MODE_CTRL`）。
- 实板验证（OpenWrt 25.12.7 / Linux 6.12.122）：
  - `iw dev wlan0 scan` 稳定返回 23–27 个 2.4 GHz BSS；多包聚合读取（如 `req_len=5916 readlen=6144`）解析正常；
  - 连续 3 次“加载 → 创建接口 → up → scan → down → 卸载”循环 scan_rc=0，无 WARN/BUG/oops；
  - 5 次 `insmod` / `rmmod` 循环无异常；接口保持 up 时直接 `rmmod` 可正确触发 `mac80211 stop` 并释放中断，无 IRQ 残留；
  - 连续 3 次接口 up/down 无异常；`checkpatch.pl` 通过。
- 调试参数：`insmod rtl8189ftv.ko debug=3`（bit0 RX 帧、bit1 IRQ/HISR/HIMR）。

**风险与备注**

- 描述符为小端位域，注意字节序和结构对齐。
- 固件可能上报 C2H 事件，必须与普通数据帧区分。
- 不在硬中断上下文中做 `sdio_read` 或 `ieee80211_rx` 重活。
- RX 聚合缓冲区的最后一个包可能因 8 字节对齐而超出 `RX0_REQ_LEN` 几个字节，校验时必须先按未对齐长度判断，再按 `round_up(..., 8)` 推进 offset。
- 驱动不自动创建 netdev，手动测试需 `iw phy <phy> interface add wlan0 type managed`。

---

### M5：TX 路径与 STA 模式（已完成）

**目标**：支持扫描、关联、DHCP 和数据收发，完成 STA 模式基本功能。

**产出文件**

- `wifi/mac80211/rtl8189ftv_tx.c`
- `wifi/mac80211/rtl8189ftv_ops.c` 中 `tx` / `add_interface` / `remove_interface` / `sta_add` / `sta_remove` / `bss_info_changed` 等回调

**任务**

1. 实现 40 字节 TX descriptor 填充，参考 `include/rtl8188f_xmit.h`：
   - `PKT_SIZE`、`OFFSET`、`FIRST_SEG`、`LAST_SEG`、`OWN`；
   - `MACID`、`QUEUE_SEL`、`RATE_ID`、`SEC_TYPE`、`PKT_OFFSET`；
   - 首期保持聚合与高级选项为安全默认值。
2. 实现队列映射与流控：
   - AC 到 HIQ/MIQ/LOQ 的映射；
   - 发送队列满/完成时触发 `ieee80211_stop_queues` / `ieee80211_wake_queues`；
   - 正确处理 TX report / 发送完成，避免队列永久停止。
3. 实现接口与 STA 管理：
   - `add_interface` / `remove_interface`：记录 STA/AP 类型、BSSID/MACID；
   - `sta_add` / `sta_remove` / `sta_state`：分配与释放 MACID、CAM 项；
   - `bss_info_changed`：关联状态、基本速率、Beacon 相关配置。
4. 实现 `set_key` / `set_default_key` 或先验证软件加密路径，确保 WPA2 关联可用。
5. 在板上验证 `wpa_supplicant` 扫描、关联、DHCP、ping、iperf3。
6. 记录 TX/RX 统计与常见错误（发送超时、队列卡死、无效描述符等）。

**验收标准**

- `wpa_supplicant` 能扫描并关联 WPA2 网络。
- `udhcpc` 获取 IP，能 ping 通网关与外网。
- `iperf3` 基本吞吐可用，无严重丢包或队列卡死。
- `rmmod` 时接口、队列和中断资源完整释放。

**风险与备注**

- 首期不启用 AMPDU/AMSDU，先保证单帧正确性。
- 若密钥配置未完成，需明确使用软件加密路径并验证与 `mac80211` 行为一致。
- TX 描述符大小是 40 字节，不要误用其他芯片布局。

**实现记录**

- TX 描述符与发送：
  - 40 字节 packed 描述符，字段位域取自 `include/rtl8188f_xmit.h`；`pkt_size` 为 802.11 负载长度，`offset=40`，`FIRST_SEG|LAST_SEG`，多播/广播置 `BMC`。SDIO 路径与厂商 `rtl8188f_fill_default_txdesc()` 一致，不置 `OWN` 位。
  - 校验和按厂商 `rtl8188f_cal_txdesc_chksum()` 计算：低 16 位清零后对前 32 字节（16 个小端 u16）异或，写入 dword7 低 16 位。
  - 队列映射：BE/BK→LOQ（device 6，页索引 2）、VI→MIQ（device 5，页索引 1）、VO/MGMT→HIQ（device 4，页索引 0）；`qsel` 使用厂商 `QSLT_*` 值（BE=0、BK=2、VI=5、VO=7、MGMT=0x12）。
  - 速率取自 `tx_info->control.rates[0]`：HT MCS 映射为 `0x0c + idx` 并处理 short GI，传统速率取 2.4 GHz `hw_value` 并处理 short preamble；置 `USE_DRIVER_RATE|DISABLE_FB`，数据帧 `DATA_RATE_FB_LIMIT=0x1f`，管理帧回退 1 Mbps；RTS/CTS 使用 24 Mbps RTS 速率。
  - `sdio.c` 增加 `rtl8189ftv_sdio_write_tx_fifo()`：长度 RND4 后编码 `ftaddr=(dev<<13)|(len>>2)`，超过 512 字节按 512 字节向上取整后单次 CMD53 写入。
- 流控与发送调度：
  - `tx_handler` 在原子上下文入队并 `mod_delayed_work`；TX workqueue 负责 SDIO 写入、页/OQT 扣减与完成上报。
  - 本地寄存器读取 `SDIO_REG_FREE_TXPG(0x20)` 8 字节（偶数字节依次为 HI/MID/LO/PUB）与 `AC_OQT_FREEPG(0x2a)`；所需页数 `DIV_ROUND_UP(skb->len,128)`；页/OQT 不足时在 workqueue 中短暂轮询后延迟重试，不阻塞原子上下文。
  - 本地寄存器对齐访问（长度≥4 且 4 字节对齐）改用 CMD53 读写，显著降低页状态轮询耗时。
  - 待发送队列达到 64 帧停止 mac80211 队列，回落到 32 帧以下唤醒；`tx_stop()` 唤醒所有队列并释放剩余 skb。
- STA 管理与 H2C：
  - `add_interface` 只接受 `NL80211_IFTYPE_STATION`，写 MSR linktype 与 `REG_MACID(0x610)`；`bss_info_changed` 写 `REG_BSSID(0x618)`、基本速率/响应速率、短前导 ACK、短时隙/EDCA/AIFS、`BCN_PSR_RPT(0x6a8)` 并停止 beacon 相关逻辑。
  - H2C 使用 4 个 mailbox（`HMTFR=0x1cc`、`HMBOX_0=0x1d0`、`HMBOX_EXT0=0x1f0`）：媒体状态命令 `0x01`（STA connect 时 `BIT(0)|(role<<4)`，与厂商 MLME STA 一致）与 MACID 配置命令 `0x40`（rate mask 来自 `supp_rates` 与 HT MCS rx_mask）。
  - STA 使用 MACID 0，其他接口类型按位图分配 1–15。
  - 首期不实现 `.set_key`，由 mac80211 使用软件加密（CCMP）并在 TX 描述符保持 `SEC_TYPE=0`；实现 `.ampdu_action` 桩返回 `-EOPNOTSUPP`，避免 mac80211 在 `start_tx_ba_session` 中 WARN。
- MAC/TX 初始化补充：`rtl8189ftv_mac_init_tx()` 配置 SDIO 本地 `TX_CTRL(0x0000)`、EDCA/USTIME、重试限制 `0x3030`、ACK timeout、FWHW_TXQ_CTRL、Beacon/包生命周期/HWSEQ/BAR/CAM/NAV、单包 AMPDU、AMPDU max time、ARFR0/1 等厂商初始化值。
- 实板验证（OpenWrt 25.12.7，Linux 6.12.122，主机 2.4 GHz AP 信道 13、20 MHz，信号约 -27 dBm）：
  - `iw dev wlan0 scan` 正常发现周边 BSS；`wpa_supplicant` 完成 WPA2 关联；`udhcpc` 获取 IP；ping 板卡→主机 0% 丢包，平均约 3.7 ms。
  - `iperf3` 3 s 测试：板卡→主机 UDP 12.9 Mbps（0% 丢包）/ TCP 10.3 Mbps；主机→板卡 UDP 10.2 Mbps（0.037% 丢包）/ TCP 10.1 Mbps；AP 侧双向链路速率 72.2 Mbps（MCS7 short GI）。
  - 接口 up 时直接 `rmmod rtl8189ftv` 正常停止 TX/RX、释放 workqueue 与 SDIO IRQ，`dmesg` 无 WARN/BUG/oops。
- 已知限制（留待 M6/M7）：
  - 未实现 AMPDU/AMSDU（单帧发送），TCP 吞吐受单帧及无线环境影响；
  - 未实现硬件 TX report，当前 TX 完成采用乐观 ACK 上报，速率控制拿不到真实重传/失败信息；
  - 仅 STA 模式与软件加密，无 AP 模式、硬件 CAM 加密、省电模式（AP 模式与硬件 CAM 已在 M6 完成；省电/聚合留待 M7）；
  - 新烧录的固件镜像未包含 `rtlwifi/rtl8189ftv_fw.bin`/`rtlwifi/rtl8188fufw.bin`，模块开机自动加载会失败；需将固件放入 `/lib/firmware/rtlwifi/`（本板已手动安装并验证）。
  - 若板上 `/etc/config/wireless` 存在自动管理的 `radio0`，netifd 可能创建/移除 `wlan0` 干扰手动测试；手动测试前可临时 `uci set wireless.radio0.disabled=1 && uci commit wireless && wifi reload`，测试后恢复。

---

### M6：AP 模式与加密（已完成）

**目标**：支持 AP 模式，`hostapd` 能启动，客户端能关联并进行数据通信。

**实现内容**

- 接口与回调：`wiphy->interface_modes` 增加 `BIT(NL80211_IFTYPE_AP)`，`max_ap_assoc_sta=15`；实现 `.start_ap` / `.stop_ap` / `.set_tim` / `.set_key`。初始 advertise WEP40/WEP104/TKIP/CCMP；为支持 OpenWrt 现代加密，后续补充 `AES-CMAC/BIP-CMAC-256/BIP-GMAC-128/BIP-GMAC-256` 与 `CCMP-256/GCMP/GCMP-256` 并置 `MFP_CAPABLE`：WEP/TKIP/CCMP 走硬件 CAM，其余由 mac80211 软件处理。
- AP Beacon：`MSR` linktype=AP(3)，本机 MAC/BSSID；初始化 `BCN_CTRL(0x550)`、`ATIMWND(0x55a)=0x0c`、`TSFTR_SYN_OFFSET(0x518)=0x7fff`、`DUAL_TSF_RST(0x553)=BIT(0)`、`CCK_CHECK(0x454)` 清 bit5；`start_ap` 写 `BCN_INTERVAL(0x554)`；Beacon work 通过 `ieee80211_beacon_get()` 获取模板，清 `TDECTRL(0x208)+2` BCN_VALID 与 `DWBCN1_CTRL(0x228)+2` SW_BCN_SEL，以 `queue_sel=0x10`（BEACON→HIQ）发送并轮询 BCN_VALID；Beacon 帧在待发队列中优先插到队首，避免数据流量下 beacon 更新超时；`BSS_CHANGED_BEACON_ENABLED`/`BSS_CHANGED_BEACON`/`.set_tim` 触发更新。
- AP 客户端管理与 RX 过滤：`sta_add` 分配 MACID（1–15，0 保留给组播/广播），H2C `0x40` 设置每 MACID 速率掩码，H2C `0x01` 上报媒体状态（AP 启动 role 0/macid 0，客户端 role STA=1）；`sta_remove` 上报断开并释放 MACID。AP 模式下清除 `RCR_CHECK_BSSID_MATCH|CHECK_BSSID_BEACON` 并允许 `ACCEPT_PM`/PS-Poll。
- Survey / ACS：新增 `wifi/mac80211/rtl8189ftv_survey.c/.h` 实现 `.get_survey`，在信道切换时累计每信道 active time，使用硬件 CLM（`0x890/0x894/0x8b4/0x8d0`）采样 CCA busy，用 `0x80c/0x8f8/0xc50` 采样 in-band noise floor，返回 `SURVEY_INFO_TIME/TIME_BUSY/NOISE_DBM/IN_USE`；hostapd ACS 可用 survey-based 算法，并为 802.11k 的 noise/channel load 报告提供数据。
- 硬件加密：新增 `wifi/mac80211/rtl8189ftv_crypto.c/.h`，16 项 CAM（bitmap+mutex）与 `CAM_CMD(0x670)` / `CAM_WRITE(0x674)` / `SECURITY_CFG(0x680)` 操作；`set_key` 支持 CCMP/WEP40/WEP104/TKIP（按 8 dword j=7..0 写入并轮询 bit31，组密钥设置 BIT6，AP 组密钥 MAC 使用本机 MAC）；`CR` bit9 使能安全引擎；TX descriptor 填写 `SEC_TYPE[23:22]`，AP 组播/广播带组密钥时置 `EN_DESC_ID[21]` 且 MACID 指向 `hw_key_idx`；RX status `security && !swdec` 上报 `RX_FLAG_DECRYPTED`。钥匙 flags：`GENERATE_IV`，CCMP 加 `SW_MGMT_TX`，TKIP 加 `GENERATE_MMIC`。BIP 管理密钥（keyidx 4/5）与 CCMP-256/GCMP/GCMP-256 返回 `-EOPNOTSUPP` 交给 mac80211 软件处理（H5 CE 加速）。
- 生命周期：SDIO probe/remove 中增加 crypto init/cleanup；AP 运行中直接卸载模块路径已验证。

**实板验证（OpenWrt 25.12.7 / Linux 6.12.122；主机内置 `wlp0s20f3`，外置 USB 网卡连接保持不变；信道 13、HT20）**

- 开放 AP：真实 `hostapd` 启动 `type AP`；客户端扫描发现 SSID、认证/关联成功；板载临时 `dnsmasq` 分配 `192.168.50.18`，ping 0% 丢包；iperf3 双向可传输。
- WPA2-CCMP AP（`wpa=2`、`rsn_pairwise=CCMP`、`wpa_group_rekey=15`）：客户端关联并 `authorized`；双向 ping、ARP 邻居 flush 后重解析（验证 AP 组密钥广播与单播硬件加解密）通过；连续 4 轮 GTK rekey 与 3 次客户端断开/重连后仍保持 `authorized`，`dmesg` 无错误。
- 吞吐（当前拥挤信道 13 环境，开放 AP 与 WPA2-CCMP 接近）：AP 模式板卡→主机 UDP 约 10.5 Mbps、TCP 约 7.3–7.8 Mbps（开放）/约 4.0–4.8 Mbps（WPA2）；主机→板卡 TCP 约 2.5–6.5 Mbps、UDP 约 3.4–4.3 Mbps。STA WPA2 回归（主机内置网卡作 AP）：关联、ping、双向 ARP、iperf3 TCP 约 6.8–6.9 Mbps 双向通过。
- 稳定性与卸载：hostapd 运行、客户端在线时直接 `rmmod rtl8189ftv` 正常停止 TX/RX/Beacon work、释放资源，`dmesg` 无 WARN/BUG/oops。
- `checkpatch.pl`：M6 变更 0 errors（仅 out-of-tree 无 MAINTAINERS 条目的常规 warning）。

**已知限制与遗留**

- 受可用硬件限制（主机只使用内置网卡，不能改动外置 USB 网卡连接），多客户端（≥2）并发未实机验证；驱动按 15 个客户端 MACID 实现，留待 M7 在多客户端条件下验证。
- `.get_survey` 已实现并通过 `iw survey dump`/ACS 验证；噪声为 5 次 in-band 采样，未实现后台持续噪声监控。
- CCMP 已实机验证（WPA2、WPA3-SAE、OWE、`sae-compat`）；TKIP/WEP CAM 路径按同序列实现但未做空口实机验证；CCMP_256/GCMP/GCMP-256 已在驱动中 advertise 并由 mac80211 软件处理，实板验证了 AP 启动与软件密钥安装（主机 NetworkManager 不提供 GCMP/CCMP-256 客户端，未做空口关联吞吐测试）。
- 未启用 AMPDU/AMSDU 与硬件 TX report，吞吐仍受单帧、无线环境与乐观 ACK 完成上报限制。
- 客户端主机开启 Wi-Fi 省电时广播/ARP 首个包可能出现约 50–600 ms 延迟（DTIM 唤醒）；AP 功能测试需关闭客户端省电并在报告中记录。
- 未实现 AP 多客户端隔离/多 BSSID/AP VLAN/WDS，后续按需求评估。

---

### M7：稳定性、性能与清理（已完成）

**目标**：使驱动达到可长期运行和可维护状态。

**完成内容与验证**（完整记录见 [m7-test-report.md](./m7-test-report.md)）

1. 稳定性与压力测试：
   - 20 次连续 `insmod`/`rmmod` 全部成功；`MemFree`/`Slab` 与 kmalloc/skbuff 缓存计数无泄漏趋势，SDIO IRQ 无残留，`dmesg` 无 WARN/BUG/oops。
   - 15 次连续完整 `iw scan` 全部成功（43 BSS），无 WARN。
   - STA WPA2 60 秒双向 `iperf3`：主机→板卡约 7.09 Mbps、板卡→主机约 6.56 Mbps；5 次 4 秒间隔重连全部成功（3 秒快速循环中 1 次对端认证超时后重试成功）。
   - AP WPA2-CCMP 双客户端（主机内置 `wlp0s20f3` + 外置 USB `wlxa047d762edf1`）：两客户端同时 `authorized`，GTK rekey 正常；并发 TCP 主机→板卡约 5–6 Mbps（20/60 秒）、板卡→主机约 7 Mbps（20 秒）；60 秒长稳无 WARN/oops，内存稳定。高频突发下出现少量 RX FIFO overflow 日志，未导致异常，已记录为优化项。
2. 代码清理：
   - `rtl8189ftv_ops.c` 启用 `ieee80211_hw_set(hw, SIGNAL_DBM)`，station dump/速率控制可用 dBm RSSI。
   - `rtl8189ftv_tx.c` 修正接口初始化失败路径（成功后才提交 `rtl->vif`/状态），Beacon work 使用语义化 `BCN_VALID`/`SW_BCN_SEL` 常量。
   - 最终 `make clean && make` 无 warning/error；M7 差异通过 `scripts/checkpatch.pl`（0 errors / 0 warnings）。
3. 文档：更新 `README.md`、`Agent.md`、本计划与 `docs/m7-test-report.md`。
4. 优化项评估与 backlog：
   - AMPDU/AMSDU（未实现，吞吐主要瓶颈）；
   - 硬件 TX report 与真实重传/速率反馈（未实现，当前乐观 ACK）；
   - 省电模式/AP 多客户端 PS 缓冲（未启用，客户端省电时广播延迟明显）；
   - 更多客户端与更长时间压测；
   - LED 与电源管理（未实现）。

**验收结果**

- 长稳压测无 oops/WARN/内存泄漏趋势；双客户端及 GTK rekey 稳定。
- 当前 2.4 GHz 拥挤环境下单流约 7 Mbps、双客户端共享约 5–7 Mbps（M5 干净环境曾达 10–12 Mbps）；瓶颈为无 AMPDU/TX report 与同频干扰，非驱动异常。
- 驱动可稳定编译，无新增 warning；文档与实现、构建命令保持一致。

---

### M8：AMPDU/AMSDU 与硬件 TX report（已完成）

**目标**：启用 `mac80211` 软/硬聚合能力并接入硬件 TX report，提升吞吐并为管理/状态帧提供真实 ACK/失败状态。

**完成内容与验证**（完整记录见 [m8-test-report.md](./m8-test-report.md)）

1. AMPDU：
   - 启用 `IEEE80211_HW_AMPDU_AGGREGATION`，HT 能力使用 16K AMPDU + `MAX_AMSDU`。
   - 实现 `.ampdu_action`：按对端 HT 能力配置 `AMPDU_MAX_LENGTH(0x458)` / `AMPDU_MIN_SPACE(0x45c)`，每 station/TID 维护 operational 位图；TX descriptor 置 `AGG_ENABLE/AGG_BREAK`、`AMPDU_DENSITY`、`MAX_AGG_NUM`；`RXFLTMAP1` 允许 RX BAR。
   - `platform/rtl8189ftv_mac.c` 初始化 `AMPDU_MAX_LENGTH`、`AMPDU_MIN_SPACE`、`AMPDU_BURST_MODE`。
2. AMSDU：
   - 启用 `IEEE80211_HW_TX_AMSDU`、`SUPPORTS_AMSDU_IN_AMPDU` 与 `SUPPORT_FAST_XMIT`。
   - TX 缓冲提升到 8192 字节，使用 `skb_copy_bits()` 支持 A-MSDU 非线性 skb；实测出现 3032 字节（2×1518）聚合帧。
3. 硬件 TX report：
   - 初始化 `REG_TX_RPT_CTRL(0x4ec)` 定时器与 `REG_TX_RPT_TIME(0x4f0)`；对未聚合且带 `REQ_TX_STATUS` 的单播帧置 `SPE_RPT` + `SW_DEFINE` 报告 ID 并延迟完成。
   - RX 解析 C2H `CCX_TX_RPT(0x03)`：payload byte0 bit6/bit7 判失败、byte6/7 回显 12 位报告 ID；32 个 pending slot + 200 ms 超时 work，停止/卸载安全 flush。
   - 聚合数据帧以 `IEEE80211_TX_STAT_AMPDU` 乐观完成，避免无法逐帧关联的硬件批次 report 阻塞吞吐。
4. 验证：
   - STA WPA2-CCMP（主机内置 AP，信道 6）：BA 会话 TID 0 RX/TX active，5 秒 TCP iperf3 约 11.9–12.8 Mbps（M7 同环境记录约 7 Mbps，信道不同仅作趋势参考）；`tx report: frames=2 events=2 fail=0 timeouts=0 unmatched=0`。
   - AP WPA2-CCMP（主机内置客户端，GTK rekey 15 s）：TID 0/7 BA active，双向 TCP 约 7.4 / 12.8 Mbps；AP 运行中 `rmmod` 无 WARN，`tx report: frames=7 events=7 fail=0 timeouts=0 unmatched=0`。
   - 扫描发现 29 BSS；连续 5 次 `insmod`/`rmmod` 无 WARN/oops；`make clean && make` 无 warning/error；差异 `checkpatch.pl --strict` 0 errors/0 warnings/0 checks。
5. 已知限制：
   - 硬件在 A-MPDU 聚合时只按批次上报少量报告，聚合数据帧仍乐观完成（但标记 `TX_STAT_AMPDU`）；逐帧真实状态仅用于未聚合的 `REQ_TX_STATUS` 帧。
   - 启动/扫描阶段偶发 RX FIFO overflow 日志仍为后续 RX 调度优化项。

### M9：AP 吞吐修复（已完成）

**目标**：定位并修复 AP 模式下 iperf3 双向吞吐极差（板→主机约 1 Mbps、主机→板约 4–7 Mbps、大量重传与 RX 丢帧）的问题。

**根因与修复**（完整记录见 [m9-test-report.md](./m9-test-report.md)）

1. **TX 描述符 `DISABLE_FB`**：单播数据置 `USE_DRIVER_RATE | DISABLE_FB` 会导致 TX 页/OQT 回收周期性停顿，实测吞吐 <5 Mbps；移除 `DISABLE_FB`，仅保留 `USE_DRIVER_RATE` 与 `TX_RATE`。管理/组播/EAPOL/ARP 固定 1 Mbps 同样不置 `DISABLE_FB`。
2. **速率控制**：不使用 `HAS_RATE_CONTROL`/固件 RA，改由 mac80211 `minstrel_ht` 选速；按 `control.rates[0]` 填 `TX_RATE`（MCS=`0x0c+idx`）、SGI/CCK short preamble、40MHz BW，并补充 `RATE_ID[20:16]`（BGN 20M 1SS=3）与 H2C `0x40` 的 rate_id 字段。
3. **SDIO TX**：发送缓冲 20480 字节，同 AC/同 MACID 最多 16 帧、15360 字节、8 字节对齐批处理（首帧 `agg_num=k` 并重算 checksum）；TX/RX/TX report 使用专用 `WQ_HIGHPRI | WQ_MEM_RECLAIM` workqueue；页/OQT 不足时 worker 内 `usleep_range(50,100)` 轮询（避免 HZ=100 下 `msecs_to_jiffies(2)` 变成 10 ms 停顿）。
4. **EDCA**：`conf_tx` 将 AIFSN 换算为 `aifsn * slot_time + SIFS` 写入 bits[7:0]，保存 `edca_aifsn[]` 以便短/长 slot 切换时重算。
5. **RX**：SDIO IRQ 读/清 `HISR` 但保持 `HIMR` 使能，随后调度高优先级 worker；修复 `RX0_REQ_LEN` CMD52 读低字节为 0 时需再读 1 字节并相加的硬件行为，否则请求截断导致后续描述符错位；C2H（`rpt_sel=1`）描述符仅按 `pkt_len` 前进；worker drain 上限 256。
6. **能力调整**：AP 实测 `TX_AMSDU`/`SUPPORTS_AMSDU_IN_AMPDU`/`SUPPORT_FAST_XMIT` 丢包偏高，M9 默认移除，仅保留 `SIGNAL_DBM` + `AMPDU_AGGREGATION`。
7. **验证**：AP WPA2-CCMP（信道 11，拥挤 2.4G，主机内置 `wlp0s20f3`）双向 TCP 14–27 Mbps、UDP 板→主机约 22 Mbps 0% 丢包；RX `drop=0 invalid=0`；AP 运行中热卸载无 WARN/oops；`make clean && make` 无 warning，`checkpatch` 0 errors/0 warnings/0 checks。

### M10：Realtek v5.15.6 参考同步与 v15.2 固件（已完成）

**目标**：以 `../rtl8189FS_linux_v5.15.6-11-g51d21ab4e.20230207` 为参考改进驱动初始化、40MHz/SDIO RF、率控配置，并把最新 NIC 固件保存到仓库加载。

**完成内容与验证**

- 固件：从 v5.15.6 `hal/rtl8188f/hal8188f_fw.c` 的 `array_mp_8188f_fw_nic` 导出 `firmware/rtl8189ftv_fw.bin`（20874 字节，header `0x88f1`/ver `0x000f`/subver `0x0002`，SHA256 `ac0bb7ff...705ae`）；驱动优先加载 `rtlwifi/rtl8189ftv_fw.bin`，`-ENOENT` 回退 `rtlwifi/rtl8188fufw.bin`；`MODULE_FIRMWARE()` 声明两者。
- MAC：tables 同步 v5.15.6 SDIO/cut-B（108 项）；`mac_init_tx()` 补 `BCNTCFG=0x4413`、`DRVERLYINT=0x05`、`SECONDARY_CCA_CTRL=0x03`、`0x976=0`；AP 启动补 `RD_CTRL+1=0x6f`、`RXTSF_OFFSET_CCK/OFDM=0x50`；short preamble ACK 改用 `WMAC_TRXPTCL_CTL+2 BIT1`。
- PHY/RF：tables 同步 v5.15.6 SDIO/cut-B（PHY 207 项、AGC/RadioA 107 项）并加 1 µs 写间隔；修正 SDIO RF `0x1b=0x00c6c`、40MHz `0x1c=0x00800`；补全 spur notch `C40` 设置与关闭；HT40 最终 RF 0x18 写中心信道，spur/notch 与 TX power 当前沿用 `rtl8xxxu` 使用主信道（v5.15.6 厂商实际使用中心信道，差异见 `docs/vendor-v5.15.6-reference.md` 7.1/14.2，待 A/B 验证）。
- eFuse：无效 2.4G 功率段采用 v5.15.6 PG 默认值：CCK `0x22`、HT40 `0x27`、`ofdm_diff=+4`、`ht20_diff=+2`。
- H2C：`0x40` byte2 设置 `DISPT(BIT6)|DISRA(BIT7)`，mac80211 `minstrel_ht` 选速，禁用固件 RA/power training。
- 实板（Orange Pi Zero Plus，OpenWrt 25.12.7，内核 6.12.122）：
  - `using firmware rtlwifi/rtl8189ftv_fw.bin (20874 bytes)`，`sig=0x88f1 ver=0x000f subver=0x0002`，下载 payload 20842 字节耗时 120 ms，`MCUFWDL=0x070505c6`；
  - AP 启动成功、WPA2/SAE-compat 客户端关联、survey dump 正常；HT20（信道 6、hostapd 因 OBSS 回落到 20MHz）单流原始 TCP 约 22.2 Mbps（板→主机）/31.5 Mbps（主机→板）；
  - 强制 HT40（`noscan=1`）时 `iw dev` 显示 width 40MHz、station 上报 150/135 Mbps MCS7 40MHz short GI，说明 40MHz 基带/RF/描述符路径可用；测试环境信道 6 busy ~59%/OBSS 严重，HT40 实际吞吐波动 10–18 Mbps，低于 HT20 属干扰与频宽代价；
  - 观察到 `beacon valid timeout` 仍偶发（不影响 AP/数据路径），作为后续单独的 beacon 轮询/valid 位清理优化项。

---

## 3. 测试矩阵

| 场景 | 工具 / 方法 | 通过标准 |
| --- | --- | --- |
| 模块加载/卸载 | `insmod` / `rmmod` / `dmesg` | 无报错、无泄漏、可重复 |
| SDIO 枚举 | `dmesg`、`/sys/bus/sdio/devices` | 匹配 `024c:f179`，probe 成功 |
| 寄存器访问 | 驱动调试日志 / 厂商驱动对比 | 读回值稳定一致 |
| 固件下载 | `dmesg` 阶段日志 | 校验通过，`WINTINI_RDY` 置位 |
| 无线能力 | `iw phy`、`iw dev` | 2.4 GHz 信道与 HT 能力正确 |
| 扫描 | `iw dev wlan0 scan` | 能发现周边 AP |
| STA 连接 | `wpa_supplicant`、`udhcpc`、`ping` | 关联、IP、连通性正常 |
| STA 吞吐 | `iperf3` | 稳定传输，无队列卡死 |
| AP 模式（开放） | `hostapd` + 客户端 + DHCP | 启动、关联、DHCP、转发正常 |
| AP 模式（WPA2-CCMP） | `hostapd` + 客户端 | 关联、硬件加解密、组密钥/GTK rekey、重连正常 |
| AP 多客户端 | `hostapd` + 2 客户端 | 已由 M7 验证：双客户端关联、并发 TCP、GTK rekey、60 秒长稳通过 |
| 稳定性 | 20 次加载/卸载 + 15 次扫描 + 60 秒压测 | 已由 M7 验证：无 oops/WARN，内存/slab 无泄漏趋势 |
| AMPDU | STA/AP `agg_status` + iperf3 + TX 调试日志 | 已由 M8/M9 验证：BA 会话 active、聚合数据帧正常，吞吐提升 |
| AP 吞吐（M9） | AP WPA2-CCMP + `wlp0s20f3` + iperf3 TCP/UDP 双向 | 双向 TCP 14–27 Mbps、UDP 约 22 Mbps 0% 丢包；RX `drop=0 invalid=0` |
| 硬件 TX report | `debug=8` 卸载统计 + 管理帧 ACK | 已由 M8 验证：报告 ID 匹配、0 超时/0 未匹配 |

---

## 4. 调试约定

- 统一使用 `pr_info` / `pr_err` / `netdev_dbg` 或驱动内可开关的调试宏，避免无节制 `printk` 刷屏。
- 关键阶段日志应包含：阶段名、寄存器值、返回值、耗时。
- 每个里程碑完成后在 `docs/` 下补充对应笔记（寄存器笔记、问题记录、测试结果），不放在仓库根目录。
- 在板上调试时优先使用：
  - `ssh root@192.168.1.1`
  - `dmesg -w` 或 `dmesg | tail -100`
  - `iw dev` / `iw phy`
  - `lsmod`、`rmmod`、`insmod`

---

## 5. 提交与协作约定

- 小步提交：每个里程碑或独立修复单独 commit。
- 提交信息说明动机、修改内容和验证结果。
- 按 [Agent.md](../Agent.md) 要求，commit 信息末尾添加：

  ```text
  Co-authored-by: Copilot <223556219+Copilot@users.noreply.github.com>
  ```

- 不提交 `.ko`、`.o`、`.cmd`、临时日志等构建产物。
