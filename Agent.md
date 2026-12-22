# Agent.md

本文件面向在本仓库中工作的 AI 编程代理与开发者，定义项目背景、硬性约束、实现顺序、构建/验证方法和已知陷阱。开始修改代码前请完整阅读；如与用户当次指令冲突，以用户当次指令为准。

---

## 1. 任务与边界

将 Orange Pi Zero Plus（Allwinner H5）板载的 Realtek RTL8189FTV（SDIO，芯片代号 RTL8188F）无线网卡，从专有驱动 `rtl8189fs` 重写为原生 Linux `mac80211` 驱动。

- 本仓库：`$HOME/projects/rtl8189fs/rtl8189ftv-mac80211`
- 厂商驱动只读参考：`$HOME/projects/rtl8189fs/rtl8189ES_linux`（版本 `v5.7.9_35795.20191128`）
- OpenWrt 源码：`$HOME/projects/openwrt`（当前分支 `openwrt-25.12.7-cust`，内核 `6.12.122`）

**只允许修改本仓库。** 除非用户明确要求，不要修改 `rtl8189ES_linux` 或 `openwrt` 中的任何文件。

当前状态：M0、M1、M2、M3、M4、M5 已完成。仓库已包含 Out-of-Tree 构建骨架、SDIO 寄存器读写、上电/下电序列、固件下载、eFuse 解析、MAC/BB/RF 初始化、LLT/队列初始化、`mac80211` 注册、RX 路径、TX 路径与 STA 模式；上电后实板读得 `REG_SYS_CFG=0x10441523`（`type=normal`、`cut=B`、`vendor=SMIC`、`rf=1T1R`），`iw phy` 显示 2.4 GHz 1–14 信道与 HT20 MCS 0–7，实板可完成扫描、WPA2 关联、DHCP、ping 与 iperf3 双向传输，接口 up 时直接 `rmmod` 无 WARN/oops。下一步为 M6（AP 模式与加密）；后续按本文第 5 节顺序推进。

---

## 2. 环境事实（已核实）

> 文档中的 `$HOME` 指当前用户家目录。

| 项目 | 值 |
| --- | --- |
| 目标板 | Orange Pi Zero Plus，`allwinner,sun50i-h5`，ARM64 Cortex-A53 |
| OpenWrt 分支 / 内核 | `openwrt-25.12.7-cust` / Linux `6.12.122` |
| OpenWrt 配置 | `CONFIG_TARGET_sunxi=y`，`CONFIG_TARGET_SUBTARGET="cortexa53"`，`CONFIG_TARGET_PROFILE="DEVICE_xunlong_orangepi-zero-plus"` |
| 目标内核树 | `$HOME/projects/openwrt/build_dir/target-aarch64_cortex-a53_musl/linux-sunxi_cortexa53/linux-6.12.122` |
| mac80211 来源 | OpenWrt backports **6.18.67**，路径 `$HOME/projects/openwrt/build_dir/target-aarch64_cortex-a53_musl/linux-sunxi_cortexa53/mac80211-regular/backports-6.18.67` |
| mac80211 symvers | `$HOME/projects/openwrt/build_dir/target-aarch64_cortex-a53_musl/linux-sunxi_cortexa53/symvers/mac80211.symvers` |
| staging 头文件 | `$HOME/projects/openwrt/staging_dir/target-aarch64_cortex-a53_musl/usr/include` |
| 交叉工具链 | `$HOME/projects/openwrt/staging_dir/toolchain-aarch64_cortex-a53_gcc-14.3.0_musl/bin/aarch64-openwrt-linux-musl-gcc`（GCC 14.3.0, musl） |
| 板上系统 | OpenWrt 25.12.7 |
| 网络与 SSH | 主机与开发板通过网线直连；开发板 LAN 口 IP `192.168.1.1`，可直接 `ssh root@192.168.1.1` 登录 |
| 板上内核版本 | `6.12.122`，模块目录 `/lib/modules/6.12.122` |
| 调试连接 | 以太网 SSH（`ssh root@192.168.1.1`），串口 `uart0` 115200 可选 |

关键事实：OpenWrt `openwrt-25.12.7-cust`（Linux 6.12.122）内核树 `.config` 中 **`CONFIG_MAC80211` / `CONFIG_CFG80211` 未编进内核**，实际 `mac80211.ko` / `cfg80211.ko` 来自 backports 6.18.67。不要用内核树里的 `net/mac80211` 头文件或默认 `Module.symvers` 编译本驱动，否则符号解析会失败。

板级硬件事实：

- SDIO 设备挂在 `&mmc1`（控制器 `1c10000.mmc`），4-bit，`non-removable`，子节点 `wifi@1`（function 1）。
- 板上实际枚举路径为 `/sys/bus/sdio/devices/mmc0:0001:1`（Linux host 编号，DT 节点 `mmc@1c10000/wifi@1`）。
- SDIO ID：`0x024c:0xF179`，厂商驱动 `driver_data = RTL8188F`。
- 实板芯片识别（必须在上电后读取）：`REG_SYS_CFG=0x10441523`，`type=normal`、`cut=B`、`vendor=SMIC`、`rf=1T1R`。未上电时读取可能得到误导值（如 `0x4415xxxx`/`cut=A` 或 `0`）。
- 固件：上游 `rtlwifi/rtl8188fufw.bin`（payload 20988 字节，ver `0x0004`）已在实板验证可下载；下载后 `MCUFWDL=0x070505c6`，`WINTINI_RDY` 置位。板上需手动放置到 `/lib/firmware/rtlwifi/`（OpenWrt 未启用固件包；由本驱动打包的固件镜像也可能自动加载 `rtl8189ftv` 但缺少该文件，需提前放入）。
- 本板 eFuse：物理内容仅 18 字节（两个 section，logical map 0x000–0x00f，`rtl_id=0x8129`），`0x11A` MAC 地址为 `0xff`，channel plan/tx power/crystal 字段为空；驱动按规则警告并回退随机 MAC，TX 功率使用默认值（CCK `0x22`、HT40 `0x27`），crystal cap 默认 `0x20`。
- SDIO RX/中断要点（M4 已验证）：
  - 本地寄存器：`SDIO_REG_HIMR=0x0014`、`HISR=0x0018`、`RX0_REQ_LEN=0x001C`（local device 0，偏移即 CMD52 地址）；HIMR 只需 `RX_REQUEST=BIT(0)`。
  - `sdio_claim_irq` 回调运行在 SDIO 核心线程中且 **host 已被 claim**，回调内不可调用会 `sdio_claim_host()` 的寄存器读写封装；驱动在回调中直接 CMD52 写 HIMR=0 屏蔽中断，再用 workqueue 在进程上下文读取 `RX0_REQ_LEN` / RX FIFO 并在结束时恢复 HIMR。
  - RX FIFO 通过 `WLAN_RX0FF_DEVICE_ID(7)`、`ftaddr=(7<<13)|(seq&3)` 读取；每次读取后 `seq++`；长度 `RND4`，大于 512 字节时按 512 字节块对齐读取（与厂商 `rtw_sdio_cmd53_align_size` 一致）。
  - RX 聚合：`REG_TRXDMA_CTRL(0x010C).BIT(2)`、`REG_RXDMA_AGG_PG_TH(0x0280)=0x010f`、`REG_RXDMA_MODE_CTRL(0x0290)` 置 `BIT(1)|(3<<2)`；单次 `RX0_REQ_LEN` 可包含多个 24 字节 descriptor 帧，按 `round_up(24 + drvinfo_sz + shift + pkt_len, 8)` 遍历。
  - 让硬件真正开始接收必须同时满足：`REG_CR(0x0100)` 置 `MACTXEN|MACRXEN`（BIT6|BIT7）、`REG_FPGA0_RF_MODE(0x0800)` 置 CCK/OFDM 使能（BIT24|BIT25）、`REG_RCR(0x0608)` 与 `REG_RXFLTMAP0/1/2` 配置允许管理帧；M3 最初遗漏了 MAC RX/TX 与 CCK/OFDM 位，M4 已补上。
  - 扫描/接口手动测试：驱动不自动创建 netdev，需 `iw phy "$phy" interface add wlan0 type managed` 后 `ip link set wlan0 up`。
- SDIO TX/STA 要点（M5 已验证）：
  - 40 字节 TX descriptor（`include/rtl8188f_xmit.h`）：`pkt_size` 为 802.11 负载长度，`offset=40`，置 `FIRST_SEG|LAST_SEG`，多播/广播置 `BMC`；SDIO 路径与厂商一致 **不置 `OWN` 位**。校验和为 `dword7` 低 16 位清零后对前 32 字节（16 个小端 u16）异或。
  - 队列映射：BE/BK→LOQ（SDIO device 6，页索引 2）、VI→MIQ（device 5，页索引 1）、VO/MGMT→HIQ（device 4，页索引 0）；descriptor `queue_sel` 用厂商 `QSLT_*` 值（BE=0、BK=2、VI=5、VO=7、MGMT=0x12）。
  - 速率：`USE_DRIVER_RATE|DISABLE_FB` + `TX_RATE`（HT MCS=`0x0c+idx`，传统速率取 `hw_value`）；`DATA_RATE_FB_LIMIT=0x1f`，管理帧回退 1 Mbps；HT short GI / CCK short preamble 通过 dword5 bit4 设置。
  - SDIO TX FIFO：`ftaddr=(device_id<<13)|((RND4(len)>>2)&0x1fff)`，长度大于 512 字节时按 512 字节向上取整后单次 CMD53 写入。
  - 页/OQT 流控：本地 `SDIO_REG_FREE_TXPG=0x20` 读 8 字节，偶数字节依次 HI/MID/LO/PUB；`AC_OQT_FREEPG=0x2a` 为 AC OQT 空闲计数；每帧所需页数 `DIV_ROUND_UP(skb->len,128)`。页不足时必须在 workqueue 中轮询/延迟重试，不能阻塞 `.tx` 原子上下文；本地寄存器 4 字节对齐访问可用 CMD53 加速。
  - STA 管理寄存器：`REG_MACID=0x610`（本机 MAC）、`REG_BSSID=0x618`、`REG_MSR=0x102`（linktype）、`REG_RESPONSE_RATE_SET=0x440`、`REG_INIRTS_RATE_SEL=0x480`、`REG_BCN_PSR_RPT=0x6a8`。
  - H2C：`REG_HMTFR=0x1cc`、`HMBOX_0=0x1d0`、`HMBOX_EXT0=0x1f0`，4 个 mailbox；媒体状态命令 `0x01`（厂商 MLME STA 使用 `BIT(0)|(H2C_MSR_ROLE_AP=2 << 4)`）、MACID 配置命令 `0x40`（`ramask` 来自 `supp_rates` 与 HT MCS `rx_mask`）。
  - WPA2 首期走 mac80211 软件加密（无 `.set_key`，descriptor `SEC_TYPE=0`）；必须提供 `.ampdu_action` 桩返回 `-EOPNOTSUPP`，否则 mac80211 会因缺少回调在 `ieee80211_start_tx_ba_session()` 中 WARN。
  - 当前 TX 完成为乐观 ACK 上报，未启用硬件 TX report，也不支持 AMPDU/AMSDU；吞吐与重传统计不代表真实空口情况。
- 供电 `reg_vcc3v3` 固定 3.3V，DTS 中没有独立的 WiFi reset/power GPIO。
- 芯片为 802.11n 1T1R 2.4 GHz，与 RTL8188FU 同代基带，差别主要是 SDIO 接口。

---

## 3. 硬性约束

1. **不要从零编写协议栈**：扫描、认证、关联、Beacon 管理、速率控制、聚合/重组等全部交给 `mac80211`。驱动只实现 `ieee80211_ops` 与硬件相关逻辑。
2. **不要移植厂商驱动框架**：不要引入 `core/`、`os_dep/`、`hal/hal_com.c`、WEXT、MP 模式、BT 共存、WoWLAN、MCC、TDLS、cfgvendor。只从厂商代码提取纯硬件寄存器操作序列与常量。
3. **不要每次改驱动都重编 OpenWrt 固件**：使用独立 `Makefile` 直接对目标内核树做外部模块编译，生成 `.ko` 后 `scp` + `insmod`。
4. **许可与归属**：参考 Linux 内核 GPL-2.0 代码（`rtl8xxxu`、`rtw88`、`rtlwifi`）和 Realtek GPL-2.0 厂商代码时，保留合规版权声明；不要引入来源不明或许可证不兼容的代码。
5. **不要编造硬件参数**：寄存器地址、位域、初始化表、eFuse 偏移、固件头格式必须来自厂商源码/内核源码，或通过板上读寄存器验证。拿不准就写清晰的 TODO 并说明待验证项。
6. **注意休眠上下文**：SDIO 读写会休眠；硬中断处理函数内不得直接访问 SDIO。使用线程化 IRQ（`request_threaded_irq` / `sdio_claim_irq`）和工作队列。
7. **小步可验证**：每次提交/修改应能独立编译，并按对应里程碑在板上验证。完成后更新 `README.md` 的项目状态与已验证事项。
8. **不要留下临时文件**：交叉编译产物、测试日志、临时脚本等如非用户要求，不应提交或残留在仓库；构建产物应能被 `make clean` 清理。
9. **Git 提交署名**：创建 git commit 时，在提交信息末尾添加以下 Co-authored-by 行（除非用户明确要求不包含）：

   ```text
   Co-authored-by: Copilot <223556219+Copilot@users.noreply.github.com>
   ```
10. **开发文档位置**：后续所有开发相关文档（设计说明、寄存器笔记、调试记录、测试报告、计划等）统一放在 `docs/` 目录下；根目录仅保留 `README.md` 与 `Agent.md`。
11. **源码按功能分目录**：驱动源码按 `core/`、`transport/sdio/`、`firmware/`、`platform/`、`wifi/mac80211/` 分层组织；新增代码放入对应功能目录，不要在仓库根目录堆放源文件。

---

## 4. 必须掌握的硬件细节

### 4.1 SDIO 寄存器与地址映射

厂商驱动通过伪地址高 16 位选择 SDIO Device ID（见 `hal/rtl8188f/sdio/sdio_ops.c`）：

| 伪地址前缀 | Device ID | 含义 |
| --- | --- | --- |
| `0x1025` | 0（`SDIO_LOCAL_DEVICE_ID`） | SDIO 本地寄存器（中断、电源） |
| `0x1026` | 8（`WLAN_IOREG_DEVICE_ID`） | WLAN MAC/BB/RF 寄存器 |
| `0x1031` | TX HIQ FIFO | 高优先级队列 |
| `0x1032` | TX MIQ FIFO | 中优先级队列 |
| `0x1033` | TX LOQ FIFO | 低优先级队列 |
| `0x1034` | RX0 FF FIFO | 接收缓冲读取 |

映射公式：`sdio_addr = (device_id << 13) | (offset & mask)`。`SDIO_LOCAL_BASE = 0x10250000`，local mask `0x0FFF`，IO reg mask `0x7FFF`。实现时集中封装 `rtl8189_read8/16/32`、`write8/16/32`、`readN/writeN`，不要在业务代码里直接散落 `sdio_readb` 调用。

SDIO 初始化参考 `os_dep/linux/sdio_intf.c`：`sdio_enable_func()`、`sdio_set_block_size(func, 512)`、`sdio_claim_irq()`。

### 4.2 固件

- 厂商内嵌固件：`../rtl8189ES_linux/hal/rtl8188f/hal8188f_fw.c`
  - `array_mp_8188f_fw_nic`：20306 字节（含 32 字节头），版本 `0x000e`，签名 `0x88F1`
  - 固件头：`RT_8188F_FIRMWARE_HDR`（`include/rtl8188f_hal.h`），判断 `(signature & 0xFFF0) == 0x88F0` 后跳过 32 字节。
- 上游 linux-firmware：`rtlwifi/rtl8188fufw.bin`（21020 字节，版本 `0x0004`），本机位于：
  `$HOME/projects/openwrt/build_dir/target-aarch64_cortex-a53_musl/linux-firmware-20261019/rtlwifi/rtl8188fufw.bin`
- OpenWrt 当前未启用 `CONFIG_PACKAGE_rtl8188fu-firmware`。测试可手动 `scp` 到板子 `/lib/firmware/rtlwifi/`，或在 OpenWrt 配置中启用该包。
- 下载流程参考 `rtl8188f_FirmwareDownload()`：
  1. 判断并复位正在运行的 8051（`REG_MCUFWDL` 的 `RAM_DL_SEL`）；
  2. `_FWDownloadEnable(TRUE)`；
  3. `_WriteFW()` 通过 CMD53 IO 写固件；
  4. 轮询 `FWDL_ChkSum_rpt`；
  5. `_FWFreeToGo()` 置 `MCUFWDL_RDY` 并等待 `WINTINI_RDY`；
  6. `_FWDownloadEnable(FALSE)`。
- 如果上游固件下载校验或启动失败，再考虑从厂商数组导出固件（保留 32 字节头，由驱动剥离），并记录固件版本差异。

### 4.3 初始化与射频

调用顺序必须遵循厂商流程（`hal/rtl8188f/sdio/sdio_halinit.c:rtl8188fs_hal_init()`）：

1. 上电序列：`rtl8188F_power_on_flow`（`Hal8188FPwrSeq.c`），解析器可参考 `hal/HalPwrSeqCmd.c` 简化实现。
2. 固件下载并确认 MCU ready。
3. eFuse 读取（逻辑映射 512 字节，`EFUSE_MAP_LEN_8188F`；寄存器 `REG_EFUSE_CTRL = 0x0030`、`REG_EFUSE_TEST = 0x0034`）：MAC 地址、RF 类型、TX 功率、crystal cap 等。
4. MAC 表：`array_mp_8188f_mac_reg`（`hal/phydm/rtl8188f/halhwimg8188f_mac.c`）。
5. BB 表：`array_mp_8188f_phy_reg`、`array_mp_8188f_agc_tab`（`halhwimg8188f_bb.c`）。
6. RF 表：`array_mp_8188f_radioa`（`halhwimg8188f_rf.c`）。
7. LLT 表初始化、TX 队列边界/优先级/页分配（`rtl8188f_InitLLTTable()` 等）。
8. 使能中断。

信道与功率：

- 信道切换：`phy_SwChnl8188F()`（`hal/rtl8188f/rtl8188f_phycfg.c`），同时参考 `rtl8xxxu/8188f.c:rtl8188fu_config_channel()`、`rtl8188f_spur_calibration()`（2400/2440/2480 MHz spur）。
- 发射功率：`PHY_SetTxPowerLevel8188F()`，以及 `rtl8xxxu/8188f.c:rtl8188f_set_tx_power()`。
- 晶振/LC 校准：`rtl8188f_set_crystal_cap()`、`rtl8188f_phy_lc_calibrate()`。

### 4.4 TX / RX 描述符

- TX descriptor：**40 字节**（`TXDESC_SIZE 40`、`TXDESC_OFFSET 40`），位域见 `../rtl8189ES_linux/include/rtl8188f_xmit.h`：
  - DWORD0：`PKT_SIZE[15:0]`、`OFFSET[23:16]`、`BMC`、`LAST_SEG`、`FIRST_SEG`、`OWN`
  - DWORD1：`MACID[6:0]`、`QUEUE_SEL[12:8]`、`RATE_ID[20:16]`、`SEC_TYPE[23:22]`、`PKT_OFFSET[28:24]`
  - 后续 DWORD 含 `PAID`、聚合、重传、RTS/CTS/NAV 等，首期可保持安全默认值。
- RX status descriptor：**24 字节**，位域见同一头文件中的 `GET_RX_STATUS_DESC_*_8188F`：`PKT_LEN[13:0]`、`DRVINFO_SIZE[19:16]`、`SECURITY[22:20]`、`QOS`、`RX_RATE[6:0]`、`BW[5:4]`、`CRC32`/`ICV`、`RXID_MATCH` 等。
- RX 缓冲读取参考 `sdio_ops.c:sd_recv_rxfifo()` / `sd_recv()` / `sd_int_hdl()`；注意读取长度 4 字节对齐（`RND4`）以及 `RX_DMA_SIZE_8188F = 0x4000`。
- 同时注意固件上报的 C2H 事件（如 LPS、TX report），不要把 C2H 当普通 802.11 帧上交。

### 4.5 mac80211 接口建议

首期实现最小 `ieee80211_ops`：

- `start` / `stop`：完整的硬件初始化与卸载、固件加载、中断开关。
- `tx`：把 `skb` 写入 SDIO TX FIFO，返回 `NETDEV_TX_OK`，注意停止队列/唤醒队列的流控。
- `add_interface` / `remove_interface`：记录 vif 类型、BSSID/SSID、MACID/CAM 映射。
- `config`：信道切换（11a/b/g/n 能力映射到 `hw->wiphy->bands`）、监听/空闲状态。
- `bss_info_changed`：Beacon、关联状态、基本速率等。
- `sta_add` / `sta_remove` / `sta_state`：STA/AP 模式 MACID 管理。
- `set_key` / `set_default_key`：CAM 密钥配置；若初期未实现硬件加密，需确认 mac80211 回退到软件加密并与厂商硬件路径行为一致。
- `configure_filter`：RX 过滤（管理帧、控制帧、多播等）。
- `ampdu_action`：首期可不启用聚合，用 `IEEE80211_HW_SUPPORTS_HT_CCK_RATES` / `max_ht_ampdu` 能力限制，或按需实现。
- `sw_scan_start` / `sw_scan_complete`（或 `hw_scan`，优先选择简单可靠的 sw scan）。
- 能力标志：首期建议 `IEEE80211_HW_SIGNAL_DBM`、`IEEE80211_HW_SUPPORTS_PS` 暂不启用省电，按验证结果逐步开启。

所有硬件操作应通过小型 HAL 层完成，保持 `mac80211` 回调简短，避免在回调中长时间忙等。

### 4.6 外部设计参考

实现 SDIO 总线层与 WiFi/mac80211 框架时，优先参考以下项目（借鉴设计思路，不复制许可证不兼容的代码）：

| 参考 | 位置 | 用途 |
| --- | --- | --- |
| Linux `btmrvl_sdio.c` | 内核树 `drivers/bluetooth/btmrvl_sdio.c`；<https://github.com/torvalds/linux/blob/master/drivers/bluetooth/btmrvl_sdio.c> | SDIO probe/enable、block size、中断注册、寄存器读写封装、固件下载流程 |
| SiliconLabs `linux-sdio-driver` | <https://github.com/SiliconLabs/linux-sdio-driver> | 简洁的 Linux SDIO 驱动骨架、缓冲与并发处理范例 |
| OpenWrt `mt76` | `$HOME/projects/openwrt/package/kernel/mt76/`；<https://github.com/openwrt/mt76> | `mac80211` 驱动整体设计：固件/MCU、队列、聚合、STA/AP、SDIO 设备实现 |

---

## 5. 推荐目录结构与实现顺序

M0 已创建基础骨架，后续按职责扩展为如下结构：

```text
rtl8189ftv-mac80211/
├── Agent.md
├── README.md
├── docs/                          # 开发相关文档
├── Makefile                       # 外部模块构建 + clean
├── Kbuild
├── core/
│   ├── rtl8189ftv.h               # 公共结构、常量、声明
│   └── rtl8189ftv_core.c          # 模块入口与核心生命周期
├── transport/
│   └── sdio/
│       ├── rtl8189ftv_sdio.h
│       └── rtl8189ftv_sdio.c      # SDIO probe/remove、寄存器/FIFO、中断
├── firmware/
│   └── rtl8189ftv_fw.c            # 固件请求、下载、MCU ready
├── platform/
│   ├── rtl8189ftv_pwrseq.c        # 上下电序列
│   ├── rtl8189ftv_efuse.c         # eFuse 读取与解析
│   ├── rtl8189ftv_mac.c           # MAC 初始化、LLT、队列、CAM
│   └── rtl8189ftv_phy.c           # BB/RF 初始化表、信道、功率、校准
└── wifi/
    └── mac80211/
        ├── rtl8189ftv_ops.c       # ieee80211_ops
        ├── rtl8189ftv_tx.c        # TX 描述符与发送
        └── rtl8189ftv_rx.c        # RX 中断/工作队列与描述符解析
```

实现顺序（每步先在板上验证再进入下一步）：

1. **M0 构建骨架**
   - 编写 `Makefile` / `Kbuild`，空模块可编译。
   - 板上 `insmod` / `rmmod` 成功，`dmesg` 无异常。
2. **M1 SDIO 枚举与寄存器读写**
   - `sdio_register_driver`，匹配 `SDIO_DEVICE(0x024c, 0xF179)`。
   - `sdio_enable_func`、`sdio_set_block_size(512)`。
   - 实现寄存器读写；读取芯片版本/ID 寄存器并验证与 8188F 一致。
3. **M2 上电与固件下载**
   - 实现上电序列；请求固件；完成下载、校验和、`WINTINI_RDY` 轮询。
   - 失败时打印明确阶段与寄存器值，不能整体超时无提示。
4. **M3 eFuse + MAC/BB/RF + 信道（已完成）**
   - 解析 MAC 地址与 RF 类型，注册 `ieee80211_hw` 并设置 2.4 GHz 频段。
   - 移植初始化表、信道切换、功率设置、校准。
   - LLT 与 SDIO 队列初始化。
   - `iw phy` 能看到正确的频段/信道能力；monitor 接口信道切换读回正确。
5. **M4 RX 路径（已完成）**
   - 中断 -> 线程/工作队列 -> 读取 RX FIFO -> 解析 RX status -> `ieee80211_rx_irqsafe()`。
   - 已实现 RX 过滤、C2H 分流与 `sw_scan_start` / `sw_scan_complete`；`iw dev wlan0 scan` 可发现 20+ 个 BSS。
6. **M5 TX 路径与 STA 模式（已完成）**
   - 实现 TX descriptor 填充、队列选择、页/OQT 流控、H2C 与 STA 管理；软件加密。
   - 实板扫描、WPA2 关联、DHCP、ping、iperf3 双向验证通过；接口 up 时 `rmmod` 无 WARN/oops。
7. **M6 AP 模式与加密**
   - 接口类型支持 AP；`bss_info_changed` Beacon 配置；CAM 密钥。
   - hostapd 启动，客户端关联与数据转发。
8. **M7 稳定性**
   - 卸载/重载、连续扫描、吞吐、长稳；修复内存/队列泄漏。
   - 通过内核 `checkpatch.pl` 检查（若可用）。

---

## 6. 编译命令

每次修改后执行（路径已核实）：

```sh
OPENWRT=$HOME/projects/openwrt
KDIR=$OPENWRT/build_dir/target-aarch64_cortex-a53_musl/linux-sunxi_cortexa53/linux-6.12.122
STAGING=$OPENWRT/staging_dir/target-aarch64_cortex-a53_musl
TOOLCHAIN=$OPENWRT/staging_dir/toolchain-aarch64_cortex-a53_gcc-14.3.0_musl/bin
SYMVERS=$OPENWRT/build_dir/target-aarch64_cortex-a53_musl/linux-sunxi_cortexa53/symvers/mac80211.symvers

make -C $KDIR \
  ARCH=arm64 \
  CROSS_COMPILE=$TOOLCHAIN/aarch64-openwrt-linux-musl- \
  M=$PWD \
  NOSTDINC_FLAGS="-nostdinc -isystem $($TOOLCHAIN/aarch64-openwrt-linux-musl-gcc -print-file-name=include) \
    -I$STAGING/usr/include/mac80211-backport \
    -I$STAGING/usr/include/mac80211-backport/uapi \
    -I$STAGING/usr/include/mac80211 \
    -I$STAGING/usr/include/mac80211/uapi \
    -include backport/backport.h" \
  KBUILD_EXTRA_SYMBOLS=$SYMVERS \
  modules
```

若把这些参数写入项目 `Makefile`，则日常只需：

```sh
make
make clean
```

构建产物应放在项目目录内（如 `rtl8189ftv.ko`），方便直接 `scp`。

检查模块符号与 vermagic（构建机上）：

```sh
$TOOLCHAIN/aarch64-openwrt-linux-musl-objdump -h rtl8189ftv.ko | head
strings rtl8189ftv.ko | grep -E 'vermagic|depends'
modinfo rtl8189ftv.ko 2>/dev/null || true
```

如果 `modpost` 报 `Unknown symbol ieee80211_alloc_hw` 等，优先检查：

- 是否设置了 `KBUILD_EXTRA_SYMBOLS=$SYMVERS`；
- 头文件是否来自 `staging_dir/.../usr/include/mac80211*` 且包含 `-include backport/backport.h`；
- 是否误用了内核树里的 `net/mac80211` 头文件。

---

## 7. 板上测试与验证

### 7.1 部署

```sh
# 开发板通过网线直连，LAN IP 为 192.168.1.1
# OpenWrt Dropbear 通常没有 sftp-server，OpenSSH 9+ 需用 -O 走传统 scp 协议
scp -O rtl8189ftv.ko root@192.168.1.1:/tmp/
# 仅首次或更新固件时需要：
scp -O rtl8188fufw.bin root@192.168.1.1:/lib/firmware/rtlwifi/
```

### 7.2 禁用旧驱动并加载

在开发板上：

```sh
lsmod | grep 8189
rmmod 8189fs 2>/dev/null || true
lsmod | grep -E 'mac80211|cfg80211'
insmod /tmp/rtl8189ftv.ko
dmesg | tail -100
```

如果提示依赖缺失或设备仍被占用：

- 确认 `/lib/modules/6.12.122` 下存在 `cfg80211.ko`、`mac80211.ko`（OpenWrt 已安装 `kmod-mac80211`）；
- 确认厂商模块 `8189fs` 已卸载且未自动重新加载；
- 确认 SDIO 设备已被 `mmc1` 枚举（`dmesg | grep -i mmc`）。

### 7.3 功能验证

```sh
iw dev
iw phy
ip link set wlan0 up
iw dev wlan0 scan | head -50
```

按里程碑逐项检查：

- **M1**：寄存器读回值与预期一致；重点看 `dmesg` 与 `/sys/bus/sdio/devices`。
- **M2**：`dmesg` 打印固件版本、下载成功、`WINTINI_RDY`。
- **M3**：`iw phy` 展示 2.4 GHz 信道与 HT 能力；本板 eFuse 无 MAC 时打印警告并回退随机地址；可添加 monitor 接口切换 1/11/6 并检查 `RF_MODE_AG` 读回值。
- **M4**：`iw dev wlan0 scan` 能列出周边 AP；可加载 `debug=3` 观察 RX/IRQ 日志。
- **M5**：`wpa_supplicant` 关联成功，`udhcpc` 获取 IP，`ping` 网关，`iperf3` 双向打流；可加载 `debug=7`（bit2）观察 TX 描述符/队列/关联日志。
- **M6**：`hostapd` 启动，客户端关联并获取 IP。

测试结束后检查：

```sh
dmesg | tail -100
rmmod rtl8189ftv
insmod /tmp/rtl8189ftv.ko
```

重复加载/卸载至少 5 次，不应出现 oops、内存泄漏警告或队列卡死。

---

## 8. 已知陷阱

1. **mac80211 版本错配**：OpenWrt 用 backports 6.18.67，不是内核 6.12.122 自带版本。API 结构体、能力标志和头文件路径都以 backports 为准；不要直接复制内核 6.12 的 `mac80211.h` 用法而不验证。
2. **固件版本差异**：厂商内嵌固件（v0x000e，20306 字节）与上游 `rtl8188fufw.bin`（v0x0004，21020 字节）不同。上游驱动 `rtl8xxxu` 使用上游固件，但 RTL8189FTV 为 SDIO 变体，需实板验证；不要假设二者完全等价。
3. **固件头与边界**：下载前必须检测并剥离 32 字节头；不能把整个数组直接下载。
4. **描述符大小/偏移**：8188F 的 TX descriptor 是 40 字节，RX status 是 24 字节，均小端位域；不要误用 8188E 的 32 字节或 8822 的 48 字节布局。
5. **SDIO 地址空间**：寄存器访问走 `0x1026`（IOREG），本地控制寄存器走 `0x1025`，TX/RX FIFO 分别走 `0x1031`–`0x1034`；地址转换错误通常表现为读回 `0xffffffff`/超时。
6. **中断上下文不能休眠**：SDIO 收发涉及等待与锁，必须在进程上下文/工作队列中完成。
7. **不要在所有测试中保留厂商驱动**：`8189fs` 与 `rtl8189ftv` 会同时匹配 `0x024c:0xF179`，必须先卸载旧驱动。
8. **eFuse 可能未烧录或内容异常**：需要合理处理 MAC 地址无效的情况（使用随机 MAC 或提示用户），但不要硬编码固定 MAC 作为正式逻辑。
9. **不要在原子上下文休眠**：不要在 `ieee80211_ops` 原子回调中长时间 `msleep` 或等待；`config`、`bss_info_changed` 等通常可在可睡眠上下文，但 `tx` 可能来自原子上下文，硬件发送应避免阻塞等待。
10. **构建产物清理**：不要把 `.ko`、`.o`、`.cmd`、`.mod.c` 等提交进仓库；`make clean` 必须清理干净。
11. **不要改动 OpenWrt 与厂商目录**：需要固件时复制到板上或让用户修改 OpenWrt 配置，不要擅自改 `../rtl8189ES_linux` 或 `$HOME/projects/openwrt`。
12. **性能与稳定性优先级**：首期先保证正确性，再启用 AMPDU、省电、硬件加密卸载等优化；不要一开始就打开未验证的 offload。
13. **TX 页流控与上下文**：`.tx` 可能在原子上下文执行，不能直接休眠等待 TX 页；页/OQT 不足时入队后由 workqueue 轮询/延迟重试。本地 `FREE_TXPG`/`HISR` 等长于 4 字节的对齐访问走 CMD53 可避免 CMD52 逐字节读取造成明显轮询开销。
14. **手动测试与 netifd 冲突**：若板端 `/etc/config/wireless` 存在 `radio0` 且驱动开机自动加载，OpenWrt `netifd`/`wifi-scripts` 可能自动创建/移除 `wlan0` 并报 `Not supported (-95)`；手动 `iw ... interface add wlan0` 前可临时 `uci set wireless.radio0.disabled=1 && uci commit wireless && wifi reload`，测试完成后恢复配置。
15. **2.4 GHz 环境干扰**：实测同一驱动在拥挤信道（信道 9）吞吐明显低于干净信道（信道 13）；验证吞吐时记录 AP 信道/带宽/信号，并优先使用可控的干净信道进行对比。

---

## 9. 完成标准

一个里程碑/任务完成必须同时满足：

- 代码可在上述交叉编译命令下无错误编译（无新增 warning 更佳）；
- 在 Orange Pi Zero Plus 实板上完成对应验证步骤，且 `dmesg` 无异常 oops/WARN；
- 卸载与重新加载正常；
- 更新 `README.md` 中状态/里程碑说明（如有行为或构建方式变化）；
- 不包含无关修改与临时文件。

遇到无法从源码确定且实板也无法立即验证的硬件细节时，停止猜测：在代码中标注 `TODO`，在回复中说明阻塞点、已确认的事实与下一步验证方法。
