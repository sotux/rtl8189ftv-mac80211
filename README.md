# rtl8189ftv-mac80211

面向 **Orange Pi Zero Plus（Allwinner H5）** 板载 **Realtek RTL8189FTV（SDIO）** 的原生 Linux `mac80211` 驱动项目。

本项目的目标是用一个可独立编译、可热加载的 Out-of-Tree 内核模块，替换 Realtek 专有驱动 `rtl8189fs`（源码位于 [`../rtl8189ES_linux`](../rtl8189ES_linux)）。驱动只负责硬件相关部分，802.11 状态机、扫描、认证、关联、速率控制等交给内核 `mac80211` 子系统完成。

> 当前状态：**M0–M8 及 M9（AP 吞吐修复、现代加密兼容）已完成**——在 M8 AMPDU/硬件 TX report 基础上，M9 修复了导致 AP 吞吐极差的 SDIO/TX/RX 关键问题：TX 描述符不再对单播数据设置 `DISABLE_FB`，默认使用 mac80211 `minstrel_ht` 软件速率控制并正确填写 `USE_DRIVER_RATE`/`TX_RATE`/`SGI`/`RATE_ID`；SDIO TX 支持多帧聚合与 `rtl->wq` 高优先级工作队列；修正 `conf_tx` EDCA AIFS 时间编码与短/长 slot 重算；修复 RX 路径 `RX0_REQ_LEN` 读取与 C2H 描述符不携带 drvinfo/shift 的解析问题（后续 SDIO RX 中断/CMD53 优化见下）。A-MSDU/`SUPPORT_FAST_XMIT` 在 AP 实测中丢包偏高，M9 默认不再启用（仅保留 `SIGNAL_DBM` + `AMPDU_AGGREGATION`）。实板 AP 模式测试（主机内置 `wlp0s20f3`，1 m 左右，信道 11，拥挤 2.4 GHz 环境）双向 TCP 约 14–27 Mbps（较修复前板→主机约 0.9–1 Mbps 提升 15–20 倍），UDP 板→主机约 22 Mbps 且 0% 丢包；RX `drop=0 / invalid=0`，WPA2-CCMP，AP 运行中热卸载无 WARN/oops；`make clean && make` 无 warning/error，`checkpatch.pl` 通过。测试详情见 [docs/m9-test-report.md](./docs/m9-test-report.md)、[docs/m8-test-report.md](./docs/m8-test-report.md) 与 [docs/m7-test-report.md](./docs/m7-test-report.md)。当前仍不启用 AP/STA 省电、LED/电源管理；本板 eFuse 严重不完整（仅 18 字节物理数据、`0x11A` MAC 为 `0xff`），驱动在 eFuse MAC 无效时读取 U-Boot 通过 `local-mac-address` 传入的 DT MAC（本板为 `12:01:36:7c:3a:04`，由 H5 SID 经 U-Boot CRC32 生成），仅在 DT MAC 也不可用时才回退随机 MAC；crystal cap/TX 功率使用默认值。加密兼容性方面，驱动支持 WPA2/WPA3-SAE/OWE/过渡模式与 802.11w MFP，CCMP 数据走硬件 CAM，BIP 及 CCMP-256/GCMP/GCMP-256 回退 mac80211 软件（H5 AES/CCM/GCM/CMAC CE 加速）。
>
> 2026-12-22 进一步以 Realtek 2023 年 `v5.15.6`（`rtl8189FS_linux_v5.15.6-11-g51d21ab4e.20230207`）为参考同步了 SDIO 专用 MAC/BB/RF 初始化表、RF 带宽寄存器、spur/notch 校准、Beacon/Secondary CCA/MAC 寄存器、无效 eFuse 默认 TX 功率和 H2C 速率控制标志（`DISPT|DISRA`）。最新 NIC 固件已保存为仓库内 `firmware/rtl8189ftv_fw.bin`（v15.2，20874 字节），驱动优先加载 `rtlwifi/rtl8189ftv_fw.bin` 并回退 `rtlwifi/rtl8188fufw.bin`；实板 AP 验证显示固件下载成功、`survey` 正常，HT20 原始 TCP 吞吐约 22 Mbps（板→主机）/31 Mbps（主机→板）。该参考源码的详细阅读摘要（固件/eFuse/SDIO/TX-RX 描述符/PHY 校准/寄存器速查）见 [docs/vendor-v5.15.6-reference.md](./docs/vendor-v5.15.6-reference.md)。
>
> 2026-12-23 TX 吞吐优化：`minstrel_ht` 速率反馈改为自适应 SPE_RPT 采样（未到最高率 2 ms、稳定 MCS7+SGI+HT40/HT20 后 25 ms），整批同 report ID + `ampdu_len` 权重 status 并对固件 report 延迟/ID 错配回退；批处理仅聚合 `AGG_ENABLE=1` 且参数一致的帧；无已关联非 HT STA 时 HT 数据帧省略 CTS-to-self（legacy/管理帧和混合客户端仍保护）。HT40 信道 6 / WPA3 实板：board→host UDP 73.1 Mbps、TCP receiver 63.2 Mbps（sender 66.2），host→board UDP 86.3 Mbps、TCP receiver 69.5 Mbps，0 丢包；SDIO mmc0 50 MHz 4-bit high-speed。详见 `docs/software-rate-control-plan.md` 第 8.4 节。
>
> 2026-12-22 SDIO RX 路径优化：`HISR` 与 `RX0_REQ_LEN` 改为单次 8 字节 CMD53 读取，`RX0_REQ_LEN` 改为单次 4 字节 CMD53 读取（不再依赖 CMD52 低字节为 0 的 workaround）；SDIO IRQ 在调度 `rx_work` 前屏蔽 `HIMR.RX_REQUEST`，worker 排空 RX FIFO 后再恢复，避免卡 DAT1 持续有效导致 `ksdioirqd` 忙等/中断风暴。实板验证 `mmc1` 为 50 MHz 4-bit high-speed（理论 200 Mbps），HT20 MCS7 链路下 UDP 约 29/25 Mbps（0% 丢包）、TCP 约 24/20–22 Mbps，OpenWrt 页面显示的 65/72 Mbps 是 802.11 PHY 速率而非 SDIO 速率；RX `drop=0`，`checkpatch` 通过。
>
> 2026-12-22 HT40 与稳定性修复：
> - 修复 RF `0x18`（`RF_CHNLBW/MODE_AG`）写入：不能直接写 `center|BW` 覆盖 bits14..12 的预校准值，必须读-改-写保留高位；本板读回 HT20 为 `0x7c06`、HT40（主信道 6、中心 8）为 `0x7408`。关于 spur/notch 和 TX 功率用主信道还是中心信道，两个参考实现不同：v5.15.6 厂商 `set_channel_bwmode()` 把 `center_ch` 传给 HAL，因此其 `phy_SwChnl8188F()`（RF 0x18 + spur/notch）和 TX 功率分组均按**中心信道**；主线 `rtl8xxxu/8188f.c` 则用**主信道**做 spur/TX power、最后才把 RF 0x18 写成中心信道。当前驱动沿用 `rtl8xxxu` 顺序（主信道 spur/功率，最终 RF 中心信道）；两种顺序对信道 6 HT40（中心 8）会影响 spur notch 和功率组，详见 [docs/vendor-v5.15.6-reference.md](./docs/vendor-v5.15.6-reference.md) 7.1/14.2 节，后续需实板 A/B 验证。
> - 移植 v5.15.6 的 8188F path-A TX/RX IQK，`ops_start()` 首次启动时执行并打印结果（本板 `candidate=0`，TX `0x109→0x2`，RX `0xf3→0x3`）。
> - 验证过关闭 H2C `DISPT|DISRA` 改由固件 RA 选速：固件 RA 在干扰下会退化到低 MCS/6 Mbps legacy，HT20/HT40 吞吐反而下降；已保留 mac80211 `minstrel_ht` + `USE_DRIVER_RATE` 方案。
> - 修复 OpenWrt 无线配置：本板 `1c10000.mmc` 与 `1c0f000.mmc` 的 `mmcN` 编号会随 probe 顺序互换，`/etc/config/wireless` 写死 `option path .../mmcN...` 会导致重启后找不到 radio 并自动生成重复 `radio1`。改用 `option macaddr '12:01:36:7c:3a:04'`（删除 `path` 和重复 `radio1`）后由 `find_phy`/`radio_exists` 稳定匹配。
> - 最终实测（Orange Pi Zero Plus AP、`sae-compat`、信道 6）：HT40 UDP 板→主机约 15.4 Mbps、主机→板约 10.7 Mbps（丢包 0.5–2.8%），TCP 双向约 11–16 Mbps，仍偶发 1 s TCP 0 速率；这是 2.4 GHz 拥挤/OBSS 重传导致 TCP backoff，非驱动崩溃。`iw survey dump` 实测邻近 HT40 BSS 使 2427/2447 MHz 等副信道占用达 80–86% 时 HT40 会明显劣化（40 MHz 需主/副 20 MHz 同时空闲），本环境建议优先 HT20（TCP 约 13–22 Mbps、ping 约 5–15 ms）。
> - 注意：`debug=4`（`DEBUG_TX`）在 AP 启动或流量期间会逐帧刷 printk，串口控制台阻塞可能触发看门狗重启；诊断前先 `dmesg -n 1` 或使用计数器。
>
> 后续所有实现与验证约定见 [Agent.md](./Agent.md)，详细计划见 [docs/implementation-plan.md](./docs/implementation-plan.md)。

---

## 1. 目标与非目标

### 目标

- 提供原生 `mac80211` 驱动（SoftMAC 架构），注册标准 `ieee80211_ops`。
- 支持 RTL8189FTV / RTL8188F SDIO 芯片的：
  - SDIO 枚举、寄存器读写、中断处理；
  - 固件加载与 8051 MCU 启动；
  - MAC / BB（基带）/ RF（射频）初始化与校准；
  - eFuse 读取与 MAC 地址、RF 类型、发射功率参数解析；
  - 信道切换、发射功率设置、密钥配置；
  - TX / RX 数据路径与 802.11 帧收发。
- 在 OpenWrt `openwrt-25.12.7-cust` 分支（Linux 6.12.122 + mac80211 backports 6.18.67）上以 `insmod` / `rmmod` 方式快速迭代。
- 最终支持 STA 与 AP 模式，并能通过 `iw`、`wpa_supplicant`、`hostapd` 正常工作。

### 非目标（首期不做）

- 不移植 Realtek 专有协议栈（`core/`、`os_dep/` 中的 MLME、WEXT、ioctl、MP 工具）。
- 不追求厂商私有特性：BT 共存、WoWLAN、TDLS、MCC、厂商私有 ioctl / cfgvendor 等。
- 不从零编写 802.11 管理帧处理逻辑，全部复用 `mac80211`。

---

## 2. 硬件与平台

| 项目 | 值 |
| --- | --- |
| 开发板 | Xunlong Orange Pi Zero Plus |
| SoC | Allwinner H5（`sun50i-h5`，ARM64 Cortex-A53） |
| 无线芯片 | Realtek RTL8189FTV（与 RTL8188F / RTL8188FU 同代基带，802.11n 1T1R 2.4 GHz） |
| 总线 | SDIO，4-bit，连接到 `mmc1` |
| SDIO ID | `0x024c:0xF179`（厂商驱动中映射为 `RTL8188F`） |
| 设备树节点 | `&mmc1`（控制器 `1c10000.mmc`）下 `wifi@1`，`non-removable`，`vmmc-supply = <&reg_vcc3v3>`；Linux 上实际枚举为 `/sys/bus/sdio/devices/mmc0:0001:1` |
| 调试网络 | 主机与开发板通过板载以太网（`&emac`，RGMII）网线直连；开发板运行 OpenWrt 25.12.7，LAN 口 IP `192.168.1.1`，可直接 `ssh root@192.168.1.1` 连接；串口 `uart0` 115200 8N1 可选 |
| 目标系统 | OpenWrt 分支 `openwrt-25.12.7-cust`，Linux `6.12.122`，`sunxi/cortexa53`，profile `DEVICE_xunlong_orangepi-zero-plus` |

设备树片段（OpenWrt 内核树中的 `sun50i-h5-orangepi-zero-plus.dts`）：

```dts
&mmc1 {
	vmmc-supply = <&reg_vcc3v3>;
	bus-width = <4>;
	non-removable;
	status = "okay";

	rtl8189ftv: wifi@1 {
		reg = <1>;
	};
};
```

板子上电后 `mmc1` 控制器会自动枚举 SDIO 设备；驱动以 `sdio_register_driver()` 注册后即可在 `probe()` 中拿到 function 1。

---

## 3. 驱动架构

```text
                 +-----------------------------+
                 |          mac80211           |
                 | scan / auth / assoc / rate  |
                 +--------------+--------------+
                                | ieee80211_ops
                 +--------------v--------------+
                 |    rtl8189ftv-mac80211      |
                 |  +-----------------------+  |
                 |  |  core: probe / start / |  |
                 |  |  stop / config / key   |  |
                 |  +-----------+-----------+  |
                 |              |              |
                 |  +-----------v-----------+  |
                 |  | TX / RX descriptor    |  |
                 |  | queue / SDIO datapath |  |
                 |  +-----------+-----------+  |
                 |              |              |
                 |  +-----------v-----------+  |
                 |  | HAL: fw / MAC / BB/RF |  |
                 |  | efuse / power sequence|  |
                 |  +-----------+-----------+  |
                 +--------------+--------------+
                                | SDIO CMD52 / CMD53
                 +--------------v--------------+
                 |      RTL8189FTV hardware     |
                 +-----------------------------+
```

### 3.1 SDIO 访问模型

RTL8188F 系列使用“伪地址”映射到 SDIO function 1 的不同设备 ID：

| 伪地址前缀 | SDIO Device ID | 用途 |
| --- | --- | --- |
| `0x1025xxxx` | `SDIO_LOCAL_DEVICE_ID (0)` | SDIO 本地寄存器（如中断、电源控制） |
| `0x1026xxxx` | `WLAN_IOREG_DEVICE_ID (8)` | WLAN MAC/BB/RF 寄存器 |
| `0x1031xxxx` | `WLAN_TX_HIQ_DEVICE_ID` | 高优先级 TX FIFO |
| `0x1032xxxx` | `WLAN_TX_MIQ_DEVICE_ID` | 中优先级 TX FIFO |
| `0x1033xxxx` | `WLAN_TX_LOQ_DEVICE_ID` | 低优先级 TX FIFO |
| `0x1034xxxx` | `WLAN_RX0FF_DEVICE_ID` | RX FIFO 读取 |

地址转换后为 `(device_id << 13) | offset`。单个寄存器访问可用 CMD52，批量寄存器表/固件/数据包访问使用 CMD53。厂商实现见 `hal/rtl8188f/sdio/sdio_ops.c`（`_cvrt2ftaddr()`、`HalSdioGetCmdAddr8188FSdio()`、`sdio_read_port()`、`sdio_write_port()`）。

### 3.2 数据路径

- **TX**：`mac80211` 交付 `sk_buff` -> 预留并填充 **40 字节 TX descriptor** -> 按 AC 选择 HIQ/MIQ/LOQ（Beacon 使用 `queue_sel=0x10` 进入 HIQ）-> workqueue 将同 AC/同 MACID 的最多 16 帧、15 KiB 数据按 8 字节对齐打包后一次 CMD53 写入 TX FIFO（`TX_BUF_SIZE=20480`，首帧 `agg_num=k` 并重算 checksum）。单播数据由 mac80211 `minstrel_ht` 选速：描述符置 `USE_DRIVER_RATE[8]`、`TX_RATE[6:0]`（legacy 0–11 / HT MCS 12+MCS）、短 GI/CCK short preamble、`RATE_ID[20:16]`（BGN 20M 1SS=3），**不要设置 `DISABLE_FB`**（实测置位会导致 TX 完成/页回收周期性停顿，吞吐降到 5 Mbps 以下）。AP 组播/广播、管理帧、EAPOL/ARP 等特殊帧固定 1 Mbps；TID 会话 operational 的 QoS 单播帧置 `AGG_ENABLE[12]`、`AMPDU_DENSITY[22:20]` 与 `MAX_AGG_NUM[21:17]=0x1f`，其余置 `AGG_BREAK[16]`。硬件加密时填写 `SEC_TYPE[23:22]`（WEP/TKIP=1、CCMP=3），AP 组播/广播使用组密钥时置 `EN_DESC_ID[21]` 并将 `MACID` 指向 CAM 索引。未聚合且带 `IEEE80211_TX_CTL_REQ_TX_STATUS` 的单播帧置 `SPE_RPT[19]` 与 `SW_DEFINE` 报告 ID，由硬件 `C2H_CCX_TX_RPT` 回传 ACK/失败状态。默认不启用 `TX_AMSDU`/`SUPPORTS_AMSDU_IN_AMPDU`/`SUPPORT_FAST_XMIT`（AP 模式下 A-MSDU 丢包偏高，M9 已移除）。
- **RX**：SDIO 中断回调（host 已 claim）用单次 8 字节 CMD53 读取 `HISR`+`RX0_REQ_LEN`，清除需要的 HISR 状态位；若存在 RX 请求，则先把 `HIMR` 低字节写 0 屏蔽 `RX_REQUEST`，再调度高优先级 `rx_work`。worker 用 4 字节 CMD53 轮询 `RX0_REQ_LEN`（不再需要 CMD52 低字节为 0 的特殊处理），通过 CMD53 读取 RX0 FIFO，排空后重新写回 `HIMR=RX_REQUEST`，既避免 `ksdioirqd` 在 FIFO 未排空时反复触发（DAT1 仍有效），又把每轮中断/长度的 10 余次 CMD52 降为 1–2 次 CMD53。随后逐条解析 **24 字节 RX status descriptor**（`rpt_sel=1` 的 C2H 描述符不含 drvinfo/shift，需只按 `pkt_len` 前进），剥离 descriptor/driver info 后通过 `ieee80211_rx_irqsafe()` 上交 `mac80211`。RX status `security` 非零且 `swdec=0` 时上报 `RX_FLAG_DECRYPTED`（硬件已解密）；`rpt_sel=1` 的 C2H 报文交给 `rtl8189ftv_tx_report_c2h()`，不上交 mac80211。`RXFLTMAP1` 允许 RX BAR（BIT8）与 PS-Poll（BIT10）以支持 RX Block Ack 和 AP 省电轮询。位域见 `include/rtl8188f_xmit.h` 中的 `RX_STATUS_DESC_*_8188F` 宏。
- **AP / 加密**：AP 使用 `MSR` linktype 3、Beacon 寄存器与 `ieee80211_beacon_get()`；客户端 `sta_add` 分配 MACID（1–15，0 保留给组播/广播），通过 H2C `0x40` 配置每 MACID 速率掩码、通过 H2C `0x01` 上报媒体状态（AP 启动用 role 0，AP 客户端用 role STA=1）。硬件加密通过 16 项 CAM 完成，密钥管理见 `wifi/mac80211/rtl8189ftv_crypto.c`。驱动 advertise `WEP40/WEP104/TKIP/CCMP/CCMP-256/GCMP/GCMP-256/AES-CMAC/BIP-CMAC-256/BIP-GMAC-128/BIP-GMAC-256` 并置 `MFP_CAPABLE`：
  - **硬件 CAM 加速（`flags=0x1`, `hw_key_idx>=0`）**：WEP40/WEP104、TKIP、CCMP（WPA2、WPA3-SAE/OWE、WPA3-Enterprise、过渡模式的单播/组播数据均走硬件；CCMP 加 `SW_MGMT_TX` 使受保护的 MFP 管理帧走软件）。
  - **mac80211 软件处理（`set_key` 返回 `-EOPNOTSUPP`）**：BIP 管理密钥（keyidx 4/5：AES-CMAC、BIP-CMAC-256、BIP-GMAC-128/256）以及 RTL8189F 无硬件 CAM 支持的 CCMP-256/GCMP/GCMP-256 数据密钥。H5 内核 `ccm(aes)`/`gcm(aes)`/`cmac(aes)` 由 `ccm-aes-ce`/`gcm-aes-ce`/`cmac-aes-ce` CPU 加密引擎实现。
  - 已实板验证纯 WPA3-SAE、OWE、`sae-compat` WPA2 客户端关联与 MFP，PTK/GTK 均确认进入硬件 CAM（`flags=0x1`），BIP 为软件密钥（`flags=0x0`）；`sae+gcmp256`、`sae+ccmp256` 的 AP 启动与软件密钥安装通过。详细信息见 [docs/m9-test-report.md](./docs/m9-test-report.md) 第 11 节。
- **Survey / ACS / 802.11k**：实现 `.get_survey`（`wifi/mac80211/rtl8189ftv_survey.c`）。利用 RTL8188F/RTL8189F 的硬件 CLM（`0x890` bit0 触发、`0x894[15:0]` 16 ms 周期、`0x8b4` bit16 ready、`0x8d0[15:0]` busy 4 µs 计数）测量每信道 CCA busy 比例；用 `0x80c` bit25/`0x8f8`/`0xc50` 采样 in-band noise floor。每次信道切换累计该信道 active time、完成忙/噪声采样并在 `iw survey dump` 中返回 `time/time_busy/noise/IN_USE`；hostapd ACS 可使用 survey-based 算法（不再出现 `ACS: Unable to collect survey data`），802.11k 信道负载/噪声类报告具备驱动数据来源。
- **中断与休眠**：SDIO 寄存器访问可能休眠，严禁在硬中断上下文中直接访问设备。RX 与 TX 使用 `alloc_workqueue(WQ_HIGHPRI | WQ_MEM_RECLAIM)` 创建的专用 `rtl->wq`；停止/卸载路径先置 `rx_enabled=false`、释放 IRQ 并 `cancel_work_sync()`，最后再写 `HIMR=0`，避免 worker 末尾恢复中断与 stop 的竞态，并统一 cancel/destroy `rtl->wq`。

### 3.3 硬件初始化顺序（厂商流程摘要）

参考 `hal/rtl8188f/sdio/sdio_halinit.c:rtl8188fs_hal_init()` 与 `hal/rtl8188f/rtl8188f_hal_init.c`：

1. SDIO 使能、设置 block size（512）、申请 IRQ。
2. 执行上电序列 `HalPwrSeqCmdParsing(..., rtl8188F_power_on_flow)`。
3. 下载固件 `rtl8188f_FirmwareDownload()`：
   - 检查 `REG_MCUFWDL` / `0xa3` / `0xa0` 状态；
   - 若 8051 正在运行 RAM code，先复位；
   - `_FWDownloadEnable()` -> `_WriteFW()`（CMD53 IO 写）-> 轮询校验和 -> `_FWFreeToGo()`（等待 `MCUFWDL_RDY | WINTINI_RDY`）。
4. eFuse 读取与解析（MAC 地址、RF 类型、功率校准、crystal cap 等）。
5. MAC 初始化表、BB 初始化表（`array_mp_8188f_phy_reg`、`array_mp_8188f_agc_tab`）、RF 初始化表（`array_mp_8188f_radioa`）。
6. 初始化 LLT 表、TX 队列边界/优先级/页分配。
7. 使能中断，完成后开始收发。

### 3.4 源码目录结构

源码按功能分层组织（参考 `aml_bt_modern` 的 `core / transport / firmware / platform` 分层方式）：

```text
rtl8189ftv-mac80211/
├── core/
│   ├── rtl8189ftv.h          # 公共结构、常量、声明
│   └── rtl8189ftv_core.c     # 模块入口与核心生命周期
├── transport/
│   └── sdio/
│       ├── rtl8189ftv_sdio.h
│       └── rtl8189ftv_sdio.c # SDIO probe/remove、寄存器/FIFO、中断
├── firmware/
│   ├── rtl8189ftv_fw.bin     # Realtek v5.15.6 NIC 固件（v15.2）
│   └── rtl8189ftv_fw.c       # 固件请求、下载、MCU ready（M2）
├── platform/
│   ├── rtl8189ftv_pwrseq.c   # 上下电序列（M2）
│   ├── rtl8189ftv_efuse.c    # eFuse 读取与字段解析（M3）
│   ├── rtl8189ftv_mac.c      # MAC 初始化表、LLT、SDIO 队列（M3）
│   └── rtl8189ftv_phy.c      # BB/RF 初始化表、信道、功率、校准（M3）
├── wifi/
│   └── mac80211/
│       ├── rtl8189ftv_ops.c     # ieee80211_ops（STA/AP、set_key、AMPDU/AMSDU 能力，M3–M8）
│       ├── rtl8189ftv_rx.c      # RX 中断/工作队列、descriptor/C2H 解析、RX 过滤（M4/M6/M8）
│       ├── rtl8189ftv_tx.h      # TX/STA/AP 接口声明
│       ├── rtl8189ftv_tx.c      # TX 描述符、队列流控、H2C、STA/AP、Beacon、AMPDU/TX report（M5/M6/M8）
│       ├── rtl8189ftv_crypto.h  # CAM/加密接口声明
│       └── rtl8189ftv_crypto.c  # 16 项 CAM、密钥配置、硬件加解密（M6）
├── docs/
├── Makefile
├── Kbuild
├── Agent.md
└── README.md
```

---

## 4. 关键硬件参数速查

| 参数 | 值 / 位置 |
| --- | --- |
| SDIO Vendor/Device ID | `0x024c:0xF179` |
| SDIO block size | 512 |
| TX descriptor 大小 | 40 字节（`include/rtw_xmit.h`） |
| RX status descriptor 大小 | 24 字节（`include/rtl8188f_xmit.h`） |
| RX DMA 缓冲 | `RX_DMA_SIZE_8188F = 0x4000`（16 KiB） |
| TX/RX page size | TX 128 B，RX 8 B（`include/rtl8188f_hal.h`） |
| eFuse 逻辑映射长度 | 512 字节（`EFUSE_MAP_LEN_8188F`） |
| MAC 初始化表 | `hal/phydm/rtl8188f/halhwimg8188f_mac.c`：`array_mp_8188f_mac_reg` |
| BB 初始化表 | `hal/phydm/rtl8188f/halhwimg8188f_bb.c`：`array_mp_8188f_phy_reg`、`array_mp_8188f_agc_tab` |
| RF 初始化表 | `hal/phydm/rtl8188f/halhwimg8188f_rf.c`：`array_mp_8188f_radioa` |
| 上电 / 下电序列 | `hal/rtl8188f/Hal8188FPwrSeq.c`、`include/Hal8188FPwrSeq.h` |
| 信道切换/功率设置 | `hal/rtl8188f/rtl8188f_phycfg.c`：`phy_SwChnl8188F()`、`PHY_SetTxPowerLevel8188F()` |
| 原厂商驱动参考 | `../rtl8189ES_linux`：`v5.7.9_35795.20191128`（历史参考） |
| 当前同步参考 | `../rtl8189FS_linux_v5.15.6-11-g51d21ab4e.20230207`：`v5.15.6-11-g51d21ab4e.20230207` |
| 实板芯片识别（上电后） | `REG_SYS_CFG=0x10441523`：`type=normal`、`cut=B`、`vendor=SMIC`、`rf=1T1R` |
| AP Beacon 关键寄存器 | `BCN_CTRL=0x550`、`BCN_INTERVAL=0x554`、`ATIMWND=0x55a`、`TSFTR_SYN_OFFSET=0x518`、`DUAL_TSF_RST=0x553`、`CCK_CHECK=0x454`、`FWHW_TXQ_CTRL=0x420`、`TBTT_PROHIBIT=0x540`、`TDECTRL=0x208`、`DWBCN1_CTRL=0x228` |
| CAM / 安全寄存器 | `CAM_CMD=0x670`、`CAM_WRITE=0x674`、`SECURITY_CFG=0x680`；CAM 16 项（每项 8 个 dword，索引移位 3）；`CR` bit9 使能安全引擎 |

---

## 5. 固件说明

本仓库以 Realtek `v5.15.6` 的 NIC 固件数组 `array_mp_8188f_fw_nic` 导出并提交了可直接加载的固件文件：

| 项目 | 值 |
| --- | --- |
| 文件 | `firmware/rtl8189ftv_fw.bin` |
| 大小 | 20874 字节（32 字节头 + 20842 字节 payload） |
| 固件头 | 签名 `0x88f1`，version `0x000f`，subversion `0x0002`（15.2），日期 05/10 11:05 |
| SHA256 | `ac0bb7ff18693b85ffbe7bdc03dde04595e9c0456f5f962b5f25a8d7580705ae` |
| MD5 | `3d213cc1cfd0cae7afaaacc489df9f94` |
| 来源 | `../rtl8189FS_linux_v5.15.6-11-g51d21ab4e.20230207/hal/rtl8188f/hal8188f_fw.c` |

固件头结构定义在 `include/rtl8188f_hal.h`（`RT_8188F_FIRMWARE_HDR`）。下载前需判断 `(signature & 0xFFF0) == 0x88F0` 并去掉 32 字节头。

加载策略：

- 驱动通过 `request_firmware("rtlwifi/rtl8189ftv_fw.bin")` 优先加载本仓库固件；
- 若该文件不存在（`-ENOENT`），打印 warning 并自动回退到旧名称 `rtlwifi/rtl8188fufw.bin`（OpenWrt 上游 `linux-firmware` 版本）；
- `MODULE_FIRMWARE()` 同时声明两个固件名，便于打包工具收集依赖。

当前 OpenWrt 镜像未自动安装 `rtl8189ftv_fw.bin`，部署/测试时执行：

```sh
scp -O firmware/rtl8189ftv_fw.bin root@192.168.1.1:/lib/firmware/rtlwifi/
```

说明：

- 上游 `rtl8188fufw.bin` 为 21020 字节（payload 20988 字节）、版本 `0x0004`；与 v5.15.6 固件（v15.2）**不是同一版本**。
- 实板已验证 v15.2 固件下载成功：`firmware downloaded: 20842 bytes, ver=0x000f subver=0x0002, 120 ms`，`MCUFWDL=0x070505c6`。
- OpenWrt package `packages/rtl8189ftv/Makefile` 需要把 `firmware/rtl8189ftv_fw.bin` 安装到 `/lib/firmware/rtlwifi/rtl8189ftv_fw.bin`，并更新 `PKG_SOURCE_VERSION`/`PKG_MIRROR_HASH`。

---

## 6. 开发环境与编译

### 6.1 本机实际路径

> 文档中的 `$HOME` 指当前用户家目录。

| 变量 | 路径 |
| --- | --- |
| OpenWrt 源码 | `$HOME/projects/openwrt`（分支 `openwrt-25.12.7-cust`，Linux `6.12.122`） |
| 目标内核树 | `$HOME/projects/openwrt/build_dir/target-aarch64_cortex-a53_musl/linux-sunxi_cortexa53/linux-6.12.122` |
| mac80211 backports | `$HOME/projects/openwrt/build_dir/target-aarch64_cortex-a53_musl/linux-sunxi_cortexa53/mac80211-regular/backports-6.18.67` |
| mac80211 symvers | `$HOME/projects/openwrt/build_dir/target-aarch64_cortex-a53_musl/linux-sunxi_cortexa53/symvers/mac80211.symvers` |
| staging 头文件 | `$HOME/projects/openwrt/staging_dir/target-aarch64_cortex-a53_musl/usr/include` |
| 交叉工具链 | `$HOME/projects/openwrt/staging_dir/toolchain-aarch64_cortex-a53_gcc-14.3.0_musl/bin/aarch64-openwrt-linux-musl-gcc` |
| 厂商驱动源码 | `$HOME/projects/rtl8189fs/rtl8189ES_linux` |

**重要**：OpenWrt 的 `mac80211` 来自 backports 6.18.67，**不是**内核 6.12 源码树里的 `net/mac80211`。外部模块必须使用 backports 的头文件编译，并通过 `KBUILD_EXTRA_SYMBOLS` 链接 `mac80211.symvers`，否则会出现 `Unknown symbol ieee80211_alloc_hw` 或 symbol version 不匹配。

### 6.2 Out-of-Tree 编译约定

不要为了改一行驱动重新编译整个 OpenWrt 固件。项目根目录的 `Makefile` 已封装目标内核树与 backports 参数，日常直接执行：

```sh
make          # 编译生成 rtl8189ftv.ko
make clean    # 清理构建产物
```

`Makefile` 内部等价于以下 kbuild 调用（可覆盖 `OPENWRT`、`KDIR`、`STAGING`、`TOOLCHAIN`、`SYMVERS` 等变量）：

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

当前 `Kbuild`（M6 状态）：

```make
ccflags-y += -I$(src)/core -I$(src)/transport/sdio -I$(src)/firmware \
	-I$(src)/platform -I$(src)/wifi/mac80211

obj-m := rtl8189ftv.o
rtl8189ftv-y := core/rtl8189ftv_core.o \
		transport/sdio/rtl8189ftv_sdio.o \
		firmware/rtl8189ftv_fw.o \
		platform/rtl8189ftv_pwrseq.o \
		platform/rtl8189ftv_efuse.o \
		platform/rtl8189ftv_mac.o \
		platform/rtl8189ftv_phy.o \
		wifi/mac80211/rtl8189ftv_ops.o \
		wifi/mac80211/rtl8189ftv_rx.o \
		wifi/mac80211/rtl8189ftv_tx.o \
		wifi/mac80211/rtl8189ftv_crypto.o
```

`NOSTDINC_FLAGS` 与 `KBUILD_EXTRA_SYMBOLS` 的设置可直接类比 OpenWrt 的 `package/kernel/rtl8812au-ct/Makefile`。后续若集成进 OpenWrt，再增加 `KernelPackage` 定义即可，不影响本地秒级迭代。

---

## 7. 板上部署与测试

开发板运行 OpenWrt 25.12.7，通过网线与主机直连，LAN 口 IP 为 `192.168.1.1`，可直接 SSH 登录：`ssh root@192.168.1.1`。

以下上传命令在编译机执行（OpenWrt Dropbear 通常没有 `sftp-server`，OpenSSH 9+ 需使用 `scp -O` 走传统协议）：

```sh
# 1. 上传模块
scp -O rtl8189ftv.ko root@192.168.1.1:/tmp/

# 2. 上传仓库内 v15.2 固件（缺失时驱动回退 rtlwifi/rtl8188fufw.bin）
scp -O firmware/rtl8189ftv_fw.bin root@192.168.1.1:/lib/firmware/rtlwifi/
```

在开发板上：

```sh
# 3. 确保厂商驱动未占用设备
lsmod | grep 8189
rmmod 8189fs 2>/dev/null || true

# 4. 确认 mac80211 与 cfg80211 已加载
lsmod | grep -E 'mac80211|cfg80211'
# 如未加载（OpenWrt 已安装 kmod-mac80211 时通常自动加载）
modprobe cfg80211
modprobe mac80211

# 5. 加载新驱动
insmod /tmp/rtl8189ftv.ko
dmesg | tail -80

# 6. 验证无线设备
# 驱动不自动创建 netdev，手动测试需先创建管理接口
phy=$(iw phy | awk '/^Wiphy phy/{print $2; exit}')
iw dev
iw phy
iw phy "$phy" interface add wlan0 type managed
ip link set wlan0 up
iw dev wlan0 scan | head -50
```

调试时可加载 `insmod /tmp/rtl8189ftv.ko debug=31`（bit0：RX 帧信息，bit1：中断/HISR/HIMR 信息，bit2：TX 描述符/队列/关联信息，bit3：TX report/C2H，bit4：survey/CLM 调试）；默认 `debug=0` 不输出逐帧日志。注意 `debug=4`（TX）会逐帧/逐批打印，AP 流量下可能阻塞串口并触发看门狗，先执行 `dmesg -n 1` 关闭 console 输出或仅短时间开启。

基础功能验证建议：

```sh
# STA 模式（示例）
wpa_passphrase "SSID" "password" > /tmp/wpa.conf
wpa_supplicant -i wlan0 -c /tmp/wpa.conf -B
udhcpc -i wlan0

# AP 模式（示例，开放或 WPA2-CCMP）
cat > /tmp/hostapd.conf <<'EOF'
interface=wlan0
driver=nl80211
ctrl_interface=/var/run/hostapd
ssid=rtl8189-ap
hw_mode=g
channel=13
ieee80211n=1
ht_capab=[HT20]
wmm_enabled=1
country_code=CN
# WPA2-CCMP 时取消注释以下 5 行
#wpa=2
#wpa_key_mgmt=WPA-PSK
#rsn_pairwise=CCMP
#wpa_passphrase=test12345
#wpa_group_rekey=15
EOF
iw phy "$phy" interface add wlan0 type __ap
ip link set wlan0 up
hostapd -B -P /tmp/hostapd.pid /tmp/hostapd.conf
ip addr add 192.168.50.1/24 dev wlan0
# 如使用板载 DHCP：可用 dnsmasq --interface=wlan0 --dhcp-range=192.168.50.10,192.168.50.20,12h
```

> AP 测试注意：主机侧可使用内置无线网卡（如 `wlp0s20f3`）和外置 USB 网卡（如 `wlxa047d762edf1`）做双客户端验证；测试时建议关闭客户端主机 Wi-Fi 省电（`iw dev wlp0s20f3 set power_save off`），否则省电客户端接收广播/组播会出现额外延迟。需要使用主机外置网卡做测试时，结束后应删除临时 NetworkManager profile、恢复原有的 `autoconnect` 设置，并把其中一块网卡恢复到既有 `CHULAI` 或 `CHULAI-2.4G` 连接，确保主机保持联网；不要提交无线密码到仓库。OpenWrt `fw4` 默认只允许 `br-lan` 输入，给独立 `wlan0` 分配测试 IP 时需临时添加允许 `iifname "wlan0"` 的规则，测试后 `/etc/init.d/firewall reload` 清理。

> 若板端 `/etc/config/wireless` 存在由 `netifd` 管理的 `radio0`，开机/`wifi reload` 时可能自动创建或移除 `wlan0` 并干扰手动测试；可临时 `uci set wireless.radio0.disabled=1 && uci commit wireless && wifi reload`，测试后恢复。当前镜像未带固件时，需先将 `firmware/rtl8189ftv_fw.bin` 放入 `/lib/firmware/rtlwifi/`（或回退放置 `rtl8188fufw.bin`）。

---

## 8. 开发里程碑

| 阶段 | 状态 | 内容 | 验收标准 |
| --- | --- | --- | --- |
| M0 | 已完成 | 文档、Out-of-Tree 构建脚本、模块骨架 | 空模块可交叉编译并在板上 `insmod` / `rmmod` |
| M1 | 已完成 | SDIO probe、寄存器读写、芯片 ID 检测 | 读取芯片寄存器并打印正确值 |
| M2 | 已完成 | 上电序列与固件下载 | MCU 启动成功，`WINTINI_RDY` 置位，无超时 |
| M3 | 已完成 | eFuse 解析、MAC/BB/RF 初始化与校准 | 读出有效 MAC 地址、RF 类型；信道/功率可配置 |
| M4 | 已完成 | RX 路径与中断处理 | 能收到管理帧并交给 mac80211（scan 有结果） |
| M5 | 已完成 | TX 路径、STA 模式、H2C 与软件加密 | WPA2 关联、DHCP、ping、iperf3 双向传输通过 |
| M6 | 已完成 | AP 模式、硬件 CAM 加密与稳定性 | hostapd 正常启动，开放/WPA2-CCMP 客户端关联、DHCP、组密钥、重连/重密钥与 iperf3 通过；AP 运行中 `rmmod` 无 WARN/oops |
| M7 | 已完成 | 稳定性、性能、双客户端验证与清理 | 20 次加载/卸载与 slab/内存检查、15 次连续扫描、STA 60 s 压测、AP 双客户端并发/60 s 长稳均无 WARN/oops；编译无 warning、`checkpatch` 通过；优化项已评估归档 |
| M8 | 已完成 | AMPDU/AMSDU 与硬件 TX report | 启用 mac80211 AMPDU/AMSDU，完成 TX 聚合描述符、RX BAR、A-MSDU 非线性 skb 与 C2H TX report 解析；STA/AP WPA2-CCMP 吞吐提升，BA 会话 active，状态帧 report 全部匹配无超时；`checkpatch` 通过 |
| M9 | 已完成 | AP 吞吐修复与速率控制清理 | 修复 `DISABLE_FB`、SDIO TX 多帧聚合、EDCA AIFS、`RX0_REQ_LEN` 低字节为 0、C2H 描述符解析与 RX 中断屏蔽问题；改用 mac80211 `minstrel_ht`；AP 双向 TCP 14–27 Mbps、UDP 22 Mbps 0% 丢包，RX 无丢帧，`checkpatch` 通过 |
| M10 | 已完成 | SDIO RX 路径/中断开销优化 | `HISR`+`RX0_REQ_LEN` 单次 8 字节 CMD53，`RX0_REQ_LEN` 单次 4 字节 CMD53；IRQ 屏蔽 `HIMR.RX_REQUEST`、worker drain 后恢复，消除 `ksdioirqd` 忙等/中断风暴；实板 HT20 UDP 29/25 Mbps、TCP 约 24/20–22 Mbps，`rx drop=0`，`checkpatch` 通过 |

---

## 9. 参考源码

### SDIO 与 mac80211 设计参考（外部）

| 参考 | 路径 / 链接 | 参考价值 |
| --- | --- | --- |
| Linux 内核 `btmrvl_sdio.c` | `drivers/bluetooth/btmrvl_sdio.c`（本机内核树内）；<https://github.com/torvalds/linux/blob/master/drivers/bluetooth/btmrvl_sdio.c> | SDIO function probe、block size 设置、中断注册、寄存器访问封装、固件下载等 SDIO 驱动基本结构 |
| SiliconLabs `linux-sdio-driver` | <https://github.com/SiliconLabs/linux-sdio-driver> | 精简的 Linux SDIO 驱动框架与总线访问范例，适合参考 probe/remove、收发缓冲与并发处理 |
| OpenWrt `mt76` | `$HOME/projects/openwrt/package/kernel/mt76/`；<https://github.com/openwrt/mt76> | 成熟的 `mac80211` 无线驱动架构：固件/MCU 交互、队列与聚合、STA/AP 管理、SDIO 设备实现方式 |

> 参考外部项目时只借鉴设计思路与接口组织方式，并遵守各自许可证；不要直接复制许可证不兼容的代码。

### 内核主线参考（OpenWrt 内核树内）

| 路径 | 参考价值 |
| --- | --- |
| `drivers/net/wireless/realtek/rtl8xxxu/8188f.c` | 8188F 芯片初始化表、RF 类型识别、信道切换、发射功率、crystal cap、spur calibration；但仅 USB 总线 |
| `drivers/net/wireless/realtek/rtl8xxxu/core.c` | `mac80211` 驱动框架、eFuse、TX/RX 流程（USB 版）；AP `start_ap` / Beacon work / CAM `set_key` 参考 |
| `drivers/net/wireless/realtek/rtlwifi/rtl8188ee/` | 8188E 系列 PHY/BB/RF 代码与寄存器表 |
| `drivers/net/wireless/realtek/rtw88/sdio.c` | 主线 `mac80211` 驱动如何封装 SDIO 总线访问、中断、RX/TX 工作队列 |
| `drivers/net/wireless/realtek/rtw88/rtw8821cs.c` | SDIO + mac80211 芯片驱动实现范例（含固件加载思路） |

### 厂商驱动参考（只读，仅提取硬件操作）

> 新版参考树 `../rtl8189FS_linux_v5.15.6-11-g51d21ab4e.20230207` 的完整阅读摘要见 [docs/vendor-v5.15.6-reference.md](./docs/vendor-v5.15.6-reference.md)。

| 路径 | 提取内容 |
| --- | --- |
| `../rtl8189FS_linux_v5.15.6-11-g51d21ab4e.20230207/` | v5.15.6 8188F/RTL8189FS SDIO 完整厂商源码（以下摘要文档的来源） |
| `../rtl8189ES_linux/hal/rtl8188f/rtl8188f_hal_init.c` | 固件下载、LLT 初始化、MAC/BB/RF 配置入口；AP Beacon/SEC_TYPE 相关位域 |
| `../rtl8189ES_linux/hal/hal_com.c` | `rtw_sec_write_cam_ent()` / `rtw_sec_write_cam()` CAM 写入与轮询序列、AP 组密钥处理 |
| `../rtl8189ES_linux/core/rtw_mlme_ext.c`、`core/rtw_ap.c` | 组密钥/单播密钥 CAM 地址选择、AP 模式 SEC_CFG 与 Beacon 控制流程 |
| `../rtl8189ES_linux/hal/rtl8188f/sdio/sdio_ops.c` | SDIO 地址转换、CMD52/CMD53、RX FIFO 读取与中断 |
| `../rtl8189ES_linux/hal/rtl8188f/sdio/sdio_halinit.c` | SDIO 上电/初始化完整流程 |
| `../rtl8189ES_linux/hal/rtl8188f/rtl8188f_phycfg.c` | BB 配置、信道切换、功率设置 |
| `../rtl8189ES_linux/hal/rtl8188f/Hal8188FPwrSeq.c` | 上下电寄存器序列 |
| `../rtl8189ES_linux/hal/phydm/rtl8188f/` | MAC/BB/RF 初始化表（`halhwimg8188f_*`） |
| `../rtl8189ES_linux/include/rtl8188f_xmit.h` | TX/RX 描述符位域定义 |
| `../rtl8189ES_linux/include/rtl8188f_hal.h` | 芯片常量、固件头结构 |
| `../rtl8189ES_linux/os_dep/linux/sdio_intf.c` | SDIO ID 表、probe 流程 |

---

## 10. 相关文档

- [Agent.md](./Agent.md)：AI/开发者的实现约束、构建命令、验证清单与常见陷阱。
- [实现计划](./docs/implementation-plan.md)：分阶段实现路线、测试矩阵与验收标准。
- [M7 测试报告](./docs/m7-test-report.md)：加载卸载、连续扫描、STA/AP 长稳、双客户端与优化评估记录。
- [M8 测试报告](./docs/m8-test-report.md)：AMPDU/AMSDU 与硬件 TX report 实现、STA/AP 验证与已知限制。
- [M9 测试报告](./docs/m9-test-report.md)：AP 吞吐极差根因修复（TX 描述符、速率控制、SDIO 批处理、EDCA、RX 长度/中断）、实测吞吐与回归。
- [Realtek v5.15.6 源码参考](./docs/vendor-v5.15.6-reference.md)：`rtl8189FS_linux_v5.15.6-11-g51d21ab4e.20230207` 中与 RTL8188F/RTL8189FS SDIO 相关的固件、eFuse、初始化顺序、SDIO/CMD52-53、TX/RX 描述符、H2C/C2H、Beacon/CAM、PHY 信道/功率/校准与 survey 寄存器总结及与本驱动的差异清单。
- [v5.15.6 对比改善清单](./docs/vendor-v5.15.6-improvements.md)：对照 v5.15.6 梳理的 P0/P1 缺陷与性能改进项（TX 状态/速率控制、RX 长度与 MAX_AMSDU、TX report、Beacon 轮询、HT40 主/中心信道、DIG/EDCCA/thermal、survey 等）及无需改动项和验证顺序。
- [固件对比报告](./docs/firmware-comparison.md)：OpenWrt 上游、Realtek 旧厂商数组、Realtek v5.15.6（v15.2）与开源 open-rtl8188-fw 的功能与吞吐对比。
- `docs/`：后续开发相关文档（设计说明、寄存器笔记、调试记录、测试报告、计划等）统一放在该目录下。
