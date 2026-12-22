# Realtek v5.15.6（RTL8188F / RTL8189FS SDIO）源码参考摘要

> 参考源码：`$HOME/projects/rtl8189fs/rtl8189FS_linux_v5.15.6-11-g51d21ab4e.20230207`  
> 对应产品：Orange Pi Zero Plus 板载 RTL8189FTV（芯片代号 RTL8188F，SDIO，802.11n 1T1R 2.4 GHz）  
> 用途：本仓库 `rtl8189ftv-mac80211` 的硬件操作、寄存器表、描述符与 PHY 校准参考。**只参考硬件序列与常量，不移植其协议栈/框架代码。**

本文档是对该 Realtek 厂商源码中与 RTL8188F/RTL8189FS 相关部分的阅读总结。与现有 [实现计划](./implementation-plan.md)、[固件对比](./firmware-comparison.md) 和 [README](../README.md) 配合使用。

---

## 0. 结论速览

1. 厂商驱动是 FullMAC 架构：MLME、扫描、关联、速率控制、WMM/AP 管理都在驱动内；`mac80211` 驱动只应复用其中的 **上电/固件/MAC-BB-RF 初始化/信道与功率校准/SDIO 收发/描述符/H2C-C2H**。
2. NIC 固件数组为 `array_mp_8188f_fw_nic`（`20874` 字节，固件头 `sig=0x88f1`、`ver=0x000f`、`subver=0x0002`），另有 AP WoWLAN 固件 `array_mp_8188f_fw_ap`（`17634` 字节）和 WoWLAN 固件 `array_mp_8188f_fw_wowlan`（`23426` 字节）。本驱动使用 NIC 固件，已保存为 `firmware/rtl8189ftv_fw.bin`。
3. 固件下载经 `REG_MCUFWDL(0x80)` / `REG_SYS_FUNC_EN+1(0x03)` 控制 8051，分 4 KiB 页、按 4/8/1 字节块写入 `FW_8188F_START_ADDRESS(0x1000)`，最后置 `MCUFWDL_RDY` 并轮询 `FWDL_ChkSum_rpt|WINTINI_RDY|RAM_DL_SEL`。
4. eFuse 物理内容长度 `256` 字节、逻辑映射 `512` 字节（`EFUSE_MAP_LEN_8188F`），section 头按字节流解析；本板只有 18 字节有效内容，`0x11A` MAC 为 `0xFF`，所以本驱动使用 DT `local-mac-address` 并在无效功率段回退到 PG 默认值。
5. MAC/BB/RF 初始化表位于 `hal/phydm/rtl8188f/halhwimg8188f_{mac,bb,rf}.c`，主入口为 `PHY_MACConfig8188F()`、`PHY_BBConfig8188F()`、`PHY_RFConfig8188F()`；SDIO 额外初始化在 `hal/rtl8188f/sdio/sdio_halinit.c:rtl8188fs_hal_init()`。
6. **信道/功率语义（重要）**：v5.15.6 的 `core/rtw_wlan_util.c:set_channel_bwmode()` 先把主信道换算成 `center_ch`，再把 **中心信道** 传给 `rtw_hal_set_chnl_bw()`；因此厂商 8188F 的 `PHY_HandleSwChnlAndSetBW8188F()` 中 `current_channel`、`phy_SwChnl8188F()`、`phy_SpurCalibration_8188F()` 和 `rtw_hal_set_tx_power_level()` 均使用 **中心信道**。主线 `rtl8xxxu/8188f.c` 则不同：先写主信道并做 spur，最后才把 RF 0x18 写成中心信道；本驱动当前沿用 `rtl8xxxu` 的“主信道 spur/功率 + 中心信道最终 RF 0x18”顺序，详见第 14 节。
7. RF 0x18（`RF_CHNLBW/MODE_AG`）必须 **读-改-写**，保留 bits14..12 的预校准/带宽相关位；SDIO 带宽相关 RF 值为 `0x1B=0x00C6C`、20 MHz `0x1C=0x00000`、40 MHz `0x1C=0x00800`、`0x87=0x00065/0x00025`、`0xDF=0x00140`，不能与 USB 的 `0x1C6C/0x1000` 混用。
8. Spur/notch 校准只在 ch5/6/7/8/11/13/14 运行：用 PSD 测量判断 `do_notch`（阈值 `0x16`），再按当前 RF 通道写 `C40[28:24]`、`C40 BIT9`、`D40/D44/D4C`、`D2C BIT28`；不做 notch 时要清 `C40 BIT9` 和 `D2C BIT28`。
9. TX 描述符固定 **40 字节**，校验和为 dword7 低 16 位清零后对前 32 字节（16 个小端 u16）异或；RX status 描述符为 **24 字节**，`rpt_sel=1` 的 C2H 报文没有 drvinfo/shift 字段，只按 `pkt_len` 前进。
10. H2C mailbox：`REG_HMTFR=0x1CC`、`HMBOX_0=0x1D0`、`HMBOX_EXT0=0x1F0`，4 个 mailbox；C2H 作为 `rpt_sel=1` 的 RX 包上交。**v5.15.6 源码中 `H2C_8188F_MACID_CFG(0x40)` 只有宏定义，没有实际调用**；v5.15.6 使用的是固件 RA（`fw_ractrl=TRUE`），本驱动则保留 mac80211 `minstrel_ht` + 描述符 `USE_DRIVER_RATE`，H2C 0x40 开启 `DISPT|DISRA`。
11. 厂商仓库是完整的 Linux 厂商驱动框架，直接放到 Linux 6.12 上 **不可编译**（`complete_and_exit`、`prandom_u32`、`strlcpy`、`netif_napi_add` 参数、`cfg80211_ops` 的 `add_key/get_key/del_key/change_beacon` 等 API 均已变化）。应把它作为“寄存器/流程字典”。

---

## 1. 源码文件地图

路径均相对于 `rtl8189FS_linux_v5.15.6-11-g51d21ab4e.20230207/`：

| 文件 | 内容 / 用途 |
| --- | --- |
| `Makefile`、`include/autoconf.h` | 构建配置：`CONFIG_RTL8188F=y`、`CONFIG_SDIO_HCI=y`、`CONFIG_AP_MODE=y`、`CONFIG_P2P=y`、`CONFIG_MP_INCLUDED=y`、`CONFIG_POWER_SAVING=y`、`CONFIG_EFUSE_CONFIG_FILE=y`、`CONFIG_TXPWR_LIMIT=y`、`CONFIG_TXPWR_LIMIT_EN=n`、`CONFIG_WOWLAN=n`、`CONFIG_BT_COEXIST=n`、`CONFIG_TDLS=n`；`autoconf.h` 中固定有 `CONFIG_EMBEDDED_FWIMG`、`CONFIG_XMIT_ACK`、`CONFIG_RF_POWER_TRIM`、SDIO RX 聚合与 TX 聚合 |
| `include/rtl8188f_hal.h` | `FW_8188F_SIZE=0x8000`、`FW_8188F_START_ADDRESS=0x1000`、`RT_8188F_FIRMWARE_HDR`（32 字节）、`IS_FW_HEADER_EXIST_8188F()`、eFuse/TX/RX 常量 |
| `include/rtl8188f_recv.h` | `MAX_RECVBUF_SZ = _RND(RX_DMA_BOUNDARY_8188F + 1, 8)`（SDIO 默认 `0x3F80`） |
| `include/rtl8188f_spec.h` | SDIO local 寄存器偏移（`SDIO_REG_HIMR/HISR/RX0_REQ_LEN/FREE_TXPG` 等）、MAC/PHY 位定义、`REG_RXDMA_*` |
| `include/rtl8188f_xmit.h` | TX 描述符（`TXDESC_SIZE=40`）与 RX status descriptor 宏、`RATE_ID`、`QSLT_*`、`DESC8188F_RATE*` |
| `include/rtl8188f_cmd.h` | 8188F H2C 命令 ID 与各命令 payload 位域（如 0x01/0x40/0x43） |
| `include/hal_com_reg.h` | SDIO 伪地址空间基址/device ID、`SDIO_LOCAL_BASE`、`WLAN_IOREG_BASE`、`TX_HIQ/MIQ/LOQ`、`RX_RX0FF` |
| `hal/rtl8188f/hal8188f_fw.c` | 三个固件数组及长度 `array_length_mp_8188f_fw_{nic,ap,wowlan}` |
| `hal/rtl8188f/rtl8188f_hal_init.c` | 固件下载、LLT、eFuse 解析、Beacon/Burst/ARFR、TX 描述符填充/校验、C2H 处理、`SetHwReg8188F/GetHwReg8188F` |
| `hal/rtl8188f/sdio/sdio_halinit.c` | SDIO HAL 初始化完整顺序、队列页/边界、WMAC/EDCA/重试/中断配置、上电/下电、eFuse 读取入口 |
| `hal/rtl8188f/sdio/sdio_ops.c` | SDIO 地址转换、CMD52/CMD53 读写、local 寄存器、FIFO 读写、中断处理、`sd_recv()`、TX free page/OQT 查询 |
| `hal/rtl8188f/sdio/rtl8189fs_xmit.c` | 多帧聚合、TX 页/OQT 流控、写入 TX FIFO |
| `hal/rtl8188f/sdio/rtl8189fs_recv.c` | RX buffer/聚合接收、提交上层 |
| `hal/rtl8188f/rtl8188f_rxdesc.c` | RX status 描述符解析，区分普通帧与 C2H（`rpt_sel=1`） |
| `hal/rtl8188f/rtl8188f_phycfg.c` | MAC/BB/RF 配置入口、信道/带宽切换、spur/notch、TX 功率索引 |
| `hal/rtl8188f/rtl8188f_rf6052.c` | RF 3-wire 配置、`PHY_RF6052SetBandwidth8188F()`（SDIO/USB RF 差异） |
| `hal/rtl8188f/rtl8188f_cmd.c` | `FillH2CCmd8188F()` mailbox 实现、H2C 命令发送 |
| `hal/rtl8188f/Hal8188FPwrSeq.c` | 上电/下电/LPS 流程表（宏在 `include/Hal8188FPwrSeq.h`） |
| `hal/phydm/rtl8188f/halhwimg8188f_mac.c` | `array_mp_8188f_mac_reg`（约 108 对寄存器/值） |
| `hal/phydm/rtl8188f/halhwimg8188f_bb.c` | `array_mp_8188f_phy_reg`、`array_mp_8188f_agc_tab`、`array_mp_8188f_phy_reg_pg` |
| `hal/phydm/rtl8188f/halhwimg8188f_rf.c` | `array_mp_8188f_radioa`（Radio A 初始化） |
| `hal/phydm/halrf/rtl8188f/halrf_8188f.c` | 8188F RF 校准：path-A TX/RX IQK、LCK、TX power tracking、IQK 矩阵写入/恢复 |
| `hal/phydm/phydm_ccx.c`、`phydm_noisemonitor.c` | 信道负载测量 CLM 与 in-band noise monitor（`get_survey` 的硬件依据） |
| `os_dep/linux/sdio_intf.c`、`sdio_ops_linux.c` | Linux SDIO probe/IRQ/CMD53 封装、bus width/clock 信息 |
| `core/rtw_wlan_util.c` | `set_channel_bwmode()`：主信道 -> 中心信道转换并调用 HAL |

---

## 2. 芯片能力与厂商声明

`hal/rtl8188f/rtl8188f_hal_init.c:init_hal_spec_8188f()`：

- `ic_name = "rtl8188f"`，`macid_num = 16`，`sec_cam_ent_num = 16`（MACID 0 保留给广播/组播，客户端 1–15）。
- 1T1R：`rfpath_num_2g = 1`，`max_tx_cnt = 1`，`tx_nss_num = 1`，`rx_nss_num = 1`。
- 频段/协议：`BAND_CAP_2G`、`BW_CAP_20M | BW_CAP_40M`、`11b/g/n`。
- 功率索引：`txgi_max = 63`、`txgi_pdbm = 2`、`pg_txpwr_saddr = 0x10`、`pg_txgi_diff_factor = 1`。
- 其它：`port_num = 2`（AP+STA 的固件端口能力），`wow_cap = WOW_CAP_TKIP_OL`，`wl_func` 声明 P2P/Miracast/TDLS（本驱动不使用）。
- `GetHalDefVar8188F()` 中还声明了 SDIO 推荐限制：
  - `HAL_DEF_MAX_RECVBUF_SZ = MAX_RECVBUF_SZ`
  - `HW_VAR_MAX_RX_AMPDU_FACTOR = MAX_AMPDU_FACTOR_16K`（SDIO 上 16 KiB 更稳）
  - `HW_VAR_BEST_AMPDU_DENSITY = AMPDU_DENSITY_VALUE_7`
  - `HAL_DEF_TX_LDPC` / `RX_LDPC = FALSE`
  - `HAL_DEF_RX_STBC = 1`
- `_ReadRFType()` 对 8188F 固定返回 `RF_6052`（1 条射频路径 A）。

与本项目实板相符：`REG_SYS_CFG=0x10441523`（normal、cut B、SMIC、1T1R），SDIO ID `0x024c:0xF179`。

---

## 3. 生命周期与初始化总顺序

### 3.1 Linux 侧入口

`os_dep/linux/sdio_intf.c`：

1. SDIO probe 匹配 8188FS ID 表（`0x024c:0xF179`）。
2. `sdio_claim_host()` -> `sdio_enable_func()` -> `sdio_set_block_size(512)`。
3. `sdio_claim_irq()` 注册中断回调（厂商为 `sd_sync_int_hdl()`，本驱动直接使用 SDIO 核心线程回调 + 工作队列，见第 8 节）。
4. 初始化 HAL、netdev/cfg80211；实际硬件初始化由 `rtl8188fs_hal_init()` 完成。

### 3.2 `rtl8188fs_hal_init()` 顺序

`hal/rtl8188f/sdio/sdio_halinit.c:610`，顺序如下（关键值见括号）：

1. `rtw_hal_power_on()`：执行 `Hal8188FPwrSeq.c:rtl8188F_power_on_flow`（由 `HalPwrSeqCmdParsing()` 执行）。上电后可区分“已有 FW 运行（`REG_MCUFWDL == 0xC6`）”。
2. `rtw_write8(REG_EARLY_MODE_CONTROL, 0)`。
3. `rtl8188f_FirmwareDownload()`（非 MP 模式）：下载后置 `bFWReady=TRUE`、`fw_ractrl=TRUE`。
4. `HalDetectPwrDownMode()`、`_InitRFType()`（固定 RF_6052）。
5. 保存目标默认信道：`current_channel = 6`。
6. `PHY_MACConfig8188F()`：写 MAC 初始化表；可配 SIFS 默认 `0x100a`（`REG_SPEC_SIFS`、`REG_MAC_SPEC_SIFS`、`REG_SIFS_CTX/TRX`，`REG_RESP_SIFS_CCK/OFDM=0x08/0x0A`）。
7. `PHY_BBConfig8188F()`：使能 BB/RF（`REG_SYS_FUNC_EN` bit13、`FEN_BB_GLB_RSTn`、`FEN_BBRSTB`；`REG_RF_CTRL=RF_EN|RF_RSTB|RF_SDMRSTB`；RF `0x1=0x780`），写 PHY/AGC 表，设置 crystal cap。
8. `PHY_RFConfig8188F()`：`PHY_RF6052_Config8188F()` 通过 3-wire 写 `array_mp_8188f_radioa`（先设置 RFENV、1 bit 地址/12 bit 数据接口），之后再恢复 RFENV。
9. 读取并保存 RF `0x18` 当前值到 `RfRegChnlVal[0]`（后续带宽设置保留其高位）。
10. `_InitQueueReservedPage()`：分配 HIQ/LPQ/NPQ/pub 页（`TX_TOTAL_PAGE_NUMBER_8188F = 0xF7 - 0 = 247`；普通模式 `NORMAL_PAGE_NUM_HPQ=0x0C`、`LPQ=0x02`、`NPQ=0x02`、`PUBQ = 247 - 12 - 2 - 2 = 231 = 0xE7`；WMM 模式为 `0x30/0x20/0x20`、`PUBQ = 247 - 48 - 32 - 32 = 135 = 0x87`）。写 `REG_RQPN_NPQ` 与 `REG_RQPN`（含 `LD_RQPN`），并计算 SDIO `tx_max_length`。
11. `_InitTxBufferBoundary()`：将 `TX_PAGE_BOUNDARY_8188F`（或 `WMM_NORMAL_TX_PAGE_BOUNDARY_8188F`）写入 `REG_TXPKTBUF_BCNQ_BDNY`、`MGQ_BDNY`、`WMM_LBK`、`REG_TRXFF_BNDY`、`REG_TDECTRL+1`。
12. `rtl8188f_InitLLTTable()`：置 `REG_AUTO_LLT` 的 `BIT_AUTO_INIT_LLT`，轮询直到清零；必须在 TX buffer boundary 之后。
13. `_InitQueuePriority()`：根据 8188F SDIO 出口队列数配置 `REG_TRXDMA_CTRL` 的低 3 位映射（普通模式 BE/BK->LOW，VI->NORMAL，VO/MGNT/HI->HIGH；WMM 模式 BE->LOW，BK/VI->NORMAL，VO/MGNT/HI->HIGH）。
14. `_InitPageBoundary()`：写 `REG_TRXFF_BNDY+2 = RX_DMA_BOUNDARY_8188F`（`0x3F7F`，即 16 KiB RX 区减去 0x80 保留区再减 1）。
15. `_InitTransferPageSize()`：写 `REG_PBP` = `PBP_128`（TX/RX 页均为 128 B）。
16. `_InitDriverInfoSize(DRVINFO_SZ)`：`REG_RX_DRVINFO_SZ = 4`（单位 8 字节，即 32 字节 driver info）。
17. `_InitNetworkType()`：`REG_CR` 的 `NETTYPE` 先设为 `NT_LINK_AP`（后续接口模式切换再更新）。
18. `_InitWMACSetting()`：
    - `REG_RCR` = `RCR_APM|RCR_AM|RCR_AB|RCR_CBSSID_DATA|RCR_CBSSID_BCN|RCR_AMF|RCR_HTC_LOC_CTRL|RCR_APP_PHYST_RXFF|RCR_APP_ICV|RCR_APP_MIC|RCR_APPFCS`。
    - `REG_MAR`（两个 dword）= `0xFFFFFFFF`。
    - `REG_RXFLTMAP0 = 0xFFFF`（管理），`RXFLTMAP1 = 0x0400`（仅 PS-Poll），`RXFLTMAP2 = 0xFFFF`（数据）。
19. `_InitAdaptiveCtrl()`：`REG_RRSR` 基本速率清空并置 `RATE_RRSR_CCK_ONLY_1M`；`REG_RETRY_LIMIT` 写入 `BIT_LRL(RL_VAL_STA)|BIT_SRL(RL_VAL_STA)`。
20. `_InitEDCA()`：BE `0x005EA42B`、BK `0x0000A44F`、VI `0x005EA324`、VO `0x002FA226`；`REG_USTIME_EDCA_8188F=0x28`，`REG_USTIME_TSF_8188F=0x28`。
21. `_InitRetryFunction()`：`REG_FWHW_TXQ_CTRL |= EN_AMPDU_RTY_NEW`；`REG_ACKTO=0x40`。
22. `_initSdioAggregationSetting()`：
    - `REG_RXDMA_AGG_PG_TH(0x280) = (0x01 << 8) | 0x0F`（`dma_time_th=1`、`dma_len_th=15`，受 `MAX_RECVBUF_SZ` 限制）；
    - `REG_TRXDMA_CTRL |= RXDMA_AGG_EN`；
    - `REG_RXDMA_MODE_CTRL_8188F(0x290) = RXDMA_AGG_MODE_EN | (3 << 2) | (0 << 4)`（4 个 1K 聚合阈值）。
23. `rtl8188f_InitBeaconParameters()`：见第 12 节。
24. `rtl8188f_InitBeaconMaxError(infra=TRUE)`。
25. `_InitInterrupt()`：初始化 SDIO HIMR/SysIntr。
26. `_InitBurstPktLen_8188FS()`：
    - `0x4C7 |= BIT(7)`（single pkt AMPDU）；
    - `REG_RX_PKT_LIMIT_8188F = 0x18`；
    - `REG_MAX_AGGR_NUM_8188F = 0x1F`；
    - `REG_PIFS_8188F = 0x00`；
    - `REG_FWHW_TXQ_CTRL_8188F` 清 bit7；
    - `REG_AMPDU_BURST_MODE_8188F = 0x5F`（若开启 burst）；
    - `REG_AMPDU_MAX_TIME_8188F = 0x70`；
    - `REG_ARFR0 = 0x00000010`, `ARFR0+4 = 0xFFFFF000`（normal chip）；`REG_ARFR1 = 0x00000010`, `ARFR1+4 = 0x003FF000`。
27. `REG_SECONDARY_CCA_CTRL_8188F(0x577)=0x3`、`0x976=0`。
28. `invalidate_cam_all()`：遍历 16 项 CAM 写无效/清空。
29. `BBTurnOnBlock_8188F()`：`REG_FPGA0_RF_MODE` 置 `bCCKEn | bOFDMEn`。
30. `rtw_hal_set_chnl_bw(..., channel=registry.channel, CHANNEL_WIDTH_20, ...)`：20 MHz 初始信道。
31. `rtl8188f_InitAntenna_Selection()`：仅在启用天线分集时写 `0x4C bit21=0`；默认配置 `antdiv` 关闭。
32. `REG_BAR_MODE_CTRL=0x0201FFFF`（禁用 BAR 模式）。
33. `REG_HWSEQ_CTRL=0xFF`（使能硬件序列号）。
34. SDIO local `SDIO_REG_TX_CTRL` 清低 3 位并保留 `0x0000FFF8`（RX DMA timer masking）。
35. `rtl8188f_InitHalDm()`。
36. 查询 TX FIFO pages 与 OQT free space（`HalQueryTxBufferStatus8188FSdio`、`HalQueryTxOQTBufferStatus8188FSdio`，记录最大值）。
37. `REG_CR |= MACTXEN | MACRXEN`。
38. `HW_VAR_NAV_UPPER`（`WiFiNavUpperUs`）；若开启 `CONFIG_XMIT_ACK`，置 `REG_FWHW_TXQ_CTRL bit12`（管理帧 ACK report）。
39. `halrf_lck_trigger()`；`neediqk_24g = TRUE`；`odm_txpowertracking_check()`。下一次信道/带宽设置时执行 IQK。

### 3.3 下电/反初始化

`rtl8188fs_hal_deinit()` / `CardDisableRTL8188FSdio()`：

- 若 `REG_MCUFWDL & RAM_DL_SEL` 且 `bFWReady`，调用 `rtl8188f_FirmwareSelfReset()`（先写 `REG_HMETFR+3=0x20`，清 `REG_SYS_FUNC_EN+1 BIT2` 停止 8051）。
- 清 `REG_SYS_FUNC_EN+1 BIT2`，写 `REG_MCUFWDL=0`。
- 关闭 CMD53 电源状态，再执行 `rtl8188F_card_disable_flow`（`rtl8188F_enter_lps_flow` + `rtl8188F_card_disable_flow`）。
- `bFWReady=FALSE`。

本驱动目前未实现完整下电/LPS 流程；热卸载只停 TX/RX 和 IRQ，必要时可参考上述顺序。

---

## 4. 固件

### 4.1 数组与头

`hal/rtl8188f/hal8188f_fw.c`：

- `array_mp_8188f_fw_nic`，长度 `array_length_mp_8188f_fw_nic = 20874`；
- `array_mp_8188f_fw_ap`，长度 `17634`（`CONFIG_AP_WOWLAN` / AP 模式 WoWLAN；**不是普通 AP 模式固件**）；
- `array_mp_8188f_fw_wowlan`，长度 `23426`（`CONFIG_WOWLAN`）；
- 普通 NIC 运行使用 `fw_nic`。`array_length_mp_8188f_fw_nic` 包含 32 字节固件头，实际下载 payload 为 `20874 - 32 = 20842` 字节；本驱动日志 `firmware downloaded: 20842 bytes` 与之一致。

固件头结构（`include/rtl8188f_hal.h`，32 字节，8 字节对齐）：

| 字段 | 大小 | 说明 |
| --- | --- | --- |
| `Signature` | u16 | `(sig & 0xFFF0) == 0x88F0` 表示有头；NIC 头为 `0x88F1` |
| `Category` | u8 | AP/NIC、接口类别 |
| `Function` | u8 | 保留 |
| `Version` | u16 | NIC 固件 `0x000F`（v15） |
| `Subversion` | u16 | `0x0002` |
| `Month/Date/Hour/Minute` | 4×u8 | 构建时间 |
| `RamCodeSize` | u16 | RAM code 大小 |
| `Rsvd2` | u16 | 保留 |
| `SvnIdx`、`Rsvd3/4/5` | 4×u32 | 版本/保留 |

NIC 固件前 12 字节实测为 `F1 88 10 00 0F 00 02 00 05 10 11 05`。

### 4.2 下载流程

`hal/rtl8188f/rtl8188f_hal_init.c:rtl8188f_FirmwareDownload()`：

1. 写 `0xA3[2:0]=010` 设置 power state，读 `0xA0[1:0]` 检查是否为 `1`（仅记录）。
2. 选择固件源：`CONFIG_EMBEDDED_FWIMG` 默认取 `array_mp_8188f_fw_nic`；`CONFIG_FILE_FWIMG` 支持外部文件（文件名 `rtw_fw_file_path`）。
3. 检查 `(FwLength - 32) <= FW_8188F_SIZE(0x8000)`；读取并打印 `Version/Subversion/Signature`。
4. 若 `IS_FW_HEADER_EXIST_8188F()` 为真，跳过 32 字节。
5. 若 `REG_MCUFWDL & RAM_DL_SEL`（已有 RAM code 在运行）：写 `REG_MCUFWDL=0`，执行 `_8051Reset8188()`。
6. `_FWDownloadEnable(TRUE)`：
   - `REG_SYS_FUNC_EN+1 |= BIT2`（8051 enable）；
   - `REG_MCUFWDL |= BIT0`，轮询等待 bit0；
   - `REG_MCUFWDL+2 &= ~BIT3`（8051 reset release）。
7. 清 `FWDL_ChkSum_rpt(BIT2)` 后 `_WriteFW()`，最多重试 3 次/500 ms：
   - `_WriteFW()` 以 `MAX_DLFW_PAGE_SIZE=4096` 页循环调用 `_PageWrite()`；
   - `_PageWrite()`：把页号 `page & 0x7` 写入 `REG_MCUFWDL+2` 的低 3 位，然后 `_BlockWrite()`；
   - `_BlockWrite()`：从 `FW_8188F_START_ADDRESS(0x1000)` 开始，先按 4 字节写，再按 8 字节写，余数按 1 字节写（SDIO 下通过 `rtw_write32/rtw_write8` 走 CMD53）。
8. `polling_fwdl_chksum(5, 50)`：读 `REG_MCUFWDL` 等待 `FWDL_ChkSum_rpt`。
9. `_FWFreeToGo(5, 500)`：
   - `REG_MCUFWDL |= MCUFWDL_RDY(BIT1)`，清 `WINTINI_RDY(BIT6)`；
   - `_8051Reset8188()`：`REG_RSV_CTRL+1` bit0 清/置，`REG_SYS_FUNC_EN+1` bit2 清/置；
   - 轮询 `REG_MCUFWDL`，期望 `MCUFWDL_RDY | FWDL_ChkSum_rpt | WINTINI_RDY | RAM_DL_SEL` 全部为 1。
10. 最后 `_FWDownloadEnable(FALSE)`：清 `REG_MCUFWDL BIT0`。
11. `_8051Reset8188()` 中 `REG_RSV_CTRL+1` 是 IO wrapper 复位控制，`REG_SYS_FUNC_EN+1 BIT2` 是 CPU enable/reset；`REG_SYS_FUNC_EN` 典型读回值为 `0x...`，本板成功下载后 `REG_MCUFWDL=0x070505C6`。

---

## 5. eFuse

### 5.1 尺寸与解析

`hal/rtl8188f/rtl8188f_hal_init.c` + `include/rtl8188f_hal.h`：

- `EFUSE_REAL_CONTENT_LEN_8188F = 256`（物理可读字节数）；
- `EFUSE_MAP_LEN_8188F = 512`（逻辑映射长度，`EFUSE_MAX_SECTION_8188F = 512/8 = 64` 个 section，每个 section 8 字节）；
- `GetEEPROMSize8188F()` 读 `REG_9346CR`：bit4 `BOOT_FROM_EEPROM` 决定 EEPROM 93C46 或 eFuse（本板为 eFuse）。
- `Hal_InitPGData()`：
  - 正常 autoload 时调用 `EFUSE_ShadowMapUpdate(EFUSE_WIFI, FALSE)` 把所有 section 展开到 512 字节 shadow map；
  - 若 `bautoload_fail_flag` 为真，仍先填充 0xFF shadow，再由各 `Hal_EfuseParse*` 使用默认值；
  - `CONFIG_EFUSE_CONFIG_FILE` 可覆盖（`efuse_config`，本驱动未实现，使用硬件 eFuse + 默认值）。
- `hal_ReadEFuse_WiFi()` 的解析算法：
  - 从物理地址 0 开始逐字节读取，遇 `0xFF` 结束；
  - `EXT_HEADER(header)` 决定单字节 header 或扩展 header（第二个字节）；
  - 普通 header：`offset = (header >> 4) & 0xF`、`wden = header & 0xF`；
  - 扩展 header：`offset = (header & 0x7) | ((ext & 0xF0) >> 1)`、`wden = ext & 0xF`；`ALL_WORDS_DISABLED(ext)` 时跳过；
  - `offset < 64` 时映射到 `efuseTbl[offset*8 + ...]` 的 4 个 word（每个 word 2 字节，由 `wden` bit0..3 决定是否写）；
  - 每个 section 占 8 字节逻辑空间；末尾无效字节保持 `0xFF`。
- 本板实测物理内容只有 18 字节（section 0/1），shadow map 中 `0x00..0x0F` 被填充（`rtl_id=0x8129`），而 MAC/功率/crystal 字段均为 `0xFF`。

### 5.2 关键 eFuse 字段偏移（`include/hal_pg.h`）

| 字段 | 偏移 | 说明 |
| --- | --- | --- |
| `EEPROM_ChannelPlan_8188F` | `0xB8` | 信道计划 |
| `EEPROM_XTAL_8188F` | `0xB9` | crystal cap；无效默认值见下 |
| `EEPROM_THERMAL_METER_8188F` | `0xBA` | thermal meter 校准 |
| `EEPROM_IQK_LCK_8188F` | `0xBB` | IQK/LCK 配置 |
| `EEPROM_RF_BOARD_OPTION_8188F` | `0xC1` | bit0..2 regulatory/board option |
| `EEPROM_FEATURE_OPTION_8188F` | `0xC2` | 特性选项 |
| `EEPROM_RF_BT_SETTING_8188F` | `0xC3` | BT 共存（仅厂商；本驱动不用） |
| `EEPROM_VERSION_8188F` | `0xC4` | eFuse version |
| `EEPROM_CustomID_8188F` | `0xC5` | Customer ID |
| `EEPROM_TX_BBSWING_2G_8188F` | `0xC6` | 2G BB swing |
| `EEPROM_TX_PWR_CALIBRATE_RATE_8188F` | `0xC8` | 功率校准速率 |
| `EEPROM_RF_ANTENNA_OPT_8188F` | `0xC9` | 天线选项（8188F 只有内部 S0S1 开关） |
| `EEPROM_RFE_OPTION_8188F` | `0xCA` | RFE 选项 |
| `EEPROM_COUNTRY_CODE_8188F` | `0xCB` | 国家码 |
| `EEPROM_CUSTOMER_ID_8188F` | `0x7F` | customer id 覆盖 |
| `EEPROM_SUBCUSTOMER_ID_8188F` | `0x59` | subcustomer id 覆盖 |
| `EEPROM_MAC_ADDR_8188FS` | `0x11A` | SDIO 型号 MAC（6 字节） |
| `EEPROM_MAC_ADDR_8188FU` | `0xD7` | USB 型号 MAC（不要混用） |
| `EEPROM_Voltage_ADDR_8188F` | `0x8` | 电压字段（厂商代码里未使用） |

`hal_config_macaddr()`（`hal/hal_com.c`）从 eFuse `0x11A` 读取 MAC，并处理无效/全 0/全 FF 的回退；本驱动在 eFuse MAC 无效时改读 DT `local-mac-address`，不使用厂商的随机 MAC 方案。

### 5.3 默认 TX 功率 PG（eFuse 无效时）

`hal/hal_com_phycfg.c:rtl8188f_pg_txpwr_def_info`：

- 2.4G CCK base（6 个信道组）= `0x22,0x22,0x22,0x22,0x22,0x22`；
- 2.4G 40M base（6 组）= `0x27,0x27,0x27,0x27,0x27,0x24`；
- 有效 eFuse 功率表不存在时，厂商 `phy_txpwr_by_rate_chk_for_path_dup()` 会复制/填充路径值；本驱动实测默认增益为 `CCK 0x22`、`HT40 base 0x27`、`ofdm_diff=+4`、`ht20_diff=+2`，crystal cap 默认 `0x20`。
- `EEPROM_Default_CrystalCap_8188F` 可从 `include/rtl8188f_hal.h` 查得；本板 `0xB9=0xFF` 时使用默认 `0x20`。
- `Hal_EfuseParseKFreeData_8188F()` 读取 `PPG_BB_GAIN_2G_TXA_OFFSET_8188F=0xEE`、`PPG_THERMAL_OFFSET_8188F=0xEF`（`CONFIG_RF_POWER_TRIM`）；thermal K 值有 `+5` 偏移（`THERMAL_K_MEAN_OFFSET_8188F=5`）。本驱动未移植 KFree 校准，仅按默认 thermal/power 运行。

---

## 6. MAC / BB / RF 初始化

### 6.1 MAC

`hal/rtl8188f/rtl8188f_hal_init.c:PHY_MACConfig8188F()`：

- `odm_config_mac_with_header_file()` 写 `hal/phydm/rtl8188f/halhwimg8188f_mac.c:array_mp_8188f_mac_reg`。
- 随后若启用 `RTW_SIFS_INIT_BY_CORE`，写 SIFS 默认值：
  - `REG_SPEC_SIFS = 0x100A`、`REG_MAC_SPEC_SIFS = 0x100A`；
  - `REG_SIFS_CTX = 0x100A`、`REG_SIFS_TRX = 0x100A`；
  - `REG_RESP_SIFS_CCK = 0x08/0x08`、`REG_RESP_SIFS_OFDM = 0x0A/0x0A`。

MAC 表初始化后的其它 MAC 级设置由 `sdio_halinit.c` 完成（RCR/EDCA/重试/Beacon/ARFR/Bar Mode/HWSEQ 等，见第 3.2 节）。

### 6.2 BB

`PHY_BBConfig8188F()`（`hal/rtl8188f/rtl8188f_phycfg.c:577`）：

1. `phy_InitBBRFRegisterDefinition()` 填充 RF 3-wire 寄存器映射（`rfintfs/rfintfo/rfintfe/rf3wireOffset/rfHSSIPara2/rfLSSIReadBack` 等）。
2. 使能 BB/RF：
   - `REG_SYS_FUNC_EN` 置 `BIT13 | FEN_BB_GLB_RSTn | FEN_BBRSTB`；
   - `REG_RF_CTRL = RF_EN | RF_RSTB | RF_SDMRSTB`；
   - 延时 10 µs；
   - 写 RF `0x1`（`RF6052_REG_IQADJ_G1`）= `0x780`。
3. `phy_BB8188f_Config_ParaFile()` 写：
   - `array_mp_8188f_phy_reg`（BB 初始化）；
   - `array_mp_8188f_agc_tab`（AGC）。
4. `rtw_phydm_set_crystal_cap(crystal_cap)` 写 crystal cap 相关 RF/BB 寄存器（8188F 通过 `RF 0x2F`/crystal cap 接口；本驱动在 `rtl8189ftv_phy_set_crystal_cap()` 中实现）。

### 6.3 RF

`PHY_RFConfig8188F()` -> `PHY_RF6052_Config8188F()` -> `phy_RF6052_Config_ParaFile()`：

- 对 RF path A：
  1. 保存 `rfintfs` 的 `bRFSI_RFENV`；
  2. 置 `rfintfe` 的 `bRFSI_RFENV << 16`、`rfintfo` 的 `bRFSI_RFENV`；
  3. 设 `rfHSSIPara2` 为 1 bit 地址、12 bit 数据；
  4. 写 `array_mp_8188f_radioa`（约 211 个寄存器/值对，含 `0x18` 多次校准写、`0x1B/0x1C` 等）；
  5. 恢复 `rfintfs`。
- 随后写 TX power track 参数表（`odm_config_rf_with_tx_pwr_track_header_file()`，来自 phydm 的 8188F 默认表）。
- 注意：RadioA 表中的 `0x1B/0x1C` 会被 `PHY_RF6052SetBandwidth8188F()` 的 SDIO 值覆盖；初始化后必须以 SDIO 带宽函数最终写入为准。

---

## 7. 信道 / 带宽 / 功率 / 校准

### 7.1 调用链与“主/中心信道”语义（v5.15.6）

厂商完整链路：

```text
set_channel_bwmode(adapter, channel=primary, channel_offset, bwmode)
  center_ch = rtw_get_center_ch(primary, bwmode, channel_offset)
  rtw_hal_set_chnl_bw(adapter, center_ch, bwmode, offset40, offset80)
    PHY_SetSwChnlBWMode8188F(adapter, channel=center_ch, ...)
      PHY_HandleSwChnlAndSetBW8188F(..., ChannelNum=center_ch, ..., CenterFrequencyIndex1=center_ch)
        current_channel = center_ch
        phy_SwChnl8188F()         // RF 0x18 写 center_ch，spur(center_ch)
        phy_PostSetBwMode8188F()  // BB BW + PHY_RF6052SetBandwidth8188F()
        rtw_hal_set_tx_power_level(Adapter, current_channel=center_ch)
        if (bNeedIQK && neediqk_24g) halrf_iqk_trigger()
```

因此 **v5.15.6 厂商 SDIO 驱动中的 spur/notch 和 TX 功率分组都按中心信道运行**；20 MHz 时中心信道 == 主信道。RF 0x18 的通道号也直接是中心信道，带宽位由 `phy_PostSetBwMode8188F()` -> `PHY_RF6052SetBandwidth8188F()` 修改 `RfRegChnlVal[0]` 的 bits[11:10] 后写回（保留 bits14..12 等高位）。

> 主线 `rtl8xxxu/8188f.c:rtl8188fu_config_channel()` 的顺序不同：先写主信道 -> spur(primary) -> BB BW -> 最后用 `channel += 2` 或 `-=2` 将 RF 0x18 写成中心；`rtl8188f_set_tx_power()` 也按主信道传参。本驱动当前采用 `rtl8xxxu` 方案（spur/TX power 使用主信道、最终 RF 0x18 使用中心），与 v5.15.6 厂商源码不一致。两者哪一个更适合本板 HT40，需要用实板 A/B 测试确认（见第 14.2 节）。

### 7.2 带宽与 RF 寄存器

`phy_PostSetBwMode8188F()`：

| 寄存器/位 | 20 MHz | 40 MHz | 说明 |
| --- | --- | --- | --- |
| `0x800 BIT0`（`rFPGA0_RFMOD`） | 0 | 1 | BB 主带宽 |
| `0x900 BIT0`（`rFPGA1_RFMOD`） | 0 | 1 | |
| `0x800[10:8]` | `0x7` | `0x7` | RXADC CLK |
| `0x800[14:12]` | `0x5` | `0x5` | TXDAC CLK |
| `0xCE4[31:30]` | `0` | `0` | 小带宽 |
| `0xCE4[29:28]` | `0x1` | `0x1` | ADC buffer clk |
| `0xC10[29:28]` | `0x1` | `0x1` | ADC buffer clk |
| `0x954[23:20]` | `0x3` | `0x6` | OFDM RX DFIR（ACPR） |
| `0x954 BIT19` | 0 | 0 | |
| `0xA00 BIT4`（CCK0_SYSTEM） | — | `nCur40MhzPrimeSC >> 1` | CCK RXSC：副信道在上->0，在下->1 |
| `0x483[3:0]`（DATA_SC） | — | `phy_GetSecondaryChnl_8188F()` | 40M 副信道：above=2，below=1 |
| `0x440[22:21]`（RRSR） | — | 0 | RRSR_RSC |
| 最终 `PHY_RF6052SetBandwidth8188F()` | 写 RF 带宽寄存器 | 写 RF 带宽寄存器 | 见下表 |

`PHY_RF6052SetBandwidth8188F()`（`hal/rtl8188f/rtl8188f_rf6052.c:70`）：

| RF 寄存器 | 20 MHz | 40 MHz | 备注 |
| --- | --- | --- | --- |
| `0x18[11:10]` | `0b11` | `0b01` | 保留高位，只改 bits[11:10] |
| `0x87` | `0x00065` | `0x00025` | filter BW/RC corner (ACPR) |
| `0x1C`（SDIO） | `0x00000` | `0x00800` | **USB 为 `0x01000`，不能混用** |
| `0xDF` | `0x00140` | `0x00140` | RC corner |
| `0x1B`（SDIO） | `0x00C6C` | `0x00C6C` | **USB 为 `0x01C6C`** |

`phy_SetRegBW_8188F()`（写 `REG_TRXPTCL_CTL_8188F` bit7/bit8）在 v5.15.6 中 **有定义但未被调用**；实际路径是 `phy_PostSetBwMode8188F()` 的 `REG_FPGA0/1_RF_MODE` + RF 带宽函数。之前在本驱动尝试通过 `TRXPTCL` 切带宽未保留。

### 7.3 Spur / Notch 校准

`hal/rtl8188f/rtl8188f_phycfg.c:phy_SpurCalibration_8188F(pAdapter, ToChannel, threshold)`（`hal/rtl8188f/rtl8188f_phycfg.c:876`）：

- 在 `phy_SwChnl8188F()` 中，把 `RfRegChnlVal[0]` 的通道号写成 `ToChannel` 并写到 RF 0x18 后立即调用，因此此时 `RF_CHNLBW & 0xF == ToChannel`。
- PSD 频率表（仅 ch5/6/7/8/11/13/14）：

| 信道 | `freq[]` PSD 值 |
| --- | --- |
| 5 | `0xFCCD` |
| 6 | `0xFC4D` |
| 7 | `0xFFCD` |
| 8 | `0xFF4D` |
| 11 | `0xFDCD` |
| 13 | `0xFCCD` |
| 14 | `0xFF9A` |

- 流程：
  1. 仅在 `CONFIG_AUTO_NOTCH_FILTER` 打开时，先写 `C40[28:24]=0x1F` 并置 `C40 BIT9=1`（本板/默认配置未定义该宏）。
  2. 查 `REG_S0S1_PATH_SWITCH(0x948)`：`BIT6=0` 为 SW 控制，否则 HW 控制；判断是否当前在 S1 路径（HW：`REG_FPGA0_XB_RF_INT_OE(0x864) bits[5:3] == 1`；SW：`0x948 BIT9 == 0`）。只有 S1 路径才做 PSD。
  3. 备份 `REG_OFDM0_XA_AGC_CORE1(0xC50)` 的 IGI（低 7 位）。
  4. 关 CCK（`rFPGA0_RFMOD BIT24=0`），写 DIG/IGI = `0x30`（厂商 `odm_write_dig(0x30)`），`REG_FPGA0_ANALOG4(0x88C)=0xCCF000C0` 关 3-wire。
  5. 写 `REG_FPGA0_PSD_FUNC(0x808)=freq`，再写 `0x400000 | freq` 启动 PSD；睡眠 30 ms。
  6. 读 `REG_FPGA0_PSD_REPORT(0x8B4)`，`>= 0x16` 则 `do_notch = true`。
  7. 写 `freq` 关闭 PSD，恢复 `REG_FPGA0_ANALOG4(0x88C)=0xCCC000C0`（3-wire），恢复 CCK 和 IGI。
  8. 若 `do_notch`：
     - `C40[28:24]` = notch 编码，`C40 BIT9=1`（notch filter enable）；
     - 写 `D40`、`D44`、`D48=0`、`D4C`（CSI fix masks），`D2C BIT28=1`（CSI mask）；
     - 具体值：

| 信道 | `C40[28:24]` | `D40` | `D44` | `D4C` |
| --- | --- | --- | --- | --- |
| 5 | `0xB` | `0x06000000` | 0 | 0 |
| 6 | `0x4` | `0x00000600` | 0 | 0 |
| 7 | `0x3` | 0 | 0 | `0x06000000` |
| 8 | `0xA` | 0 | 0 | `0x00000380` |
| 11 | `0x19` | 0 | `0x04000000` | 0 |
| 13 | `0xB` | `0x06000000` | 0 | 0 |
| 14 | `0x5` | 0 | 0 | `0x00180000` |

- 若未进入 notch 或 `do_notch=false`：函数末尾清 `C40 BIT9=0`、`D2C BIT28=0`；不要保留常开 notch。当前驱动在函数入口也先清一次 notch/CSI mask（防御性，早于 PSD 测量），与厂商末尾清理不冲突。
- 注意：厂商函数在 `do_notch` 时 **只根据 `RF_CHNLBW & 0xF` 查 table**；在 `phy_SwChnl8188F()` 调用时序下就是传入的信道（v5.15.6 下为中心信道；本驱动若按主信道调用则为主信道）。源码层面没有单独的“主/副信道 notch”逻辑。

### 7.4 TX 功率

`hal/rtl8188f/rtl8188f_phycfg.c:PHY_SetTxPowerIndex_8188F()`：

- 对 path A 把每个 rate 的 `PowerIndex` 写入 BB TXAGC 寄存器对应字节：
  - CCK：`rTxAGC_A_CCK1_Mcs32` 的 byte1（1M）；`rTxAGC_B_CCK11_A_CCK2_11` 的 byte1/2/3（2M/5.5M/11M）；
  - OFDM：`rTxAGC_A_Rate18_06`（6/9/12/18M 各 byte）、`rTxAGC_A_Rate54_24`（24/36/48/54M）；
  - HT MCS0..7：`rTxAGC_A_Mcs03_Mcs00`、`rTxAGC_A_Mcs07_Mcs04` 各 byte。
- `PHY_SetTxPowerLevel8188F(Adapter, Channel)` 调用 `phy_set_tx_power_level_by_path(Adapter, Channel, RF_PATH_A)`，依次写 CCK/OFDM/HT MCS0-7 的 PowerIndex；在 `PHY_HandleSwChnlAndSetBW8188F()` 中用 `pHalData->current_channel` 调用（v5.15.6 为中心信道）。
- 2.4G 信道组：通常按 3 个信道一组（1–3/4–6/7–9/10–12/13–14）；信道 14 单独取最后一组并特殊限制。
- 默认 PG 表见 5.3；厂商完整实现还包含 `CONFIG_TXPWR_LIMIT` 国家/信道限制、`PHY_GetTxPowerByRate`、`txpwr_by_rate` 表、thermal tracking 补偿等。本驱动目前保留简化实现（默认 PG + 固定 offset + per-rate 写入），未完整移植 `hal/hal_com_phycfg.c` 的 regulatory/power-by-rate 框架。

### 7.5 LCK / IQK / thermal tracking / DM

- `halrf_lck_trigger()`：8188F 在初始化结束时执行一次 LC 校准；本驱动 `rtl8189ftv_phy_lc_calibrate()` 对应 vendor LCK（写 RF 0x18 bit15 触发并轮询，期间清 `REG_OFDM1_LSTF` 或 `TXPAUSE=0xff`）。
- `halrf_iqk_trigger()`（`hal/phydm/halrf/halrf.c:2155`）：
  - 8188F 的 `config->do_iqk = do_iqk_8188f`；
  - `phy_iq_calibrate_8188f()` 做 path-A TX IQK、RX IQK，写入 IQK 矩阵（`set_iqk_matrix_8188f()` / `_phy_path_a_fill_iqk_matrix8188f()`）；
  - 校准前后备份/恢复 ADDA、MAC、BB 寄存器（`_phy_save_adda_registers8188f`、`_phy_save_mac_registers8188f`、`_phy_reload_*`、`_phy_path_a_stand_by8188f()`）；
  - PI mode 切换（`_phy_pi_mode_switch8188f()`）；
  - 关键校准寄存器：`REG_FPGA0_IQK` (`MASKH3BYTES=0x808000` 进入 IQK，`0` 退出)、`REG_TX_IQK_TONE_A=0x18008c1c`、`REG_RX_IQK_TONE_A=0x38008c1c`、`REG_TX_IQK_PI_A=0x821403ff`、`REG_RX_IQK_PI_A=0x28160000`、`REG_IQK_AGC_RSP=0x00462911`、`REG_IQK_AGC_PTS=0xF9000000/0xF8000000`；读取 `0xE94/0xE9C/0xEAC` 等结果。
  - 触发条件：`hal_init` 设置 `neediqk_24g=TRUE`；`PHY_HandleSwChnlAndSetBW8188F()` 完成信道/BW/功率设置后若 `bNeedIQK && neediqk_24g` 则调用一次并清标志；`do_iqk_8188f()` 用于 thermal 重新校准。
- 本驱动已移植 path-A TX/RX IQK，在首次 `ops_start()` 执行（`rtl->iqk_done` 标志）；尚未实现厂商的周期 thermal tracking/`odm_txpowertracking_check()` 和 DM watchdog。
- `rtl8188f_InitHalDm()` / `rtl8188f_HalDmWatchDog()`：动态 EDCCA/CCA、DIG、thermal tracking、动态 TX power 等；本驱动目前没有对应 DM watchdog，仅做初始化配置。
- `hal/phydm/halrf/rtl8188f/halrf_8188f.c` 中的 thermal tracking 配置：`configure_txpower_track_8188f()` 设置 `thermal_reg_addr = RF_T_METER_8188F`、`threshold_iqk`/`average_thermal_num`；`odm_tx_pwr_track_set_pwr_8188f()` 按温度调整 OFDM/CCK swing 与 IQK 矩阵。后续若需提升温度稳定性，可从此处移植，但需配合实板温度计。

---

## 8. SDIO 总线

### 8.1 地址空间与设备 ID

`include/hal_com_reg.h`：

| 伪地址前缀 | Device ID | 说明 |
| --- | --- | --- |
| `SDIO_LOCAL_BASE = 0x10250000` | `0` | SDIO local 寄存器（`TX_CTRL`、`HIMR`、`HISR`、`RX0_REQ_LEN`、`FREE_TXPG` 等） |
| `WLAN_IOREG_BASE = 0x10260000` | `8` | MAC/BB/RF WLAN 寄存器 |
| `TX_HIQ = 0x10310000` | `4` | 高优先级 TX FIFO |
| `TX_MIQ = 0x10320000` | `5` | 中优先级 TX FIFO |
| `TX_LOQ = 0x10330000` | `6` | 低优先级 TX FIFO |
| `RX_RX0FF = 0x10340000` | `7` | RX FIFO |
| `TX_EPQ = 0x10350000` | `3` | Extra/Beacon?（厂商定义） |

`HalSdioGetCmdAddr8188FSdio()` 做 `(device_id << 13) | (addr & 0x1fff)`（`_cvrt2ftaddr()` 类似），并设置 `RTW_SDIO_ADDR_CMD52_BIT`/`RTW_SDIO_ADDR_F0_BIT` 等标志。读写封装：

- 1/2 字节寄存器用 CMD52；4 字节及批量用 CMD53（`sdio_read_port`/`sdio_write_port`）。
- `sdio_write_port`：地址为 `(device_id << 13) | ((len >> 2) & 0x1fff)`（TX FIFO 以 4 字节计数寻址），要求 `hw_init_completed`；`len > 512` 时 `rtw_sdio_cmd53_align_size()` 向上取整到 block size。
- `sdio_read_port`：RX FIFO 使用 `SdioRxFIFOCnt++` 序号写入 `ftaddr[1:0]`（`(7<<13)|(seq&3)`）；RX 长度按 `RND4`，大于 512 按 512 块向上取整。
- `_cvrt2ftaddr()` 还会对 local/IOREG 的 `addr < 0x100` 在未上电/`bMacPwrCtrlOn=false` 时走 CMD52 路径。

SDIO local 关键寄存器（相对 local device 0）：

| 偏移 | 名称 | 说明 |
| --- | --- | --- |
| `0x0000` | `SDIO_REG_TX_CTRL` | SDIO TX/RX 控制；初始化保留 `0x0000FFF8` |
| `0x0014` | `HIMR` | Host interrupt mask，4 字节 |
| `0x0018` | `HISR` | Host interrupt status，写 1 清除 |
| `0x0019` | `HCPWM` | CPU power mode |
| `0x001C` | `RX0_REQ_LEN` | RX0 可读长度（低 2 字节有效） |
| `0x001E` | `OQT_FREE_PG` | 旧式 OQT 空闲页（旧接口） |
| `0x0020` | `FREE_TXPG` | 8 字节：`[0]/[2]/[4]/[6]` 分别 HI/MID/LO/PUB free pages（其余字节无效） |
| `0x0028` | `FREE_TXPG_SEQ` | 页序号相关 |
| `0x002A` | `AC_OQT_FREEPG` | AC OQT 空闲空间（8188F） |
| `0x002B` | `NOAC_OQT_FREEPG` | NOAC OQT 空闲空间 |
| `0x0038` | `HCPWM1` | CPU power mode 1 |
| `0x0080` | `HRPWM1` | RPWM 握手（LPS 用） |
| `0x0086` | `HSUS_CTRL` | suspend 控制（eFuse 访问前需检查） |

> 本驱动 `transport/sdio/rtl8189ftv_sdio.c` 中使用的 local 偏移与上表一致。`SDIO_REG_AC_OQT_FREEPG` 在 `include/rtl8188f_spec.h` 中为 `0x2A`，`include/rtl8188f_hal.h` 中定义 `SDIO_REG_AC_OQT_FREEPG_8188F` 也是 `0x2A`。

### 8.2 中断

`hal/rtl8188f/sdio/sdio_ops.c`：

- `InitInterrupt8188FSdio()` 组装 `sdio_himr`：
  - `SDIO_HIMR_RX_REQUEST_MSK`（RX FIFO 可读）；
  - `CONFIG_SDIO_TX_ENABLE_AVAL_INT` 时加 `SDIO_HIMR_AVAL_MSK`（TX avail）；
  - `CONFIG_LPS_LCLK` 时加 `CPWM1_MSK`；`CONFIG_WOWLAN` 时加 `CPWM2_MSK`；
  - 厂商默认 **屏蔽** `TXERR/RXERR/TXFOVW/RXFOVW/TXBCN/TXBCNERR/BCNERLY/C2HCMD/HSISR/GTINT/ATIMEND` 等。
- `InitSysInterrupt8188FSdio()`：`SysIntrMask=0`；`EnableInterrupt8188FSdio()` 写 local `HIMR`（4 字节），并写 `REG_HSIMR`，最后写 `REG_C2HEVT_CLEAR(0x1AF)=C2H_EVT_HOST_CLOSE` 清除启动前遗留 C2H。
- `ClearInterrupt8188FSdio()`：对 `pHalData->sdio_hisr & MASK_SDIO_HISR_CLEAR` 写 local `HISR` 4 字节，写 1 清除；`ClearSysInterrupt8188FSdio()` 写 `REG_HSISR`。
- `sd_int_hdl()` -> `ReadInterrupt8188FSdio()`（读取 `HISR`，并按需读取 `RX0_REQ_LEN`）-> `sd_int_dpc()`：
  - `HISR_RX_REQUEST`：调用 `sd_recv()` 从 RX0 FIFO 读取 `RX0_REQ_LEN` 长度数据；如果长度高字节为 0/低字节为 0，厂商 `CMD52_ACCESS_HISR_RX_REQ_LEN` 走特殊二次读取（本驱动已统一用 4 字节 CMD53，不再需要）。
  - `HISR_AVAL`：TX available 中断，唤醒 TX 线程（本驱动通过 workqueue 轮询 free page/OQT）。
  - `HISR_CPWM1/2`：LPS 握手（本驱动未用）。
- `sd_recv()` 读取流程（`sdio_ops.c:1526`）：
  - 读 `RX0_REQ_LEN` 得到 `size`；
  - `sd_recv_rxfifo()` 分配 buf 并读取 FIFO（按序列递增）；
  - `sd_rxhandler()` 解析每个 RX descriptor，可能一包内有多个 MPDU（RX buffer aggregation）。

本驱动的优化策略（在 `wifi/mac80211/rtl8189ftv_rx.c`）：在 IRQ 回调先屏蔽 `HIMR.RX_REQUEST`，调度高优先级 worker；worker 排空 FIFO 后再恢复 HIMR，避免 DAT1 持续拉低导致 `ksdioirqd` 风暴（对应用户现场实测，不是厂商原实现）。

### 8.3 RX 聚合与缓冲

- `include/rtl8188f_hal.h`：
  - `PAGE_SIZE_TX_8188F = 128`（TX 页）、`PAGE_SIZE_RX_8188F = 8`；
  - `RX_DMA_SIZE_8188F = 0x4000`（16 KiB）；
  - `RX_DMA_RESERVED_SIZE_8188F = 0x80`（若启用 `CONFIG_FW_C2H_DEBUG` 则 0x100）；
  - `RX_DMA_BOUNDARY_8188F = RX_DMA_SIZE - RX_DMA_RESERVED_SIZE - 1 = 0x3F7F`；
- `include/rtl8188f_recv.h`：
  - SDIO 下 `MAX_RECVBUF_SZ = _RND(RX_DMA_BOUNDARY_8188F + 1, 8) = 0x3F80`（16256 字节）；
  - `MAX_RECVBUF_SZ` 通过 `HAL_DEF_MAX_RECVBUF_SZ` 返回，厂商 RX buf 分配使用此值。
- SDIO RX 聚合寄存器：
  - `REG_RXDMA_AGG_PG_TH(0x280) = (1<<8) | 0x0F`；
  - `REG_TRXDMA_CTRL(0x10C) |= RXDMA_AGG_EN`；
  - `REG_RXDMA_MODE_CTRL_8188F(0x290) = RXDMA_AGG_MODE_EN(BIT1) | (3<<2) | (0<<4)`。
- 当单个 `RX0_REQ_LEN` 包含多帧时，厂商 `rtl8189fs_recv.c` 按 descriptor 长度逐帧消费；当设置 `CONFIG_SDIO_RECVBUF_AGGREGATION` 时上层一次可收到聚合 buffer，mac80211 驱动可按需逐帧解析并 `ieee80211_rx_irqsafe()`。

### 8.4 TX 页、队列与 OQT 流控

`include/rtl8188f_hal.h`：

- `TX_PAGE_SIZE = 128 B`；`TX_TOTAL_PAGE_NUMBER_8188F = 0xFF - BCNQ_PAGE_NUM(0x08) - WOWLAN_PAGE_NUM(0) = 0xF7 = 247`。
- 普通模式：`NORMAL_PAGE_NUM_HPQ = 0x0C`、`LPQ = 0x02`、`NPQ = 0x02`，`numPubQ = 247 - 12 - 2 - 2 = 231 = 0xE7`；WMM 模式 `HPQ=0x30`、`LPQ=0x20`、`NPQ=0x20`，`numPubQ = 135 = 0x87`；写 `REG_RQPN` 的 `_HPQ/_LPQ/_PUBQ` + `LD_RQPN`，`REG_RQPN_NPQ` 的 `_NPQ`。`TX_PAGE_BOUNDARY_8188F = TX_TOTAL_PAGE_NUMBER_8188F + 1 = 0xF8`。
- `WMM_NORMAL_PAGE_NUM_{HPQ,LPQ,NPQ}_8188F = 0x30/0x20/0x20`；`TX_PAGE_BOUNDARY_8188F` 与 `WMM_NORMAL_TX_PAGE_BOUNDARY_8188F` 见 `include/rtl8188f_hal.h`。
- `SDIO_TX_DIV_NUM = 2`；`BCNQ_PAGE_NUM = MAX_BEACON_LEN/128 + 6`（最大 Beacon 长度相关）。
- 选择队列：
  - `QSLT_BE=0, QSLT_BK=2, QSLT_VI=5, QSLT_VO=7, QSLT_MGNT=0x12, QSLT_BCN=0x10`（见 `include/rtl8188f_xmit.h`）。
- `FREE_TXPG` 读 8 字节：每 2 字节取低字节（`[0]=HI, [2]=MID, [4]=LO, [6]=PUB`）；`AC_OQT_FREEPG(0x2A)` 读 AC OQT 空闲空间。
- `rtl8189fs_xmit.c:rtw_sdio_wait_enough_TxOQT_space(agg_num)`：等待 `SdioTxOQTFreeSpace >= agg_num`（每次 sleep 1 ms、最多 60 次）；还有 `HalQueryTxBufferStatus8188FSdio()`/`HalQueryTxOQTBufferStatus8188FSdio()` 更新软件缓存。
- `_dequeue_writeport()` 按队列检查 free page；TX 页不足时等待或重排入队，不在原子上下文阻塞。

---

## 9. TX 描述符与发送路径

### 9.1 TX 描述符（40 字节，`struct tx_desc` / `include/rtl8188f_xmit.h`）

字节序为 little-endian，下面按 dword 列出（括号内为 bit）：

| Dword | 字段 | 位置 | 说明 |
| --- | --- | --- | --- |
| 0 | `PKT_SIZE` | `[15:0]` | 802.11 payload 长度（不含 40B descriptor） |
| 0 | `OFFSET` | `[23:16]` | 通常 `0x28`（40） |
| 0 | `BMC` | `24` | 组播/广播 |
| 0 | `HTC` | `25` | HT control |
| 0 | `LAST_SEG` | `26` | 最后一个 buffer segment |
| 0 | `FIRST_SEG` | `27` | 第一个 segment |
| 0 | `LINIP` | `28` | 线性 IP 包标志 |
| 0 | `NO_ACM` | `29` | 不受 ACM 限制 |
| 0 | `GF` | `30` | Greenfield |
| 0 | `OWN` | `31` | SDIO 路径不置位（与 USB 不同，厂商 `fill_default_txdesc` 也不置） |
| 1 | `MACID` | `[6:0]` | 目标 station MACID |
| 1 | `QUEUE_SEL` | `[12:8]` | `QSLT_*`（BE=0, BK=2, VI=5, VO=7, MGNT=0x12, BCN=0x10） |
| 1 | `RATE_ID` | `[20:16]` | 速率表 ID（见 9.3） |
| 1 | `EN_DESC_ID` | `21` | 使能 descriptor ID（BMC 组密钥时用 CAM 索引） |
| 1 | `SEC_TYPE` | `[23:22]` | 0=NONE，1=WEP/TKIP，2=SMS4，3=AES/CCMP |
| 2 | `AGG_ENABLE` | `12` | 允许 A-MPDU 聚合 |
| 2 | `AGG_BREAK` | `16` | 禁止聚合（单帧） |
| 2 | `SPE_RPT` | `19` | 特殊 TX report（CCX/ACK report） |
| 2 | `AMPDU_DENSITY` | `[22:20]` | A-MPDU density |
| 3 | `USE_RATE` | `8` | 使用软件 `TX_RATE`；置 0 则用固件 RA |
| 3 | `DISABLE_FB` | `10` | 禁用 rate fallback（注意：本驱动单播不置位） |
| 3 | `CTS2SELF` | `11` | CTS-to-self |
| 3 | `RTS_ENABLE` | `12` | RTS |
| 3 | `HW_RTS` | `13` | 硬件 RTS |
| 3 | `USE_MAX_LEN` | `16` | 使用 `MAX_AGG_NUM`/`AMPDU_MAX_TIME` |
| 3 | `MAX_AGG_NUM` | `[21:17]` | A-MPDU 最大聚合数（`0x1F`） |
| 3 | `AMPDU_MAX_TIME` | `[31:24]` | A-MPDU 最长时长 |
| 4 | `TX_RATE` | `[6:0]` | 硬件 rate：CCK/OFDM 0–11，HT MCS0–7 为 `0x0C + mcs` |
| 4 | `DATA_RATE_FB_LIMIT` | `[12:8]` | 数据 fallback 上限（默认 `0x1F`） |
| 4 | `RETRY_LIMIT_ENABLE` | `17` | 使能 `DATA_RETRY_LIMIT` |
| 4 | `DATA_RETRY_LIMIT` | `[23:18]` | 数据重试次数（管理帧 6/12） |
| 4 | `RTS_RATE` | `[28:24]` | RTS rate |
| 5 | `DATA_SC` | `[3:0]` | 辅信道（above=2, below=1；20M=0） |
| 5 | `DATA_SHORT` | `4` | short GI / CCK short preamble |
| 5 | `DATA_BW` | `[6:5]` | 0=20M，1=40M |
| 5 | `RTS_SC` | `[16:13]` | RTS 辅信道 |
| 6 | `SW_DEFINE` | `[11:0]` | 软件定义字段（TX report 回显用） |
| 7 | `CHECKSUM` | `[15:0]` | 16-bit XOR checksum（见下） |
| 7 | `SDIO_TXSEQ` | `[23:16]` | SDIO TX sequence（厂商保留/调试） |
| 7 | `AGG_NUM` | `[31:24]` | SDIO 多帧聚合数（首帧填入 `k`） |
| 8 | `HWSEQ_EN` | `15` | 硬件序列号使能 |
| 8 | 其它 | — | 保留 |
| 9 | `SEQ` | `[23:12]` | 硬件/软件序列号 |

**Checksum 算法**（`rtl8188f_cal_txdesc_chksum()`，`hal/rtl8188f/rtl8188f_hal_init.c:902`）：

```c
ptxdesc->txdw7 &= cpu_to_le32(0xffff0000); /* clear low 16 */
checksum = 0;
for (i = 0; i < 16; i++)
    checksum ^= le16_to_cpu(((u16 *)ptxdesc)[i]); /* first 32 bytes */
ptxdesc->txdw7 |= cpu_to_le32(checksum & 0xffff);
```

即只校验前 32 字节（descriptor 前 8 个 dword），与 descriptor 长度无关；聚合时首帧填充 `agg_num=k` 后要重新算 checksum（厂商 `rtl8188f_update_txdesc()` 先 `rtl8188f_fill_default_txdesc()` 再 `rtl8188f_cal_txdesc_chksum()`）。

### 9.2 填充规则（`rtl8188f_fill_default_txdesc()`）

`hal/rtl8188f/rtl8188f_hal_init.c:4136`：

- 清零 40 字节；默认 `DATA_FRAMETAG`：
  - 写 MACID/RATE_ID/QUEUE_SEL/SEQ/SEC_TYPE。
  - 组播/广播调用 `fill_txdesc_force_bmc_camid()`（强制使用 CAM/组密钥 MACID）。
  - `fill_txdesc_vcs_8188f()`：按 `pattrib->vcs_mode` 设置 RTS/CTS2SELF/HW_RTS。
  - 非 EAPOL (`0x888E`)、ARP (`0x0806`)、DHCP 的数据：
    - `ampdu_en` -> `AGG_ENABLE=1`，`MAX_AGG_NUM=0x1F`，`AMPDU_DENSITY=ampdu_spacing`；
    - 否则 `AGG_BREAK=1`。
    - `fill_txdesc_phy_8188f()` 设置 `DATA_BW`/`DATA_SC`（40M 时按 `BWMapping_8188F()` 与 `SCMapping_8188F()`）。
    - `DATA_RATE_FB_LIMIT=0x1F`。
    - `fw_ractrl == FALSE`（或 `INIDATA_RATE` 有效）时才置 `USE_RATE=1` + `DATA_SHORT` + `TX_RATE`；**默认固件下载后 `fw_ractrl=TRUE`，所以常规数据不写 `USE_RATE/TX_RATE`，交给固件 RA**。
    - 广播/组播：`USE_RATE=1` + `TX_RATE = MRateToHwRate(rate)` + `DISABLE_FB=1`（组播固定速率）。
    - `ldpc`/`stbc` 按 `pattrib` 设置。
  - EAPOL/ARP/DHCP：
    - `AGG_BREAK=1`，`USE_RATE=1`，按 `preamble_mode` 设 `DATA_SHORT`，`TX_RATE = MRateToHwRate(pmlmeext->tx_rate)`（典型 1M）。
  - `CONFIG_SDIO_HCI` 下写 `AGG_NUM = pxmitframe->agg_num`（SDIO 多帧 coalesce 数）。
  - `CONFIG_TDLS` / `CONFIG_XMIT_ACK` 且 `ack_report` 时置 `SPE_RPT=1`、`SW_DEFINE = seq_no`。
  - `MGNT_FRAMETAG`：`USE_RATE=1`、`RETRY_LIMIT_ENABLE=1`、`DATA_RETRY_LIMIT=6`（retry_ctrl）或 `12`、`TX_RATE=rate`、`MBSSID=mbssid&0xF`；`ack_report` 时同样置 `SPE_RPT/SW_DEFINE`。
  - `MP_FRAMETAG` 仅在 `CONFIG_MP_INCLUDED` 使用（本驱动不移植）。
- `fill_txdesc_vcs_8188f()`：`vcs_mode` 与 RTS/CTS 位映射；因本驱动不使用硬件 CTS/RTS（除 mac80211 明确要求），可忽略。
- `rtl8188f_update_txdesc()`：每帧填充后再算 checksum；SDIO 多帧聚合时对每帧都调用，聚合首帧最后以 `agg_num=k` 重算（`xmit_xmitframes()` 中先设 `pframe->agg_num=k` 再 `rtl8188f_update_txdesc(pframe,...)`）。

### 9.3 RATE_ID / 速率映射

`include/ieee80211.h` 的 `RATEID_IDX_*`：

| 名称 | 值 | 场景 |
| --- | --- | --- |
| `RATEID_IDX_BGN_40M_2SS` | 0 | 2SS 40M |
| `RATEID_IDX_BGN_40M_1SS` | 1 | 1SS 40M |
| `RATEID_IDX_BGN_20M_2SS_BN` | 2 | 2SS 20M |
| `RATEID_IDX_BGN_20M_1SS_BN` | 3 | 1SS 20M |
| `RATEID_IDX_GN_N2SS` | 4 | 11g/n 2SS |
| `RATEID_IDX_GN_N1SS` | 5 | 11g/n 1SS |
| `RATEID_IDX_BG` | 6 | 11b/g |
| `RATEID_IDX_G` | 7 | 11g |
| `RATEID_IDX_B` | 8 | 11b |

`MRateToHwRate()`（`hal/rtl8188f/rtl8188f_hal_init.c` / `include/hal_com.h`）映射为硬件 `DESC8188F_RATE*`（CCK/OFDM 0..11，HT MCS0..7 = 0x0C..0x13，VHT 不适用）。本驱动在 `rtl8189ftv_tx.c` 中使用相同 rate 编码，并用 `RATE_ID=1/3`（40M/20M 1SS）与 mac80211 `minstrel_ht` 选出的 MCS/带宽匹配。

### 9.4 SDIO 多帧聚合

`hal/rtl8188f/sdio/rtl8189fs_xmit.c`：

- `rtw_xmitframe_coalesce()` 把 802.11 帧与 40B descriptor 拼装到 `xmitbuf`，每帧对齐到 8 字节；`txlen = 40 + last_txcmdsz`，`pg_num = ceil(txlen/128)`。
- `xmit_xmitframes()` 在同一 AC、同一 STA 队列中，按以下上限聚合多帧：
  - 累计页数不超过 `max_xmit_len`（由 queue page 分配和 `rtw_hal_get_sdio_tx_max_length()` 决定）；
  - `k < rtw_hal_sdio_max_txoqt_free_space(adapter) - 1`（OQT 空闲空间限制）；
  - 仅同一 `qsel`/AC 可合并（`rtw_hal_busagg_qsel_check(pre_qsel, next_qsel)`）；
  - `MAX_XMITBUF_SZ` 在 SDIO 下为 20480 字节（`include/rtw_xmit.h`，不同总线条件编译值）。
- 首帧记 `pxmitbuf->priv_data`；`k` 递增后每帧 `rtl8188f_update_txdesc()`；最终把首帧 `agg_num=k` 并重新 `rtl8188f_update_txdesc()` 更新 checksum；下发给硬件的长度是第一帧起所有帧总长度（末尾 `RND(...,8)`）。
- `_dequeue_writeport()` 先查询 free page 并等待 OQT 空间，再调用 `rtw_write_port()` 一次 CMD53 写整块聚合。
- 本驱动对应实现在 `wifi/mac80211/rtl8189ftv_tx.c`，上限更保守（最多 16 帧 / 15 KiB，`TX_BUF_SIZE=20480`）；与厂商一样必须确保 **首帧 `agg_num` 与总长度/checksum 一致**。

---

## 10. RX 描述符、接收与 C2H

### 10.1 RX status descriptor（24 字节）

`include/rtl8188f_xmit.h` 的 `RT_8188F_RX_STATUS_DESC` 字段（`hal/rtl8188f/rtl8188f_rxdesc.c:rtl8188f_query_rx_desc_status()` 解析）：

| Dword | 字段 | 位置 | 说明 |
| --- | --- | --- | --- |
| 0 | `PKT_LEN` | `[13:0]` | 802.11 帧长度（不含 descriptor/drvinfo/shift） |
| 0 | `CRC32` | `14` | CRC 错误 |
| 0 | `ICV` | `15` | ICV 错误 |
| 0 | `DRVINFO_SIZE` | `[19:16]` | driver info 大小，单位 8 字节（本驱动寄存器设 4 -> 32B） |
| 0 | `SECURITY` | `[22:20]` | 硬件加密类型：0 none，1 WEP40，2 TKIP，3 CCMP? 等（以宏为准） |
| 0 | `QOS` | `23` | QoS 帧 |
| 0 | `SHIFT` | `[25:24]` | shift 字节数（单位 8 字节） |
| 0 | `PHY_STATUS` | `26` | 带 PHY status |
| 0 | `SWDEC` | `27` | 软件解密标志 |
| 0 | `LAST_SEG` | `28` | |
| 0 | `FIRST_SEG` | `29` | |
| 0 | `EOR` | `30` | 聚合 buffer 结束 |
| 0 | `OWN` | `31` | 硬件拥有 |
| 1 | `MACID` | `[6:0]` | |
| 1 | `TID` | `[11:8]` | QoS TID |
| 1 | `AMSDU` | `13` | A-MSDU |
| 1 | `RXID_MATCH` | `14` | |
| 1 | `PAGGR` | `15` | |
| 1 | `A1_FIT` | `[19:16]` | |
| 1 | `CHKERR` | `20` | |
| 1 | `IPVER` / `IS_TCPUDP` / `CHK_VLD` | `21/22/23` | |
| 1 | `PAM` / `PWR` / `MORE_DATA` / `MORE_FRAG` | `24/25/26/27` | |
| 1 | `TYPE` | `[29:28]` | |
| 1 | `MC` / `BC` | `30/31` | |
| 2 | `SEQ` | `[11:0]` | 序列号 |
| 2 | `FRAG` | `[15:12]` | 分片号 |
| 2 | `RX_IS_QOS` | `16` | |
| 2 | `IV_LEN` | `[23:18]` | |
| 2 | `RPT_SEL` | `28` | **1 = C2H packet**（关键） |
| 3 | `RX_RATE` | `[6:0]` | 接收速率 |
| 3 | `HTC` | `10` | |
| 3 | `EOSP` | `11` | |
| 3 | `BSSID_FIT` | `[13:12]` | |
| 5 | `TSFL` | 32 | 接收时间戳低位 |
| 6（offset 16） | `SMPL`/`LDPC`/`STBC`/`BW` | `BW[5:4]` | PHY 信息 |
| 描述符后 | driver info / shift / payload | — | 普通帧按 `drvinfo_sz + shift_sz` 偏移；C2H（`RPT_SEL=1`）紧跟 descriptor，无 drvinfo/shift |

### 10.2 解析规则与 C2H

- 普通 RX 帧（`RPT_SEL=0`）：
  - `drvinfo_sz = DRVINFO_SIZE << 3`；
  - `shift_sz = SHIFT << 3`（或按厂商 `SHIFT_SZ` 公式）；
  - 有效载荷起始于 `RXDESC_SIZE(24) + drvinfo_sz + shift_sz`，下一帧偏移为 `RND4/8?`（厂商 `sd_recv()` 按 `RXDESC_SIZE + drvinfo_sz + shift_sz + pkt_len` 对齐推进，SDIO 聚合内按 `EOR`/`LAST_SEG` 判断结束）。
- C2H 帧（`RPT_SEL=1`）：
  - 只使用 `pkt_len`；**没有 drvinfo/shift 字段**，偏移固定为 descriptor 之后；
  - `hal/rtl8188f/rtl8188f_rxdesc.c:rtl8188f_query_rx_desc_status()` 对 C2H 设置 `is_c2h_packet=TRUE`，`rtl8189fs_recv.c` 只按 `pkt_len` 前进；
  - C2H payload 首字节为 C2H event ID/header（如 `0x03 = C2H_CCX_TX_RPT`），本驱动 `rtl8189ftv_tx_report_c2h()` 解析 `payload[6..7]` 回显 `SW_DEFINE`。
- 本驱动 `rtl8189ftv_rx.c` 已修复此前 C2H descriptor 当作普通帧加 drvinfo/shift 导致后续帧错位的问题；若新增 C2H 处理，必须继续保持 `RPT_SEL=1` 的特殊分支。

### 10.3 RX 聚合与结束符

- `RX_DMA_SIZE_8188F=0x4000`，`MAX_RECVBUF_SZ=0x3F80`；一次 `sd_recv()` 可能读取多帧（RX buffer aggregation），逐帧用 `RXDESC_SIZE + drvinfo + shift + pkt_len` 推进，`EOR` 标识 buffer 最后一个帧。
- `hal/rtl8188f/sdio/rtl8189fs_recv.c` 的 `rtl8188fs_recv_hdl()` 负责从 RX buffer 里取出帧并上交 `core/rtw_recv.c`；本驱动直接解析 descriptor 并把数据帧/管理帧交给 mac80211。

---

## 11. H2C / C2H

### 11.1 H2C mailbox

`hal/rtl8188f/rtl8188f_cmd.c:FillH2CCmd8188F()`：

- H2C 包格式（注释）：
  ```text
  | 31-8 h2c_msg | 7-5 Class | 4-0 CMD_ID |
  ```
  实际写入 mailbox 时 `h2c[0] = ElementID`（命令 ID），`h2c[1..] = payload`；4 个 mailbox：
  - `REG_HMEBOX_0 = 0x1D0`（`MESSAGE_BOX_SIZE=4` 字节；payload 的前 4 字节），`REG_HMEBOX_EXT0 = 0x1F0`（后续扩展 payload 4 字节）；
  - `REG_HMTFR = 0x1CC`，bit `h2c_box_num` 为 1 表示 mailbox 仍被固件占用；`_is_fw_read_cmd_down()` 轮询该位为 0；
  - 写完后 `LastHMEBoxNum = (box+1) % MAX_H2C_BOX_NUMS(4)`。
- 源码中实际使用的命令（`include/rtl8188f_cmd.h` + `rtl8188f_cmd.c`）：
  - `H2C_8188F_MEDIA_STATUS_RPT=0x01`（`rtl8188f_set_FwJoinBssRpt_cmd()`：payload byte0 `conn_state | (role<<4)`，byte1 macid）；
  - `H2C_8188F_SET_PWR_MODE=0x20`、`PS_TUNING_PARA=0x21`、`INACTIVE_PS=0x27`、`BT_MP_OPER=0x67`；
  - `H2C_8188F_AP_REQ_TXRPT=0x43`（`rtl8188f_set_FwAPReqRPT_cmd()`）；
  - `H2C_8188F_RESET_TSF=0xC0`；
  - `H2C_8188F_MACID_CFG=0x40` 仅在头文件定义（含 `RAID/SGI/BW/NO_UPDATE/VHT/DISPT/DISRA/RATE_MASK0..3` 宏），**v5.15.6 的 C 文件中未找到调用**；
  - `H2C_8188F_AP_REQ_TXRPT` 的发送路径在 `rtl8188f_cmd.c:396`，但某些调用点（如 AP 请求 TXRPT）在 v5.15.6 中有 `#if 0`/条件编译，需按具体需要确认。
- `H2C_8188F_MACID_CFG` payload 布局（若未来需要移植固件 RA/rate mask）：
  - byte0 MACID；
  - byte1 `RAID[4:0]`、`SGI_EN bit7`；
  - byte2 `BW[1:0]`、`NO_UPDATE bit3`、`VHT_EN[5:4]`、`DISPT bit6`、`DISRA bit7`；
  - byte3..6 `RATE_MASK0..3`。
- 本驱动当前对每个客户端发送 H2C 0x40 并置 `DISPT|DISRA`，由 mac80211 控制速率；与 v5.15.6 厂商“默认固件 RA”不同，详见 14 节。

### 11.2 C2H

- C2H 作为 RX 包（`RX status RPT_SEL=1`）提交，payload 首字节是 event ID（`C2H_EVT` 在 `hal/hal_com_c2h.h`）：
  - `C2H_CCX_TX_RPT=0x03`：payload 长度 8 字节；byte0 bit6 = life time over、bit7 = retry over；payload byte6/7 回显 `SW_DEFINE` 12 位 report ID；
  - `C2H_AP_REQ_TXRPT=0x04`；
  - 其它如 `C2H_IQK_FINISH=0x11`、`C2H_FW_SCAN_COMPLETE=0x07`、`C2H_RA_RPT=0x0C`、`C2H_MAC_HIDDEN_RPT=0x19` 等（本驱动一般不处理）。
- `hal/hal_com.c:rtw_hal_c2h_pkt_pre_hdl()`：解析 C2H header（ID/SEQ/PLEN/PAYLOAD）后交给 `c2h_handler_8188f()`（`hal/rtl8188f/rtl8188f_hal_init.c:4692`），仅处理 `C2H_CCX_TX_RPT` -> `CCX_FwC2HTxRpt_8188f()`。
- `REG_C2HEVT_CLEAR(0x1AF)`：初始化时写 `C2H_EVT_HOST_CLOSE` 清除启动前事件；本驱动未实现完整 C2H 中断寄存器模式，只使用 RX packet 模式的 C2H descriptor。

---

## 12. Beacon / AP / CAM / 加密

### 12.1 Beacon 与 AP 初始化

`hal/rtl8188f/rtl8188f_hal_init.c`：

- `rtl8188f_InitBeaconParameters()`：
  - `REG_BCN_CTRL(0x550)` 写 `DIS_TSF_UDT`（port0 和 port1 同写，`0x1010`；`CONFIG_BT_COEXIST` 时加 `EN_BCN_FUNCTION`）；
  - `REG_TBTT_PROHIBIT(0x540)` setup/hold 时间（宏 `TBTT_PROHIBIT_SETUP_TIME`/`HOLD_TIME_STOP_BCN`）；
  - 非 STA 模式（AP）写 `REG_DRVERLYINT=5`（`DRIVER_EARLY_INT_TIME_8188F`）；
  - `REG_BCNDMATIM=2`（`BCN_DMA_ATIME_INT_TIME_8188F`）；
  - `REG_BCNTCFG=0x4413`（Beacon 竞争 AIFS 最大）。
- `rtl8188f_SetBeaconRelatedRegisters()`：
  - `REG_ATIMWND=2`；
  - 写 `BCN_INTERVAL`；
  - `InitBeaconParameters()`；
  - `REG_SLOT=0x09`；
  - `REG_TCR` 清/置 `TSFRST` 复位 TSF；
  - AP/Ad-hoc/Mesh 模式写 `REG_RXTSF_OFFSET_CCK/OFDM = 0x50`（0x55E/0x55F）；
  - `_BeaconFunctionEnable()`：
    - 写 `REG_BCN_CTRL` 低字节 = `DIS_TSF_UDT | EN_BCN_FUNCTION | DIS_BCNQ_SUB` = `0x1A`（port0）；
    - `REG_RD_CTRL+1(0x525)=0x6F`；
  - `ResumeTxBeacon()`（启动 Beacon 发送）；
  - 再置 `DIS_BCNQ_SUB`。
- `HW_VAR_BCN_VALID` 判断：`REG_TDECTRL+2` bit0（port0；port1 为 `REG_DWBCN1_CTRL+2` bit0）。
- 本驱动 AP 启动用 `ieee80211_beacon_get()` 取模板，`queue_sel=0x10` 经 HIQ 发送并轮询 `BCN_VALID`；`start_ap` 写 `RD_CTRL+1=0x6F`、`RXTSF_OFFSET=0x50` 等，与上述一致。本驱动在 `BCN_CTRL` 中额外使用 `ENABLE|MBSSID|TX_RPT` 的现有实现，需保持与 `BCN_VALID` 轮询配合。

### 12.2 CAM / 密钥

- `include/rtl8188f_hal.h` / `include/hal_com_reg.h`：16 个 CAM 项；本驱动 `wifi/mac80211/rtl8189ftv_crypto.c` 的寄存器序列：
  - `CAM_CMD=0x670`（bit31 轮询、bit16 写、地址 `(idx<<3)+j`）；
  - `CAM_WRITE=0x674`；
  - `SECURITY_CFG=0x680`；
  - 每项 8 个 dword，j=0 为 `ctrl | mac[0..1]`，j=1 为 `mac[2..5]`，j=2..5 为 16B key，j=6/7 写 0；
  - `ctrl`: valid bit15、group bit6、cipher bits[5:2]（WEP40=1/TKIP=2/CCMP=4/WEP104=5）、keyidx bits[1:0]。
- 厂商 `core/rtw_ap.c` / `core/rtw_mlme_ext.c` 选择 CAM MAC：
  - pairwise：STA 地址；
  - AP 组密钥：AP 本机 MAC；
  - STA 组密钥：BSSID/AP 地址；
  - 广播/组播使用组密钥时 TX descriptor 置 `EN_DESC_ID` + `MACID` 指向 CAM 索引；
  - `SEC_TYPE`（TX desc dword1 bits[23:22]）设置 WEP/TKIP=1、CCMP=3；`SECURITY_CFG` 写 `0xCF`，`CR bit9` 置位。
- 本驱动支持 16 项 CAM 硬件 WEP/TKIP/CCMP；CCMP-256/GCMP/BIP 由 mac80211 软件/CE 兼容，厂商 v5.15.6 的 CAM 也只支持到 WEP/TKIP/CCMP/SMS4，不提供 GCMP/CCMP-256 硬件加速。

---

## 13. Survey / CLM / Noise（`get_survey` 参考）

`hal/phydm/phydm_ccx.c`（8188F 属于 11N 系列，使用 `0x890`/`0x894`/`0x8b4`/`0x8d0`）：

- `phydm_ccx_hw_restart()`：
  - `0x890` bits[2:0]=0、`BIT8=0 -> 1` 重启 NHM/CLM/FAHM（清态）；
- `phydm_clm_setting(period /*4us 单位*/)`：写 `REG 0x894` 低 16 位（`R_0x894`，`MASKLWORD`）；周期为 4 µs 采样单位；
- `phydm_clm_trigger()`：`0x890 BIT0 = 0 -> 1`（先清后置）；置 `clm_ongoing`；
- `phydm_clm_check_rdy()`：读 `0x8B4 BIT16`（8188F/11N 系列；8710B/8721D 为 BIT24）；
- `phydm_clm_get_result()`：读 `0x8D0` 低 16 位（单位 4 µs），`clm_ratio = result * 100 / period`；
- `phydm_clm_get_result()` 读结果前会清 `0x890 BIT0`；失败时释放 racing。

Noise monitor（`hal/phydm/phydm_noisemonitor.c:odm_inband_noise_monitor_n()`）：

- 每 5 µs 采样一次 `0x8F8` 低字节（路径 A）；
- 值按 `s8` 符号扩展、`/2` 后平均（`VALID_CNT` 次）；
- `noise = (s8)(-110 + (0xC50 & 0x7F) + avg_noise)`；采样前会锁存 `0x80C BIT25`，采样结束恢复 DIG/IGI。

本驱动 `wifi/mac80211/rtl8189ftv_survey.c` 实现 `.get_survey` 使用的硬件 CLM/noise 寄存器即来自上述 phydm 函数；`docs/` 中的 M9/测试记录有实测值。移植/修改 survey 时保持：**CLM restart -> setting(0x894) -> trigger(0x890 bit0) -> 轮询 0x8B4 bit16 -> 读 0x8D0，且采样结束清 0x890 bit0**。

---

## 14. 与当前 `rtl8189ftv-mac80211` 的对照与移植注意

### 14.1 已移植 / 对应实现

| 厂商参考 | 当前驱动文件 | 备注 |
| --- | --- | --- |
| 上电/下电序列 `Hal8188FPwrSeq.c` | `platform/rtl8189ftv_pwrseq.c` | 简化上电，未做完整 LPS/下电 |
| 固件下载 `rtl8188f_FirmwareDownload` | `firmware/rtl8189ftv_fw.c` + `firmware/rtl8189ftv_fw.bin` | 优先外部文件 `rtlwifi/rtl8189ftv_fw.bin`，回退 `rtl8188fufw.bin` |
| eFuse 几何/字段 `hal_ReadEFuse_WiFi` | `platform/rtl8189ftv_efuse.c` | 本板只 18 字节有效；MAC 用 DT `local-mac-address` |
| MAC 表/MAC 设置 | `platform/rtl8189ftv_mac.c` | RCR/EDCA/重试/队列/LLT 等 |
| PHY/AGC/RadioA 表、RF 3-wire | `platform/rtl8189ftv_phy.c` | 已同步 v5.15.6 表（条目数与条件表处理略有差异，见下） |
| `phy_PostSetBwMode8188F` / `PHY_RF6052SetBandwidth8188F` | `platform/rtl8189ftv_phy.c` | 20/40M、RF 0x1B/0x1C SDIO 值 |
| `phy_SpurCalibration_8188F` | `platform/rtl8189ftv_phy.c` | 表值和 C40/D40/D44/D4C 已移植；通道参数选择见 14.2 |
| `halrf_8188f.c` path-A TX/RX IQK | `platform/rtl8189ftv_phy.c` | 首次 `ops_start()` 执行；未移植周期 thermal/DM |
| SDIO 地址/寄存器/CMD52/CMD53 | `transport/sdio/rtl8189ftv_sdio.c` | 单次 8B/4B CMD53 等优化 |
| TX 40B descriptor / checksum | `wifi/mac80211/rtl8189ftv_tx.c` | 使用 mac80211 minstrel，保留 `USE_DRIVER_RATE` |
| RX 24B descriptor / C2H 解析 | `wifi/mac80211/rtl8189ftv_rx.c` | 支持 `RPT_SEL=1` 特殊路径 |
| H2C mailbox | `wifi/mac80211/rtl8189ftv_tx.c` | 0x01/0x40；当前置 `DISPT|DISRA` |
| CLM/noise | `wifi/mac80211/rtl8189ftv_survey.c` | `.get_survey` |

### 14.2 关键差异 / 待验证项

1. **主信道 vs 中心信道（HT40 必读）**
   - v5.15.6 厂商：`set_channel_bwmode()` 把主信道换算为 `center_ch`，HAL 中 `current_channel=center_ch`；`phy_SwChnl8188F()` 写 RF 0x18 用中心信道并调 spur(中心)，TX 功率分组也用中心信道。
   - 主线 `rtl8xxxu/8188f.c`：先写主信道并做 spur(主信道)、TX 功率按主信道；最后 RF 0x18 才写中心信道。
   - 当前驱动：按 `rtl8xxxu` 顺序（`rtl8189ftv_phy_config_channel()`：RF 0x18 主信道 -> spur(primary) -> PostSetBw -> final RF 0x18 center|BW；TX power 用 primary）。此前修改驱动时的记录把“vendor 使用主信道”写成了结论，**该结论与 v5.15.6 实际代码不符**；但当时 HT40 改善是同时伴随 RF 0x18 读-改-写（保留 bits14..12）和 IQK，不能归因于 primary/center。下次改 HT40 时应在同一板、同一信道（如主 6/中心 8）做 A/B：分别采用 v5.15.6 的 center 方案与当前 primary 方案，记录 spur/notch、TX 功率组和吞吐。
2. **固件 RA vs mac80211 minstrel**
   - v5.15.6 下载成功后 `fw_ractrl=TRUE`，常规数据 TX descriptor 不写 `USE_RATE`，RA 在固件里；`rtl8188f_fill_default_txdesc()` 仅在 `fw_ractrl=FALSE` 时才填 `USE_RATE/TX_RATE`。`H2C_8188F_MACID_CFG(0x40)` 在 v5.15.6 中未实际调用。
   - 本驱动保留 mac80211 `minstrel_ht`（不设 `HAS_RATE_CONTROL`），TX descriptor 置 `USE_DRIVER_RATE=1`、`TX_RATE`、`RATE_ID`、SGI/BW；H2C 0x40 置 `DISPT|DISRA`。此前实测厂商固件 RA 在拥挤 2.4G 下退化到低 MCS/6Mbps 且与 40M `DATA_BW` 不匹配，故回退到 minstrel；若后续要改用固件 RA，需同时去掉 `USE_DRIVER_RATE`、清 `DISPT|DISRA`、补全 H2C 0x40 rate mask 并重新测试 HT40。
3. **H2C 0x40**
   - 头文件 `include/rtl8188f_cmd.h` 定义了完整 7 字节 payload（MACID/RAID/SGI/BW/NO_UPDATE/VHT/DISPT/DISRA/RATE_MASK0..3），但 v5.15.6 的 `hal/rtl8188f/rtl8188f_cmd.c` 和 `core` 中搜索不到 `H2C_8188F_MACID_CFG` 调用；不要误以为厂商靠该命令配置固件 RA 掩码。主线 `rtl8xxxu` 才实际发 0x40 rate mask。
4. **RF 0x18 高位**
   - `PHY_RF6052SetBandwidth8188F()` 用 `RfRegChnlVal[0] & 0xfffff3ff` 修改 bits[11:10]，保留 bits14..12/bit15 等校准位；本驱动用读-改-写实现，实测 `0x7c06`（HT20 ch6）/`0x7408`（HT40 主6/中心8）。不要直接写 `channel | BW`。
5. **SDIO 专用 RF 值**
   - `0x1B=0x00C6C`、`0x1C=0x00000/0x00800`；USB 的 `0x01C6C/0x01000` 不可用于本板。
6. **`phy_SetRegBW_8188F()` 未使用**
   - v5.15.6 中改写 `REG_TRXPTCL_CTL_8188F` 的函数没有调用点；带宽由 `REG_FPGA0/1_RF_MODE` + `PHY_RF6052SetBandwidth8188F()` 完成。此前本驱动实验 `TRXPTCL` 改动无效，已回退。
7. **C2H 解析**
   - `rpt_sel=1` 的 C2H 不能按普通帧加 `drvinfo/shift`；本驱动已修正。新增 C2H event 时先在 `RT_8188F_RX_STATUS_DESC` 检查 `RPT_SEL`，再按 `pkt_len` 取 payload。
8. **RX0_REQ_LEN / HIMR**
   - 厂商 CMD52 读 2 字节低字节为 0 的 workaround 仅在 CMD52 路径存在；本驱动用 4 字节 CMD53 读取，不需要该 workaround。中断回调中必须先屏蔽 `HIMR.RX_REQUEST` 再调度 worker，worker 排空后再恢复，否则 `ksdioirqd` 风暴（见 Agent 经验 31）。
9. **SPI/SDIO 与 USB 的 TX descriptor 差异**
   - SDIO 不置 `OWN`；`DISABLE_FB` 对单播数据不要置位（本驱动实测设置后 TX 页/OQT 回收周期性停顿，吞吐 <5 Mbps）；`DATA_RATE_FB_LIMIT=0x1F`。
10. **SDIO 多帧聚合边界**
    - 厂商 `xmit_xmitframes()` 受 page/`max_xmit_len`、`max_txoqt_free_space - 1` 和同一 qsel 限制；首帧 `agg_num` 必须等于该批次帧数，并且首帧 checksum 必须用更新后的 `agg_num` 重新计算。
11. **表同步差异**
    - 本驱动 PHY/AGC/RadioA 表来自 `rtl8xxxu` + v5.15.6 覆盖，和厂商数组并非逐字节相同；已发现 `0xA08`、`0xA78`、`0xC84`、`0xE60` 等条目存在值差异。修改 PHY 初始化表时必须对照 `hal/phydm/rtl8188f/halhwimg8188f_bb.c` 和 `halhwimg8188f_rf.c`，并用实板验证，不要盲改全部表。
12. **不可直接编译的 vendor 框架**
    - Linux 6.12 已移除/改写 `complete_and_exit`、`prandom_u32`、`strlcpy`、`netif_napi_add` 四参数、`cfg80211_ops` key/beacon 回调等；厂商 `os_dep/linux` 需要大量兼容补丁，且其 WEXT/MP/P2P/WoWLAN/cfgvendor 与本驱动目标无关。**只提取纯寄存器序列/表/描述符定义。**
13. **`debug=4` / 打印洪泛**
    - 本驱动的 `DEBUG_TX` 逐帧打印在串口 console 下会阻塞并触发看门狗；调试时先 `dmesg -n 1`，或只保留聚合计数器。厂商驱动大量 `RTW_INFO` 也不适合高吞吐场景。

### 14.3 厂商有但本驱动当前未实现 / 暂不需要

- 周期性 `rtl8188f_HalDmWatchDog()`（DIG/EDCCA/thermal tracking/动态功率/IQK recovery）与 `rtl8188f_do_iqk` 温度触发；
- LPS/IPS/32K 省电、`H2C 0x20/0x21/0x27` 电源模式切换、`HRPWM1` 握手；
- AP WoWLAN、WOWLAN、P2P、TDLS、MCC、Miracast、BT 共存、WAPI、MP 测试模式；
- 完整 `CONFIG_TXPWR_LIMIT`、`txpwr_by_rate` 国家码/信道限制、KFree thermal/BB gain trim；
- 天线分集（8188F 默认关闭；本板只有一条 RF 路径）；
- 厂商 `CONFIG_EFUSE_CONFIG_FILE` 配置文件 fallback；
- 厂商 WEXT/ioctl/cfgvendor/私有 debugfs。

这些项目如需实现，应作为独立里程碑，并先确认是否会破坏当前 AP 吞吐与稳定性。

---

## 15. 后续开发建议

1. **以本文档定位寄存器/流程**：修改 `platform/rtl8189ftv_phy.c`、`platform/rtl8189ftv_mac.c`、`transport/sdio/rtl8189ftv_sdio.c` 前，先查本文对应章节与厂商函数；修改 TX/RX 描述符前对照 `include/rtl8188f_xmit.h` 与实际硬件回读。
2. **HT40 实验优先隔离变量**：
   - 保持 RF 0x18 读-改-写与 IQK；
   - A/B 只改变 spur/TX power 用 primary（当前，rtl8xxxu 风格）还是 center（v5.15.6 风格）；
   - 在干净信道/同一主信道下对比 `iw survey dump`、吞吐、TX 页/OQT 计数，避免把 OBSS 干扰误判为驱动 bug。
3. **修改后验证最小闭环**：`make` -> scp `.ko` -> 有线 SSH `wifi down; rmmod; insmod; wifi up`，检查 `dmesg` 无 oops/WARN、`mcufwdl` 成功、`RF_MODE_AG`/IQK 结果与吞吐；测试结束后清理临时文件并恢复板端配置。
4. **不要把本节之外的厂商框架代码直接复制进本仓库**；若确实需要新功能，先在本仓库建立对应模块并注明参考的 vendor 函数名/行号，保持 `mac80211` 边界清晰。

---

## 16. 常用符号速查

| 符号/寄存器 | 值/位置 | 说明 |
| --- | --- | --- |
| `FW_8188F_SIZE` | `0x8000` | 固件缓冲区上限（`include/rtl8188f_hal.h`） |
| `FW_8188F_START_ADDRESS` | `0x1000` | 固件下载 RAM 起始 |
| `MAX_DLFW_PAGE_SIZE` | `4096` | 固件页大小（`include/hal_com.h`） |
| `array_mp_8188f_fw_nic` | `20874` | NIC 固件（含 32B 头） |
| `EFUSE_REAL_CONTENT_LEN_8188F` | `256` | eFuse 物理长度 |
| `EFUSE_MAP_LEN_8188F` | `512` | eFuse 逻辑 map |
| `EEPROM_MAC_ADDR_8188FS` | `0x11A` | SDIO MAC 偏移 |
| `RX_DMA_SIZE_8188F` | `0x4000` | RX DMA 区大小 |
| `RX_DMA_BOUNDARY_8188F` | `0x3F7F` | RX 边界（保留 0x80） |
| `TX_TOTAL_PAGE_NUMBER_8188F` | `0xF7` (247) | TX 可用页数 |
| `TX_PAGE_BOUNDARY_8188F` | 见头文件 | TX 缓冲边界（每页 128B） |
| `REG_MCUFWDL` | `0x80` | bit0 8051 download enable，bit1 RDY，bit2 checksum，bit6 WINTINI_RDY，bit7 RAM_DL_SEL |
| `REG_HMETFR` | `0x1CC` | H2C mailbox free status |
| `REG_HMEBOX_0` / `_EXT0` | `0x1D0` / `0x1F0` | H2C mailbox |
| `SDIO_REG_HIMR/HISR` | local `0x0014/0x0018` | SDIO 中断 mask/status |
| `SDIO_REG_RX0_REQ_LEN` | local `0x001C` | RX FIFO 长度 |
| `SDIO_REG_FREE_TXPG` | local `0x0020` | 8 字节 free pages（HI/MID/LO/PUB） |
| `SDIO_REG_AC_OQT_FREEPG` | local `0x002A` | OQT 空闲空间 |
| `REG_RXDMA_AGG_PG_TH` | `0x0280` | RX 聚合阈值（`(1<<8)|0x0F`） |
| `REG_RXDMA_MODE_CTRL_8188F` | `0x0290` | RX 聚合模式（`BIT1|3<<2`） |
| `REG_SECONDARY_CCA_CTRL_8188F` | `0x0577` | 初始化写 `0x3` |
| `REG_BCNTCFG` | `0x510` | 初始化写 `0x4413` |
| `REG_BCN_CTRL` / `REG_RD_CTRL+1` | `0x550` / `0x525` | Beacon 控制 / AP `0x6F` |
| `REG_CCK0_SYSTEM` | `0xA00` | 40M `BIT4 = nCur40MhzPrimeSC >> 1` |
| `REG_DATA_SC_8188F` | `0x483` | 40M `DATA_SC`（above=2/below=1） |
| `REG_RRSR_8188F` | `0x440` | `[22:21]` 清 0 |
| `RF 0x18`（`RF_CHNLBW`） | `0x7c06` / `0x7408` 实测 | 必须读-改-写，保留 bits14..12 |
| `RF 0x1B` / `0x1C`（SDIO） | `0x00C6C` / `0x00000` 或 `0x00800` | 不能与 USB `0x01C6C/0x01000` 混用 |
| `C40` / `D40` / `D44` / `D4C` / `D2C` | 见 7.3 | spur/notch filter |
| `0x890/0x894/0x8B4/0x8D0` | 见第 13 节 | CLM 触发/周期/ready/结果 |
| `0x8F8/0xC50/0x80C` | 见第 13 节 | in-band noise 采样/IGI/锁存 |

---

*本文档仅用于本仓库内部开发参考；Realtek 厂商源码版权归其各自权利人所有，提取代码/寄存器时请遵守许可证。*
