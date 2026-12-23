# Agent.md

本文件面向在本仓库中工作的 AI 编程代理与开发者，定义项目背景、硬性约束、实现顺序、构建/验证方法和已知陷阱。开始修改代码前请完整阅读；如与用户当次指令冲突，以用户当次指令为准。

---

## 1. 任务与边界

将 Orange Pi Zero Plus（Allwinner H5）板载的 Realtek RTL8189FTV（SDIO，芯片代号 RTL8188F）无线网卡，从专有驱动 `rtl8189fs` 重写为原生 Linux `mac80211` 驱动。

- 本仓库：`$HOME/projects/rtl8189fs/rtl8189ftv-mac80211`
- 原厂商驱动只读参考：`$HOME/projects/rtl8189fs/rtl8189ES_linux`（版本 `v5.7.9_35795.20191128`）
- 当前 Realtek 参考源码：`$HOME/projects/rtl8189fs/rtl8189FS_linux_v5.15.6-11-g51d21ab4e.20230207`（版本 `v5.15.6-11-g51d21ab4e.20230207`）
- 本仓库对该参考源码的梳理：`docs/vendor-v5.15.6-reference.md`（固件/eFuse/SDIO/TX-RX 描述符/PHY 校准/寄存器速查）
- 对照 v5.15.6 的缺陷与性能改善清单：`docs/vendor-v5.15.6-improvements.md`（P0/P1 优先级、修复建议与验证顺序）
- P0-1 方案 2 实施计划：`docs/software-rate-control-plan.md`（mac80211 `minstrel_ht` 软件速率控制、真实 TX status、A-MPDU 分阶段方案）
- OpenWrt 源码：`$HOME/projects/openwrt`（当前分支 `openwrt-25.12.7-cust`，内核 `6.12.122`）

**只允许修改本仓库。** 除非用户明确要求，不要修改 `rtl8189ES_linux` 或 `openwrt` 中的任何文件。

当前状态：M0–M8、M9（AP 吞吐修复）及 SDIO RX 路径优化已完成。仓库已包含 Out-of-Tree 构建骨架、SDIO 寄存器读写、上电/下电序列、固件下载、eFuse 解析、MAC/BB/RF 初始化、LLT/队列初始化、`mac80211` 注册、RX 路径、TX 路径、STA/AP 模式、硬件 CAM 加密、M7 稳定性/性能清理验证、AMPDU 聚合与硬件 TX report，以及 M9 AP 吞吐修复。M9 改用 mac80211 `minstrel_ht` 软件速率控制、修复 TX 描述符 `DISABLE_FB`/`RATE_ID`/`SGI`、SDIO TX 多帧聚合、EDCA AIFS 时间编码、`RX0_REQ_LEN` 低字节为 0 的读法、C2H 描述符解析与 RX 中断屏蔽问题；移除 AP 丢包偏高的 `TX_AMSDU`/`SUPPORT_FAST_XMIT` 能力。实板 AP 模式 WPA2-CCMP 双向 TCP 约 14–27 Mbps、UDP 约 22 Mbps 0% 丢包，RX 无丢帧；STA/AP WPA2、DHCP、硬件加解密、GTK rekey、双客户端并发、60 秒长稳、20 次加载/卸载、15 次连续扫描、BA 会话与 C2H TX report 匹配均验证通过，无 WARN/oops，编译无 warning，`checkpatch.pl` 通过。测试记录见 `docs/m7-test-report.md`、`docs/m8-test-report.md` 与 `docs/m9-test-report.md`；2026-12-22 完成 SDIO RX 路径优化：`HISR`+`RX0_REQ_LEN` 单次 8 字节 CMD53、`RX0_REQ_LEN` 4 字节 CMD53、IRQ 屏蔽 `HIMR.RX_REQUEST` 并在 worker 排空 FIFO 后恢复，消除 `ksdioirqd` 忙等/中断风暴；实板 UDP 约 29/25 Mbps 0% 丢包、TCP 约 24/20–22 Mbps，`rx drop=0`。另已整理 vendor v5.15.6 8188F/RTL8189FS 源码参考文档 `docs/vendor-v5.15.6-reference.md`。2026-12-23 按 `docs/software-rate-control-plan.md` 完成 P0-1 方案 2 实现：移除 `HAS_RATE_CONTROL` 与固件 RA report，由 `minstrel_ht` 控制速率；单播描述符按 `control.rates[0]` 填 rate/BW/SGI，H2C `0x40` 使用 `DISPT|DISRA`；保留 A-MPDU，按速率统一分组并采用“整批同 ID + 每批采样一个代表 MPDU”的真实 CCX TX status，未采样帧不伪造 ACK，报告超时也不伪造失败。实板 AP HT20 信道 6 测得 board→host TCP 约 19–20 Mbps、UDP 约 20.6 Mbps、host→board TCP 约 22–27 Mbps，station 速率 MCS7 SGI，`tx report`/RX 统计及加载卸载正常；详细取舍与数据见计划文档第 8 节。后续工作为省电、LED/电源管理及更多客户端长稳等优化项。2026-12-23 完成 TX 吞吐/速率反馈修订：自适应 SPE_RPT 采样（低/非最高率 2 ms，稳定最高 MCS7+SGI+BW 后 25 ms）、`ampdu_len` 权重 status 与 report 全 slot 回退、严格按 `AGG_ENABLE` 聚合、无已关联非 HT STA 时 HT 数据帧省略 CTS-to-self；HT40/WPA3 实测 board→host UDP 73.1 Mbps、TCP receiver 63.2 Mbps，host→board UDP 86.3 Mbps、TCP receiver 69.5 Mbps，0 丢包；SDIO mmc0 50 MHz 4-bit high-speed；构建需用 sunxi linux-6.12.122 + `CONFIG_DEBUG_INFO_BTF_MODULES=`；详见 `docs/software-rate-control-plan.md` 第 8.4 节。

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
| 主机测试无线网卡 | 单客户端测试优先使用内置 `wlp0s20f3`；双客户端测试可临时使用内置 `wlp0s20f3` 与外置 USB `wlxa047d762edf1`。测试结束后必须删除临时 NetworkManager profile、恢复 `autoconnect` 设置，并至少把一块网卡恢复到既有 `CHULAI` / `CHULAI-2.4G` 连接，保证主机联网；不要修改/提交无线密码 |

关键事实：OpenWrt `openwrt-25.12.7-cust`（Linux 6.12.122）内核树 `.config` 中 **`CONFIG_MAC80211` / `CONFIG_CFG80211` 未编进内核**，实际 `mac80211.ko` / `cfg80211.ko` 来自 backports 6.18.67。不要用内核树里的 `net/mac80211` 头文件或默认 `Module.symvers` 编译本驱动，否则符号解析会失败。

板级硬件事实：

- SDIO 设备挂在 `&mmc1`（控制器 `1c10000.mmc`），4-bit，`non-removable`，子节点 `wifi@1`（function 1）。
- 板上实际枚举路径为 `/sys/bus/sdio/devices/mmc0:0001:1`（Linux host 编号，DT 节点 `mmc@1c10000/wifi@1`）；注意 SD 卡控制器 `1c0f000.mmc` 与 Wi-Fi 的 `mmcN` 编号会在重启间互换，OpenWrt `radio0` 配置应使用 `option macaddr '12:01:36:7c:3a:04'` 而不是 `option path .../mmcN...`（见经验 34）。
- SDIO ID：`0x024c:0xF179`，厂商驱动 `driver_data = RTL8188F`。
- 实板芯片识别（必须在上电后读取）：`REG_SYS_CFG=0x10441523`，`type=normal`、`cut=B`、`vendor=SMIC`、`rf=1T1R`。未上电时读取可能得到误导值（如 `0x4415xxxx`/`cut=A` 或 `0`）。
- 固件：优先加载仓库内 `firmware/rtl8189ftv_fw.bin`（Realtek v5.15.6 `array_mp_8188f_fw_nic`，20874 字节，header ver `0x000f`/subver `0x0002`，payload 20842 字节，SHA256 `ac0bb7ff18693b85ffbe7bdc03dde04595e9c0456f5f962b5f25a8d7580705ae`）。实板验证：`using firmware rtlwifi/rtl8189ftv_fw.bin (20874 bytes)`、`firmware header: sig=0x88f1 ver=0x000f subver=0x0002`、`firmware downloaded: 20842 bytes ... 120 ms`、`MCUFWDL=0x070505c6`。若文件不存在回退 `rtlwifi/rtl8188fufw.bin`（上游 v4.0）。板上需将 `firmware/rtl8189ftv_fw.bin` 放到 `/lib/firmware/rtlwifi/`。
- 本板 eFuse：物理内容仅 18 字节（两个 section，logical map 0x000–0x00f，`rtl_id=0x8129`），`0x11A` MAC 地址为 `0xff`，channel plan/tx power/crystal 字段为空；驱动在 eFuse MAC 无效时读取 SDIO 设备 DT 节点的 `local-mac-address`（U-Boot sunxi 由 H5 SID CRC32 生成并写入，本板为 `12:01:36:7c:3a:04`；eth0 为 `02:01:36:7c:3a:04`），无 DT MAC 时才回退随机 MAC；2.4G 功率段无效时按 v5.15.6 PG 默认值：CCK `0x22`、HT40 base `0x27`、`ofdm_diff=+4`、`ht20_diff=+2`（不要再用 `-1`），crystal cap 默认 `0x20`。
- SDIO RX/中断要点（M4 已验证）：
  - 本地寄存器：`SDIO_REG_HIMR=0x0014`、`HISR=0x0018`、`RX0_REQ_LEN=0x001C`（local device 0，偏移即 CMD52 地址）；HIMR 只需 `RX_REQUEST=BIT(0)`。
  - `sdio_claim_irq` 回调运行在 SDIO 核心线程中且 **host 已被 claim**，回调内不可调用会 `sdio_claim_host()` 的寄存器读写封装，但可直接调用 `sdio_memcpy_fromio()`/`sdio_memcpy_toio()` 批量收发本地寄存器。回调用一次 8 字节 CMD53 读取 `HISR`+`RX0_REQ_LEN`，清除需要清除的 HISR 状态位；有 RX 请求时先写 `HIMR` 低字节 0 屏蔽 `RX_REQUEST`，再 `queue_work(rtl->wq, &rx_work)`。worker 用 4 字节 CMD53 轮询 `RX0_REQ_LEN`、读取 RX FIFO，排空后写回 `HIMR=RX_REQUEST`。`rx_stop`/cleanup 先置 `rx_enabled=false`、释放 IRQ 并 `cancel_work_sync()`，最后再写 `HIMR=0`（避免 worker 末尾恢复中断的竞态）。
  - RX FIFO 通过 `WLAN_RX0FF_DEVICE_ID(7)`、`ftaddr=(7<<13)|(seq&3)` 读取；每次读取后 `seq++`；长度 `RND4`，大于 512 字节时按 512 字节块对齐读取（与厂商 `rtw_sdio_cmd53_align_size` 一致）。
  - RX 聚合：`REG_TRXDMA_CTRL(0x010C).BIT(2)`、`REG_RXDMA_AGG_PG_TH(0x0280)=0x010f`、`REG_RXDMA_MODE_CTRL(0x0290)` 置 `BIT(1)|(3<<2)`；单次 `RX0_REQ_LEN` 可包含多个 24 字节 descriptor 帧，按 `round_up(24 + drvinfo_sz + shift + pkt_len, 8)` 遍历；C2H（`rpt_sel=1`）描述符不含 drvinfo/shift，只按 `pkt_len` 前进。当前实现用 4 字节 CMD53 读 `RX0_REQ_LEN`，不会出现 CMD52 低字节被读成 0 的问题；若改用 CMD52 读 2 字节，需保留厂商的低字节二次读取 workaround。
  - 让硬件真正开始接收必须同时满足：`REG_CR(0x0100)` 置 `MACTXEN|MACRXEN`（BIT6|BIT7）、`REG_FPGA0_RF_MODE(0x0800)` 置 CCK/OFDM 使能（BIT24|BIT25）、`REG_RCR(0x0608)` 与 `REG_RXFLTMAP0/1/2` 配置允许管理帧；M3 最初遗漏了 MAC RX/TX 与 CCK/OFDM 位，M4 已补上。
  - 扫描/接口手动测试：驱动不自动创建 netdev，需 `iw phy "$phy" interface add wlan0 type managed` 后 `ip link set wlan0 up`。
- SDIO TX/STA 要点（M5 已验证）：
  - 40 字节 TX descriptor（`include/rtl8188f_xmit.h`）：`pkt_size` 为 802.11 负载长度，`offset=40`，置 `FIRST_SEG|LAST_SEG`，多播/广播置 `BMC`；SDIO 路径与厂商一致 **不置 `OWN` 位**。校验和为 `dword7` 低 16 位清零后对前 32 字节（16 个小端 u16）异或。
  - 队列映射：BE/BK→LOQ（SDIO device 6，页索引 2）、VI→MIQ（device 5，页索引 1）、VO/MGMT→HIQ（device 4，页索引 0）；descriptor `queue_sel` 用厂商 `QSLT_*` 值（BE=0、BK=2、VI=5、VO=7、MGMT=0x12）。
  - 速率（M9）：使用 mac80211 `minstrel_ht`（不设 `HAS_RATE_CONTROL`），描述符置 `USE_DRIVER_RATE` + `TX_RATE`（HT MCS=`0x0c+idx`，传统速率取 `hw_value`）+ `RATE_ID[20:16]`（BGN 20M 1SS=3）；**不要设置 `DISABLE_FB`**；`DATA_RATE_FB_LIMIT=0x1f`，管理帧/组播/EAPOL/ARP 固定 1 Mbps 且不置 `DISABLE_FB`；HT short GI / CCK short preamble 通过 dword5 bit4 设置，40MHz 通过 bit5 设置。
  - SDIO TX FIFO：`ftaddr=(device_id<<13)|((RND4(len)>>2)&0x1fff)`，长度大于 512 字节时按 512 字节向上取整后单次 CMD53 写入。
  - 页/OQT 流控：本地 `SDIO_REG_FREE_TXPG=0x20` 读 8 字节，偶数字节依次 HI/MID/LO/PUB；`AC_OQT_FREEPG=0x2a` 为 AC OQT 空闲计数；每帧所需页数 `DIV_ROUND_UP(skb->len,128)`。页不足时必须在 workqueue 中轮询/延迟重试，不能阻塞 `.tx` 原子上下文；本地寄存器 4 字节对齐访问可用 CMD53 加速。
  - STA 管理寄存器：`REG_MACID=0x610`（本机 MAC）、`REG_BSSID=0x618`、`REG_MSR=0x102`（linktype）、`REG_RESPONSE_RATE_SET=0x440`、`REG_INIRTS_RATE_SEL=0x480`、`REG_BCN_PSR_RPT=0x6a8`。
  - H2C：`REG_HMTFR=0x1cc`、`HMBOX_0=0x1d0`、`HMBOX_EXT0=0x1f0`，4 个 mailbox；媒体状态命令 `0x01`（厂商 MLME STA 使用 `BIT(0)|(H2C_MSR_ROLE_AP=2 << 4)`）、MACID 配置命令 `0x40`（payload byte2 `BW[1:0] | DISPT(BIT6) | DISRA(BIT7)`，当前置 `DISPT|DISRA`，由 mac80211 选速且禁用固件 power training；`ramask` 来自 `supp_rates` 与 HT MCS `rx_mask`）。注意：**v5.15.6 厂商源码中 0x40 只有头文件宏定义，未实际调用**，厂商默认 `fw_ractrl=TRUE` 由固件 RA 选速；本驱动是主动走 mac80211 选速才发该命令。
  - AP 启动补充（v5.15.6）：`start_ap` 写 `REG_RD_CTRL+1(0x525)=0x6f`、`RXTSF_OFFSET_CCK/OFDM(0x55e/0x55f)=0x50`；short preamble ACK 写 `REG_WMAC_TRXPTCL_CTL+2(0x66a) BIT(1)`（不再写 `RRSR BIT23`）。
  - WPA2 首期走 mac80211 软件加密（M6 已改为 16 项 CAM 硬件加密）；M8 已实现 `.ampdu_action`，不再使用返回 `-EOPNOTSUPP` 的占位桩。
  - M8 起支持 AMPDU/AMSDU 与硬件 TX report；聚合数据帧仍以 `TX_STAT_AMPDU` 乐观完成，未聚合的 `REQ_TX_STATUS` 帧按 C2H 报告完成，详见 M8 要点。
- AP / Beacon 要点（M6 已验证）：
  - 接口模式：`wiphy->interface_modes` 增加 `BIT(NL80211_IFTYPE_AP)`，`max_ap_assoc_sta=15`（MACID 1–15 给客户端，0 保留组播/广播；`MSR` linktype AP=3、STA=2）。
  - AP 初始化寄存器（`rtl8189ftv_tx_set_interface()` / `rtl8189ftv_tx_init_ap_regs()`）：`BCN_CTRL(0x550)=DIS_TSF_UPDATE|MBSSID`、`ATIMWND(0x55a)=0x0c`、`TSFTR_SYN_OFFSET(0x518)=0x7fff`、`DUAL_TSF_RST(0x553)=BIT(0)`，再写 `BCN_CTRL=DIS_TSF_UPDATE|ENABLE|MBSSID|TX_RPT`，并清 `CCK_CHECK(0x454)` 的 `BIT(5)`（BCN port 0）。`start_ap` 写 `BCN_INTERVAL(0x554)`、BSSID/本机 MAC、上报媒体状态；`stop_ap` 停止 Beacon 并上报断开。
  - Beacon 下发：`ieee80211_beacon_get()` 获取模板，清 `TDECTRL(0x208)+2` 的 `BIT(0)`（BCN_VALID）与 `DWBCN1_CTRL(0x228)+2` 的 `BIT(4)`（SW_BCN_SEL，port0），以 `queue_sel=0x10`（BEACON→HIQ）经正常 TX 路径发送并轮询 BCN_VALID（300×50–100 us）；Beacon 必须插到 `tx_pending` 队首，避免被数据队列拖后导致 `beacon valid timeout`。触发点：`BSS_CHANGED_BEACON_ENABLED`（`FWHW_TXQ_CTRL+2(0x422)` bit6、`TBTT_PROHIBIT(0x540)+1/2` 启停）、`BSS_CHANGED_BEACON`、`.set_tim`；硬件按 `BCN_INTERVAL` 自动重复发送最新 Beacon。
  - AP 客户端管理：`sta_add` 分配 MACID，H2C `0x40` 写入该 MACID 的速率掩码（legacy `supp_rates` + HT MCS `rx_mask<<12`，SGI bit7），H2C `0x01` 上报媒体状态（`BIT(0)|(role<<4)`, `macid`；AP 启动用 role 0/macid 0，AP 客户端用 `H2C_ROLE_STA=1` + 客户端 macid；STA 接口用 `H2C_ROLE_AP=2` + macid 0）。`sta_remove` 上报断开并归还 MACID。
  - AP RX 过滤：`configure_filter` 在 AP 模式下清除 `RCR_CHECK_BSSID_MATCH|CHECK_BSSID_BEACON`，并强制 `ACCEPT_PM` 以接收 PS-Poll；其余仍按 mac80211 flags 配置。
  - 实测注意：AP 客户端主机若开启 Wi-Fi 省电，广播/ARP 首个包可能出现约 50–600 ms 额外延迟；测试时关闭客户端省电（`iw dev wlp0s20f3 set power_save off`）。单客户端硬件条件下验证了 15 s GTK rekey 4 轮、3 次重连、AP 运行中 rmmod；多客户端并发（≥2）尚未实机验证，留待 M7。
- M7 稳定性/性能要点（已验证）：
  - 20 次连续 `insmod`/`rmmod` 全部成功，无 WARN/BUG/oops；卸载后 `MemFree`/`Slab`、kmalloc/skbuff `objects_partial` 无泄漏趋势，SDIO IRQ 无残留注册。
  - 15 次连续完整扫描全部成功（43 BSS）；STA WPA2 60 秒双向压测约 7 Mbps；AP WPA2 双客户端并发与 60 秒长稳两客户端保持 `authorized`，无 WARN/oops。
  - 高频突发下可能出现少量 `RX error/overflow HISR=0x40000021`（RX FIFO 溢出）及 `rx drop misc` 增长，不导致卡死；后续通过 RX 聚合/调度优化。外置 USB `mt7601u` 客户端在共享信道下 TCP 重传明显偏高。
  - 已启用 `IEEE80211_HW_SIGNAL_DBM`（`ieee80211_hw_set(hw, SIGNAL_DBM)`）；AP/STA station dump 可显示 dBm 信号。
  - 快速 STA 重连（约 3 秒间隔）在 10 次中出现 1 次对端认证/关联响应超时，立即重试及 4 秒间隔 5 次循环均成功，驱动侧无异常；稳定性测试建议间隔 ≥4 秒。
- AMPDU 与硬件 TX report 要点（M8 实现，M9 调整）：
  - 能力/寄存器：当前只启用 `SIGNAL_DBM | AMPDU_AGGREGATION`，**不启用** `TX_AMSDU`/`SUPPORTS_AMSDU_IN_AMPDU`/`SUPPORT_FAST_XMIT`（AP 实测 A-MSDU 丢包偏高）；HT cap 16K；`AMPDU_MAX_LENGTH(0x458)` 按对端 factor 取 `0x1fff/0x3fff/0x7fff`，`AMPDU_MIN_SPACE(0x45c)` 取 density；初始化 `AMPDU_BURST_MODE(0x4bc)=0x5f`；`RXFLTMAP1` 置 `BIT(8) | BIT(10)` 允许 RX BAR 与 PS-Poll。
  - TX 聚合：`ampdu_action` TX_START 返回 `IMMEDIATE`；TX_OPERATIONAL 置 station/TID 位图（每 station `drv_priv` 独立）；QoS 单播且 `TX_CTL_AMPDU` + operational 时 descriptor dword2 置 `AGG_ENABLE(12)`、`AMPDU_DENSITY(22:20)`，dword3 置 `MAX_AGG_NUM(21:17)=0x1f`，否则置 `AGG_BREAK(16)`；TX 完成时对 AMPDU 帧置 `TX_STAT_AMPDU`，`ampdu_len=1`、`ampdu_ack_len=ack`，使 minstrel 能更新。
  - A-MSDU：M8 曾用 8192 字节缓冲与 `skb_copy_bits()` 支持 fast-xmit 非线性 skb；M9 因 AP 实测丢包偏高已移除该能力，发送缓冲改为 20480 字节用于 SDIO TX 多帧批处理（最大 16 帧 / 15360 字节聚合）。
  - 硬件 TX report：按 `rtl8xxxu` 初始化 `REG_TX_RPT_CTRL(0x4ec).BIT(1)`、`+1=0x02`、`REG_TX_RPT_TIME(0x4f0)=0xcdf0`。C2H 报文 `rpt_sel=1` 首字节 `0x03`（`C2H_CCX_TX_RPT`）；payload byte0 bit6=life time over、bit7=retry over，payload byte6/7 回显 `SW_DEFINE` 的 12 位报告 ID。
  - 仅对未聚合（`AGG_BREAK`）且带 `IEEE80211_TX_CTL_REQ_TX_STATUS` 的单播帧（管理帧/ADDBA/EAPOL）设置 descriptor `SPE_RPT(19)` + `SW_DEFINE`，延迟完成 skb；32 个 slot + 200 ms 超时 work（乐观 ACK 兜底并计数），停止/卸载时安全 flush。聚合数据帧不延迟完成，因为高吞吐时硬件按 A-MPDU 批次只上报部分报告，无法逐帧关联。实测管理/状态帧 `frames==events`、`timeouts==0`。
  - 曾踩坑：启用 `REG_TX_RPT_CTRL` 定时器对逐帧报告生成是必要的（关闭时报告数量显著减少）；debug 打印会大幅改变时序，测报告匹配/吞吐应使用 `debug=0`，只在停止前打开 `debug=8` 看 `tx report: frames/events/fail/timeouts/unmatched` 汇总。
- CAM / 硬件加密要点（M6 已验证）：
  - 寄存器：`CAM_CMD=0x670`（bit31 轮询、bit16 写、低位移 `idx<<3`）、`CAM_WRITE=0x674`、`SECURITY_CFG=0x680`；16 个 CAM 项（bitmap+mutex 管理）。每项 8 个 dword，`j=7..0` 写入：j=0 为 `ctrl|mac[0..1]`，j=1 为 `mac[2..5]`，j=2..5 为 16 字节密钥，j=6/7 写 0；每写一次 `CAM_WRITE` 后向 `CAM_CMD` 写 `POLLING|WRITE|(idx<<3)+j` 并等待 bit31 清零。
  - CAM ctrl：`BIT(15)` valid、`BIT(6)` group（非 pairwise）、bits5:2 为 cipher 低 4 位（WEP40=1、TKIP=2、CCMP=4、WEP104=5）、bits1:0 为 `keyidx`。MAC 地址：pairwise 用 `sta->addr`；AP 组密钥用 `vif->addr`；STA 组密钥用 BSSID/AP 地址。`set_key` 同时置 `CR(0x100)` bit9 并写 `SECURITY_CFG=0xcf`；key flags 设置 `GENERATE_IV`，CCMP 加 `SW_MGMT_TX`，TKIP 加 `GENERATE_MMIC`。
  - 加密套件兼容性：驱动置 `MFP_CAPABLE` 并 advertise WEP40/WEP104/TKIP/CCMP/CCMP-256/GCMP/GCMP-256/AES-CMAC/BIP-CMAC-256/BIP-GMAC-128/BIP-GMAC-256。WEP/TKIP/CCMP 写入硬件 CAM 并由 TX `SEC_TYPE` 加速；BIP 管理密钥（keyidx 4/5）与 CCMP-256/GCMP/GCMP-256 不写入 CAM，`set_key` 返回 `-EOPNOTSUPP`，由 mac80211 软件处理（内核 `ccm(aes)`/`gcm(aes)`/`cmac(aes)` 在 H5 上由 CE 引擎加速）。不要设置 `SW_CRYPTO_CONTROL`，否则 mac80211 不会回退软件加密。
  - TX 硬件加密：descriptor dword1 `SEC_TYPE[23:22]`（WEP/TKIP=1、CCMP=3）；AP 广播/组播带 `hw_key` 时置 `EN_DESC_ID[21]`、`MACID` 使用 `hw_key_idx`；RX status `security != 0 && !swdec` 时上交 `RX_FLAG_DECRYPTED`。已验证开放 AP/WPA2-CCMP AP、STA WPA2 回归、双向 ARP 组密钥、GTK rekey；TKIP/WEP 已按同序列实现但未做空口实机验证。
  - Survey / ACS / 802.11k 要点（新增）：`wifi/mac80211/rtl8189ftv_survey.c` 实现 `.get_survey`。硬件 CLM：`0x890` bit0 触发（必须先按 phydm 做 CCX restart：`0x890[2:0]=0`、bit8 0→1，再触发，否则 ready 不置位）、`0x894[15:0]` 周期（4 µs 单位，当前 16 ms=4000）、`0x8b4` bit16 ready、`0x8d0[15:0]` busy 计数（4 µs）；busy% = result*100/period。噪声：`0x80c` bit25 锁存、`0x8f8` 低字节噪声报告（5 次采样，`s8(val)/2` 平均）、`0xc50` byte0 IGI（清 bit7），`noise = -110 + igi + avg`（来自 phydm_noisemonitor.c）。在 `ops_config/start/stop` 的信道切换点累计每信道 active time 并发起/结束 CLM+噪声采样；`get_survey` 返回 `time/time_busy/noise/IN_USE`，idx=0 时刷新当前信道 CLM+噪声。hostapd ACS 已切换为 survey-based 选信道，`iw dev <ap> survey dump` 全信道字段有效。调试位 `debug=16`（bit4）输出 CLM start/finish/result。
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
8. **不要留下临时文件**：交叉编译产物、测试日志、临时脚本等如非用户要求，不应提交或残留在仓库；构建产物应能被 `make clean` 清理。**每次编译完成后都必须清理源码树中的临时文件**，见 §6.1。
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

- 本仓库当前固件：`firmware/rtl8189ftv_fw.bin`，来自 `../rtl8189FS_linux_v5.15.6-11-g51d21ab4e.20230207/hal/rtl8188f/hal8188f_fw.c` 的 `array_mp_8188f_fw_nic`：
  - 20874 字节（32 字节头 + 20842 字节 payload），签名 `0x88F1`，version `0x000f`，subversion `0x0002`（15.2），日期 05/10 11:05；
  - SHA256 `ac0bb7ff18693b85ffbe7bdc03dde04595e9c0456f5f962b5f25a8d7580705ae`，MD5 `3d213cc1cfd0cae7afaaacc489df9f94`；
  - 固件头：`RT_8188F_FIRMWARE_HDR`（`include/rtl8188f_hal.h`），判断 `(signature & 0xFFF0) == 0x88F0` 后跳过 32 字节。
- 旧厂商历史固件：`../rtl8189ES_linux/hal/rtl8188f/hal8188f_fw.c`，`array_mp_8188f_fw_nic` 20306 字节（版本 `0x000e`）。
- 上游 linux-firmware 回退固件：`rtlwifi/rtl8188fufw.bin`（21020 字节，版本 `0x0004`），本机位于：
  `$HOME/projects/openwrt/build_dir/target-aarch64_cortex-a53_musl/linux-firmware-20261019/rtlwifi/rtl8188fufw.bin`
- 驱动优先 `request_firmware("rtlwifi/rtl8189ftv_fw.bin")`，缺失时自动回退 `rtlwifi/rtl8188fufw.bin`。OpenWrt 当前未配置打包该固件，测试可手动 `scp` 到板子 `/lib/firmware/rtlwifi/`；OpenWrt package 集成时需安装 `firmware/rtl8189ftv_fw.bin` 并更新 `PKG_SOURCE_VERSION`/`PKG_MIRROR_HASH`。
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
3. eFuse 读取（逻辑映射 512 字节，`EFUSE_MAP_LEN_8188F`；寄存器 `REG_EFUSE_CTRL = 0x0030`、`REG_EFUSE_TEST = 0x0034`）：MAC 地址、RF 类型、TX 功率、crystal cap 等；eFuse MAC 无效时通过 `device_get_mac_address()` 读取 DT `mac-address`/`local-mac-address`（SDIO function 的 `of_node` 指向 `wifi@1`），最后才随机 MAC 兜底。
4. MAC 表：`array_mp_8188f_mac_reg`（`hal/phydm/rtl8188f/halhwimg8188f_mac.c`）。
5. BB 表：`array_mp_8188f_phy_reg`、`array_mp_8188f_agc_tab`（`halhwimg8188f_bb.c`）。
6. RF 表：`array_mp_8188f_radioa`（`halhwimg8188f_rf.c`）。
7. LLT 表初始化、TX 队列边界/优先级/页分配（`rtl8188f_InitLLTTable()` 等）。
8. 使能中断。

信道与功率：

- 信道切换：`phy_SwChnl8188F()`（`hal/rtl8188f/rtl8188f_phycfg.c`），同时参考 `rtl8xxxu/8188f.c:rtl8188fu_config_channel()`、`rtl8188f_spur_calibration()`（2400/2440/2480 MHz spur）；厂商 v5.15.6 的调用链/主中心信道语义见 `docs/vendor-v5.15.6-reference.md` 第 7.1、14.2 节。
- 发射功率：`PHY_SetTxPowerLevel8188F()`，以及 `rtl8xxxu/8188f.c:rtl8188f_set_tx_power()`。
- 晶振/LC 校准：`rtl8188f_set_crystal_cap()`、`rtl8188f_phy_lc_calibrate()`。

### 4.4 TX / RX 描述符

- TX descriptor：**40 字节**（`TXDESC_SIZE 40`、`TXDESC_OFFSET 40`），位域见 `../rtl8189ES_linux/include/rtl8188f_xmit.h`：
  - DWORD0：`PKT_SIZE[15:0]`、`OFFSET[23:16]`、`BMC`、`LAST_SEG`、`FIRST_SEG`、`OWN`
  - DWORD1：`MACID[6:0]`、`QUEUE_SEL[12:8]`、`RATE_ID[20:16]`、`SEC_TYPE[23:22]`、`PKT_OFFSET[28:24]`
  - 后续 DWORD 含 `PAID`、聚合、重传、RTS/CTS/NAV 等，首期可保持安全默认值。
- RX status descriptor：**24 字节**，位域见同一头文件中的 `GET_RX_STATUS_DESC_*_8188F`：`PKT_LEN[13:0]`、`DRVINFO_SIZE[19:16]`、`SECURITY[22:20]`、`QOS`、`RX_RATE[6:0]`、`BW[5:4]`、`CRC32`/`ICV`、`RXID_MATCH` 等。
- RX 缓冲读取参考 `sdio_ops.c:sd_recv_rxfifo()` / `sd_recv()` / `sd_int_hdl()`；注意读取长度 4 字节对齐（`RND4`）以及 `RX_DMA_SIZE_8188F = 0x4000`。
- 同时注意固件上报的 C2H 事件（如 LPS、TX report），不要把 C2H 当普通 802.11 帧上交；M8 已在 `rtl8189ftv_rx.c` 中将 `rpt_sel=1` 的 C2H 报文交给 `rtl8189ftv_tx_report_c2h()` 解析 `CCX_TX_RPT(0x03)`。

### 4.5 mac80211 接口建议

首期实现最小 `ieee80211_ops`：

- `start` / `stop`：完整的硬件初始化与卸载、固件加载、中断开关。
- `tx`：把 `skb` 写入 SDIO TX FIFO，返回 `NETDEV_TX_OK`，注意停止队列/唤醒队列的流控。
- `add_interface` / `remove_interface`：记录 vif 类型、BSSID/SSID、MACID/CAM 映射。
- `config`：信道切换（11a/b/g/n 能力映射到 `hw->wiphy->bands`）、监听/空闲状态。
- `bss_info_changed`：Beacon、关联状态、基本速率等；M6 已增加 AP Beacon 使能/更新与 `start_ap` / `stop_ap` / `set_tim`。
- `sta_add` / `sta_remove` / `sta_state`：STA/AP 模式 MACID 管理；M6 已实现 AP 客户端 MACID/速率掩码/媒体状态 H2C。
- `set_key` / `set_default_key`：CAM 密钥配置；M6 已实现 16 项 CAM 的 CCMP/WEP/TKIP 硬件加密与 AP 组密钥，不再走纯软件加密。
- `configure_filter`：RX 过滤（管理帧、控制帧、多播等）；AP 模式清除 BSSID 检查并允许 PS-Poll。
- `ampdu_action`：M8 已实现；TX_START 配置对端 AMPDU factor/density 并返回 `IEEE80211_AMPDU_TX_START_IMMEDIATE`，TX_OPERATIONAL 记录每 station/TID 位图，TX_STOP_CONT 调用 `ieee80211_stop_tx_ba_cb_irqsafe()`。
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
| Realtek v5.15.6 8188F 源码参考 | `docs/vendor-v5.15.6-reference.md`（源树 `$HOME/projects/rtl8189fs/rtl8189FS_linux_v5.15.6-11-g51d21ab4e.20230207`） | 8188F/RTL8189FS SDIO 硬件初始化、固件、eFuse、TX/RX 描述符、PHY 校准与寄存器速查；改寄存器前先查此文档 |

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
        ├── rtl8189ftv_ops.c       # ieee80211_ops（STA/AP、set_key 等）
        ├── rtl8189ftv_tx.c        # TX 描述符、队列流控、H2C、STA/AP 与 Beacon
        ├── rtl8189ftv_tx.h
        ├── rtl8189ftv_rx.c        # RX 中断/工作队列、描述符解析与 RX 过滤
        ├── rtl8189ftv_crypto.c    # 16 项 CAM、密钥配置与硬件加解密
        └── rtl8189ftv_crypto.h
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
   - 已实现 RX 过滤、C2H 分流（M8 起解析 C2H TX report）与 `sw_scan_start` / `sw_scan_complete`；`iw dev wlan0 scan` 可发现 20+ 个 BSS。
6. **M5 TX 路径与 STA 模式（已完成）**
   - 实现 TX descriptor 填充、队列选择、页/OQT 流控、H2C 与 STA 管理；软件加密。
   - 实板扫描、WPA2 关联、DHCP、ping、iperf3 双向验证通过；接口 up 时 `rmmod` 无 WARN/oops。
7. **M6 AP 模式与加密（已完成）**
   - 接口类型支持 AP；`bss_info_changed` Beacon 配置；16 项 CAM 密钥与硬件加解密。
   - 已用真实 `hostapd` 验证开放 AP/WPA2-CCMP AP：客户端扫描、认证、关联、DHCP、双向 ARP/组密钥、ping、iperf3、GTK rekey、重连与 AP 运行中 `rmmod` 通过；多客户端（≥2）留待 M7。
8. **M7 稳定性、性能与清理（已完成）**
   - 20 次加载/卸载、15 次连续扫描、STA/AP 60 秒压测、AP 双客户端并发与 GTK rekey、最终构建 smoke 均通过；无 WARN/oops/泄漏趋势。
   - 代码清理：启用 `SIGNAL_DBM`、修正接口初始化失败路径、Beacon 寄存器常量语义化；`make clean && make` 无 warning，`checkpatch.pl` 通过。
   - 测试报告见 `docs/m7-test-report.md`；M8 接着完成了 AMPDU/AMSDU 与硬件 TX report（见下一条）。
9. **M8 AMPDU 与硬件 TX report（已完成，部分能力在 M9 调整）**
   - 启用 `IEEE80211_HW_AMPDU_AGGREGATION`；TX 描述符按 station/TID BA 会话置 `AGG_ENABLE/AGG_BREAK`、`AMPDU_DENSITY`、`MAX_AGG_NUM`；`RXFLTMAP1` 增加 BAR（BIT8）。
   - 对未聚合 `REQ_TX_STATUS` 单播帧通过 C2H `CCX_TX_RPT(0x03)` 按 12 位报告 ID 回传真实 ACK/失败；聚合数据帧标记 `TX_STAT_AMPDU`。M8 曾启用 A-MSDU/fast-xmit，M9 已关闭。
   - 测试报告见 `docs/m8-test-report.md`；剩余 backlog：省电、LED/电源管理、更多客户端长稳。
10. **M9 AP 吞吐修复（已完成）**
   - **HT40**：wiphy 声明 `IEEE80211_HT_CAP_SUP_WIDTH_20_40 | IEEE80211_HT_CAP_SGI_40`（不声明 CCK HT40）；PHY 的 40MHz 配置沿用 `rtl8189ftv_phy_config_channel()`（RF 0x18 读-改-写保留 bits14..12 高校准位；当前按 `rtl8xxxu` 顺序：RF 0x18 先写主信道 -> spur/notch（当前传主信道）-> BB 带宽 -> RF 0x18 最终写中心信道，TX 功率分组当前也用主信道）；TX 按 `control.rates[0]` 的 `IEEE80211_TX_RC_40_MHZ_WIDTH` 置 `DATA_BW(dword5 bit5)`，20MHz HT 帧在 40MHz BSS 中置 `DATA_SC` 为主 20MHz 子信道；H2C `0x40` rate_id 用 40M 1SS=1 / 20M 1SS=3 并填 bandwidth 位。**注意厂商 v5.15.6 与主线 `rtl8xxxu` 在此不同**：v5.15.6 `set_channel_bwmode()` 把 `center_ch` 传给 HAL，`phy_SwChnl8188F()` 写 RF 0x18 及 spur/notch、`rtw_hal_set_tx_power_level()` 均按中心信道；`rtl8xxxu` 则按主信道做 spur/TX power、最后写中心 RF 0x18。当前驱动采用 `rtl8xxxu` 风格，后续改 HT40 时需按 `docs/vendor-v5.15.6-reference.md` 第 7.1/14.2 节做实板 A/B，不要凭“vendor 用主信道”的旧结论直接改。2.4GHz 强制 HT40 要求主/副 20MHz 同时空闲，拥挤环境会大幅降速并出现 TCP 0 速率（用 `iw survey dump` 检查副信道 busy；本环境实测 2427/2447 MHz 可达 80–86% busy，建议部署用 HT20）。2026-12-22 实测信道 6 HT40：UDP 双向 11–15 Mbps、TCP 11–16 Mbps、偶发 1 s 0 速率（OBSS 重传/TCP backoff）；HT20 13–22 Mbps 更稳。IQK 首次 `ops_start()` 执行（path-A TX/RX IQK，实板成功）。
   - 审阅补充：切回 20MHz 时恢复 `CCK0_SIDEBAND` / `DATA_SUBCHANNEL` / `RRSR_RSC`；rate_id、SGI 和 H2C bandwidth 按 station 自身 HT 能力（`SUP_WIDTH_20_40`）与当前宽度计算；HT 帧 RTS/CTS 同步设置 `RTS_SC`。
   - **速率控制**：使用 mac80211 `minstrel_ht`（不加 `HAS_RATE_CONTROL`），TX 描述符对单播数据置 `USE_DRIVER_RATE` 并按 `control.rates[0]` 填 `TX_RATE`/SGI/`RATE_ID[20:16]`；**禁止对单播数据设置 `DISABLE_FB`**（实测会导致 TX 页/OQT 回收周期性停顿，吞吐 <5 Mbps）。管理/组播/EAPOL/ARP 固定 1 Mbps + `USE_DRIVER_RATE`，但同样不要置 `DISABLE_FB`。
   - **SDIO TX**：`TX_BUF_SIZE=20480`，同 AC/同 MACID 最多 16 帧、15360 字节、8 字节对齐打包，首帧 `agg_num=k` 并重算 checksum；使用独立的 `WQ_HIGHPRI | WQ_MEM_RECLAIM` workqueue 处理 TX/RX/TX report；页/OQT 不足时在 worker 内 `usleep_range(50,100)` 轮询（不要用 `msecs_to_jiffies(2)`：HZ=100 时会变成 10 ms 停顿）。
   - **EDCA**：`conf_tx` 必须把 AIFSN 换算为 `aifsn * slot_time + SIFS` 写入 EDCA bits[7:0]，并保存 `edca_aifsn[]` 供短/长 slot 切换重算（2.4G HT 20/40MHz SIFS=16，legacy NOHT=10）。
   - **RX**：SDIO IRQ 用 8 字节 CMD53 读 `HISR`+`RX0_REQ_LEN`，有数据时先屏蔽 `HIMR.RX_REQUEST` 再调度 worker；worker 用 4 字节 CMD53 读 `RX0_REQ_LEN`、读 RX FIFO，排空后恢复 `HIMR=RX_REQUEST`，避免 FIFO 未排空时 `ksdioirqd` 被持续拉低的 DAT1 反复触发而饿死 worker；C2H（`rpt_sel=1`）描述符只按 `pkt_len` 前进，不带 drvinfo/shift；worker 上限 256。
   - 实测（AP WPA2-CCMP、信道 11、拥挤 2.4G、主机内置 `wlp0s20f3`）：双向 TCP 14–27 Mbps（修复前板→主机约 0.9–1 Mbps），UDP 板→主机约 22 Mbps 0% 丢包；停止统计 `rx drop=0 invalid=0`；`checkpatch` 0 errors/0 warnings/0 checks。测试报告见 `docs/m9-test-report.md`。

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

### 6.1 编译后清理（必须）

每次编译/部署完成后，必须清理源码目录内的临时构建文件，避免残留或误提交：

```sh
# 需要上板测试时先部署 .ko，再清理源码树
scp -O rtl8189ftv.ko root@192.168.1.1:/tmp/
make clean
# 确认没有构建产物或临时文件残留
git status --short
```

- `make clean` 应清理 `.ko`、`.o`、`.cmd`、`.mod.c`、`Module.symvers`、`modules.order`、`.tmp_versions/` 等构建产物；不得删除 `firmware/rtl8189ftv_fw.bin`、源码和文档。
- 不要把编译产生的 `.ko`、`.o`、`.cmd`、日志或临时脚本留在仓库中；`git status --short` 应只显示预期的源码修改（或为空）。
- 如果只做编译检查而未上板，测试完符号/vermagic 后同样必须执行 `make clean`。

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
scp -O firmware/rtl8189ftv_fw.bin root@192.168.1.1:/lib/firmware/rtlwifi/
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
- **M3**：`iw phy` 展示 2.4 GHz 信道与 HT 能力；本板 eFuse 无 MAC 时打印警告并回退 DT `local-mac-address`（无 DT MAC 才随机）；可添加 monitor 接口切换 1/11/6 并检查 `RF_MODE_AG` 读回值。
- **M4**：`iw dev wlan0 scan` 能列出周边 AP；可加载 `debug=3` 观察 RX/IRQ 日志。
- **M5**：`wpa_supplicant` 关联成功，`udhcpc` 获取 IP，`ping` 网关，`iperf3` 双向打流；可加载 `debug=7`（bit2）观察 TX 描述符/队列/关联日志。
- **M8**：STA/AP 连接后确认 `agg_status` 中 TID 0 的 RX/TX BA 会话 active；`debug=12`（bit2+bit3）可观察 TX 聚合描述符与 C2H TX report；`debug=8` 在 `rmmod` 时输出 `frames/events/fail/timeouts/unmatched` 统计；A-MSDU 可在 TX 调试日志中观察大于 1518 字节的聚合帧。
- **M6**：`hostapd` 启动（开放/WPA2-CCMP），`iw dev` 显示 `type AP`；客户端（如主机内置 `wlp0s20f3`，勿动外置 USB 网卡连接）扫描、关联、DHCP、ping、iperf3；验证双向 ARP/组密钥与 `wpa_group_rekey=15` 多轮重密钥；客户端重连后仍 `authorized`；AP 运行中 `rmmod` 无 WARN/oops。测试主机建议关闭 Wi-Fi 省电（`iw dev wlp0s20f3 set power_save off`），测试结束恢复 NetworkManager 配置与主机连接。
- **M7**：执行 `docs/m7-test-report.md` 中的项目：`make clean && make` 检查无 warning，`checkpatch.pl` 检查差异；至少 10 次 `insmod/rmmod` 并比较 `/proc/meminfo` 与 `/sys/kernel/slab/*/objects_partial`；连续扫描；STA/AP 60 秒 `iperf3`；双客户端 AP 并发与 GTK rekey；AP 运行中 `rmmod` 无 WARN/oops。测试完成后恢复板端 `/etc/config/wireless`、firewall 和主机至少一块 WiFi 到 `CHULAI`/`CHULAI-2.4G` 的联网连接。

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
2. **固件版本差异**：当前默认固件为 Realtek v5.15.6 导出的 `rtlwifi/rtl8189ftv_fw.bin`（v15.2，20874 字节），回退固件为上游 `rtl8188fufw.bin`（v0x0004，21020 字节）；旧厂商内嵌固件为 v0x000e（20306 字节）。三者不同，不要假设完全等价；升级后需重载驱动确认 dmesg 中加载的固件文件名、版本和下载耗时。
3. **固件头与边界**：下载前必须检测并剥离 32 字节头；不能把整个数组直接下载。
4. **描述符大小/偏移**：8188F 的 TX descriptor 是 40 字节，RX status 是 24 字节，均小端位域；不要误用 8188E 的 32 字节或 8822 的 48 字节布局。
5. **SDIO 地址空间**：寄存器访问走 `0x1026`（IOREG），本地控制寄存器走 `0x1025`，TX/RX FIFO 分别走 `0x1031`–`0x1034`；地址转换错误通常表现为读回 `0xffffffff`/超时。
6. **中断上下文不能休眠**：SDIO 收发涉及等待与锁，必须在进程上下文/工作队列中完成。
7. **不要在所有测试中保留厂商驱动**：`8189fs` 与 `rtl8189ftv` 会同时匹配 `0x024c:0xF179`，必须先卸载旧驱动。
8. **eFuse 可能未烧录或内容异常**：eFuse MAC 无效时优先读取 DT `local-mac-address`（U-Boot 由 SoC SID 生成，见 `rtw_macaddr_cfg` 的同类逻辑），两者都无效才随机 MAC 兜底；不要硬编码固定 MAC 作为正式逻辑。
9. **不要在原子上下文休眠**：不要在 `ieee80211_ops` 原子回调中长时间 `msleep` 或等待；`config`、`bss_info_changed` 等通常可在可睡眠上下文，但 `tx` 可能来自原子上下文，硬件发送应避免阻塞等待。
10. **构建产物清理**：不要把 `.ko`、`.o`、`.cmd`、`.mod.c` 等提交进仓库；`make clean` 必须清理干净。
11. **不要改动 OpenWrt 与厂商目录**：需要固件时复制到板上或让用户修改 OpenWrt 配置，不要擅自改 `../rtl8189ES_linux` 或 `$HOME/projects/openwrt`。
12. **性能与稳定性优先级**：首期先保证正确性，再启用 AMPDU、省电、硬件加密卸载等优化；不要一开始就打开未验证的 offload。
13. **TX 页流控与上下文**：`.tx` 可能在原子上下文执行，不能直接休眠等待 TX 页；页/OQT 不足时入队后由 workqueue 轮询/延迟重试。本地 `FREE_TXPG`/`HISR` 等长于 4 字节的对齐访问走 CMD53 可避免 CMD52 逐字节读取造成明显轮询开销。
14. **板端临时测试模块不要写入 overlay**：临时测试的新 `.ko` 禁止写入板端 overlay 的 `/lib/modules/...`（或任何 overlay 持久化路径），否则重启后该文件会继续覆盖 `/rom` 中的正式模块，导致误用旧测试模块并污染后续测试结果。临时模块放在 `/tmp`（重启自动清除）或 `/root`（使用时手动 `insmod`），测试结束后清理。
14. **手动测试与 netifd 冲突**：若板端 `/etc/config/wireless` 存在 `radio0` 且驱动开机自动加载，OpenWrt `netifd`/`wifi-scripts` 可能自动创建/移除 `wlan0` 并报 `Not supported (-95)`；手动 `iw ... interface add wlan0` 前可临时 `uci set wireless.radio0.disabled=1 && uci commit wireless && wifi reload`，测试完成后恢复配置。
15. **2.4 GHz 环境干扰**：实测同一驱动在拥挤信道（信道 9）吞吐明显低于干净信道（信道 13）；验证吞吐时记录 AP 信道/带宽/信号，并优先使用可控的干净信道进行对比。
16. **AP Beacon 更新顺序**：Beacon 必须优先于普通数据帧（当前队列头部插入 `tx_pending`），否则数据繁忙时 `BCN_VALID` 轮询超时；Beacon work 只在 `BSS_CHANGED_BEACON_ENABLED`/`BSS_CHANGED_BEACON`/`.set_tim` 时调度，硬件按 `BCN_INTERVAL` 自动重复最新 Beacon，不要按每个 TBTT 轮询软件重发。
17. **CAM/组密钥**：AP 组密钥 CAM 项的 MAC 必须使用 AP 本机 MAC（vendor 行为），STA 组密钥用 BSSID；AP 广播/组播 TX descriptor 需置 `EN_DESC_ID` 且 `MACID` 指向组密钥 CAM 索引，否则客户端无法解密广播。CAM 写序列为 8 个 dword（j=7..0），每步轮询 `CAM_CMD` bit31；`set_key` 失败/不支持 cipher 返回 `-EOPNOTSUPP` 时 mac80211 才可回退软件加密。
18. **AP 测试环境**：只使用主机内置无线 `wlp0s20f3`（或等效备用网卡），不要改动外置 USB 网卡（`wlxa047d762edf1`）的现有连接以免主机断网；测试后删除临时 NetworkManager profile 并恢复主机连接；`fw4` 默认拒绝独立 `wlan0` 输入，临时测试需放行并在结束后 reload firewall。
19. **省电与广播延迟**：客户端主机开着 Wi-Fi 省电时，AP 的广播/ARP 首个包可能延迟几十到几百毫秒（DTIM 唤醒），不要误判为组密钥失败；测试时关闭客户端省电并在报告中注明。AP 多客户端已在 M7 验证 2 客户端，AMPDU/AMSDU 已在 M8 实现并验证。
20. **双网卡测试与主机联网恢复**：双客户端测试会临时占用外置 USB 网卡导致主机断网（有线 SSH 仍可用）；测试前记录 CHULAI/CHULAI-2.4G profile 的 UUID 与 `autoconnect` 状态，临时关闭其自动连接，测试后删除临时 profile、恢复 `autoconnect` 并重新激活既有 CHULAI 或 CHULAI-2.4G profile，确认主机默认路由与联网恢复。不要把无线密码写进仓库。
21. **RX FIFO 溢出与重传**：高 MCS 突发下 SDIO RX FIFO 仍可能偶发溢出（HISR bit5 RXFOVW）；当前 RX 路径已用 `HISR`+`RX0_REQ_LEN` 单次 CMD53、4 字节 CMD53 长度读取、IRQ 屏蔽/worker 恢复 `HIMR.RX_REQUEST`，并修复 C2H 描述符错位，使常规吞吐下 `rx drop=0 invalid=0`。不要把溢出误判为加密失败；评估性能时记录信道占用、客户端网卡与双客户端状态。
22. **TX `DISABLE_FB` 陷阱**：单播数据描述符若置 `DISABLE_FB`，实测 AP 吞吐会掉到 5 Mbps 以下（TX 页/OQT 回收出现周期性长停顿）；保持 `USE_DRIVER_RATE=1` 且 `DISABLE_FB=0`。当前 P0-1 后由固件 RA 选速（见 trap 33），不要在描述符中硬编码 MCS。
23. **RX0_REQ_LEN 低字节为 0**：8188F SDIO 本地寄存器 0x1c 若用 CMD52 读 2 字节，返回值的低字节可能为 0，此时必须再读 1 字节并相加（厂商 `CMD52_ACCESS_HISR_RX_REQ_LEN` 特殊处理）；否则 RX 请求被截断，后续描述符错位，表现为大量 `rx invalid` / `invalid packet`。当前实现统一用 4 字节 CMD53 读取，因此不再需要该 workaround。
24. **HISR/RX0_REQ_LEN 的 CMD53 访问**：与厂商 `sd_int_hdl()` 默认路径一致，可在 host 已 claim 的 SDIO IRQ 回调中用 CMD53 批量读取本地 `HISR`（含 `RX0_REQ_LEN`，一次 8 字节）以及在工作队列中用 4 字节 CMD53 读取 `RX0_REQ_LEN`；不要用 CMD52 逐字节读取 `HISR`（每轮多 8 个 MMC 事务，实测会抬高中断/CPU 开销）。
25. **HZ=100 的延迟陷阱**：OpenWrt 内核 `CONFIG_HZ=100`，`msecs_to_jiffies(2)` 实际是 10 ms；TX work/OQT 等待不要用毫秒级 delayed_work 重试，改为 worker 内 `usleep_range()` 轮询或立即重排。
26. **A-MPDU 子帧没有 PHY status**：A-MPDU 中仅第一个 MPDU 的 RX descriptor 置 `phy_stats=1`，后续子帧 `phy_stats=0`（driver info 内容无效）。不要给缺失 PHY status 的帧填 `-95` 或任何默认值，必须置 `RX_FLAG_NO_SIGNAL_VAL`，否则 mac80211 会用它更新 station `last_signal`/EWMA，OpenWrt 页面会出现 -30 → -95 dBm 的假跳变。CCK RSSI 解析非法 `lna_idx` 也要标记无效。
27. **快速重连时序**：重启 `wpa_supplicant` 快速重连时若等待过短，可能遇到对端认证/关联响应超时（重试即可成功）；稳定性测试使用 ≥4 秒间隔并确认 wpa_supplicant 进程与前一次 scan/连接已退出，避免把测试时序问题误判为驱动挂死。
28. **SDIO RF 带宽寄存器与 USB 不同**：`PHY_RF6052SetBandwidth8188F` 对 SDIO 要求 RF `0x1B=0x00c6c`、40MHz RF `0x1C=0x00800`、20MHz `0x1C=0`；USB 对应值为 `0x01c6c`/`0x01000`，不能混用。**RF 0x18（RF_CHNLBW/MODE_AG）必须读-改-写保留 bits14..12 的预校准值**：不能直接写 `center|BW`；vendor 初始化后为 `0x7c07`（bit15 为自清 LCK），本板读回 HT20 `0x7c06`、HT40（主 6/中心 8）`0x7408`。**主/中心信道语义要区分实现**：v5.15.6 厂商 `core/rtw_wlan_util.c:set_channel_bwmode()` 先把主信道换算为 `center_ch` 再传 HAL，因此 `phy_SwChnl8188F()` 写 RF 0x18、spur/notch、TX 功率分组均按**中心信道**；主线 `rtl8xxxu/8188f.c` 则 spur/notch/TX power 用**主信道**，最后才把 RF 0x18 写成中心信道。当前驱动采用 `rtl8xxxu` 顺序（详见 `docs/vendor-v5.15.6-reference.md` 7.1/14.2）；后续若不按当前顺序修改，必须先实板 A/B 验证，不能再用“vendor 和 rtl8xxxu 都用主信道”的旧结论。
29. **Spur/notch C40 配置**：v5.15.6 的 `phy_SpurCalibration_8188F` 在 `do_notch` 时按当前传入信道（vendor 调用时序下即 RF 0x18 当前通道，v5.15.6 为中心信道；当前驱动传主信道）写 `C40[28:24]`（ch5/13=0xB、6=4、7=3、8=0xA、11=0x19、14=5）并置 `C40 BIT9=1`、`D2C BIT28=1`，同时写 `D40/D44/D4C` 对应通道值（其余清 0）；非 notch 时必须清 `C40 BIT9=0`、`D2C BIT28=0`，不要保留常开 notch。厂商是在 RF 0x18 写入该通道后立即调用 spur，此时 `RF_CHNLBW & 0xF` 就是传入通道。
30. **H2C 0x40 的 DISPT/DISRA**：当前固件 RA 模式下 payload byte2（驱动 `cmd[3]`）只置 `DISPT`（`BIT6`），`DISRA` 保持 0，并置 `BIT0` 表示 40MHz；只有未来切回 mac80211 软件选速时才需要 `DISPT|DISRA`（`BIT6|BIT7`）。注意 `cmd[0]` 仍是 H2C command ID `0x40`，payload 从 `cmd[1]` 开始（vendor 约定）。
31. **异步 SDIO RX 必须屏蔽 HIMR**：卡在 RX FIFO 未排空时会持续拉低 DAT1；若 IRQ 回调只 `queue_work` 而不屏蔽 `RX_REQUEST`，`ksdioirqd`（SCHED_FIFO）会反复进入回调并抢占 `rx_work`，实测可到 1.7 万次 IRQ/s，吞吐跌到 1 Mbps 以下。必须在回调里写 `HIMR` 低字节为 0 屏蔽 `RX_REQUEST`，`rx_work` 排空 FIFO 后再写回 `HIMR=RX_REQUEST`；`rx_stop`/cleanup 先 `cancel_work_sync()`、最后再写 `HIMR=0`，避免 worker 末尾恢复中断的竞态。
32. **IQK 与 HT40 干扰排查**：已从 v5.15.6 `halrf_8188f.c` 移植 path-A TX/RX IQK，并在 `ops_start()` 首次启动时执行；本板结果 `candidate=0, tx 0x109→0x2, rx 0xf3→0x3`。HT40 强制模式若出现 0 速率，先用 `iw dev <if> survey dump` 对比主/副信道 busy：40MHz 需两个 20MHz 子信道同时空闲，邻近 HT40 BSS 会把副信道推到 80–86% busy（本环境 2427/2447 MHz），此时物理层可用空口极少，非驱动 bug；本环境实测 HT40 UDP 11–15 Mbps（0.5–2.8% 丢包）、TCP 11–16 Mbps 偶发 1 s 0 速率，而 HT20 TCP 13–22 Mbps 且 ping 5–15 ms，实际部署应优先 HT20。
33. **固件 RA 与 `RATE_ID`**：当前 P0-1 之后单播数据由固件 RA 选速（`HAS_RATE_CONTROL`，描述符不再设置 `USE_DRIVER_RATE`/`TX_RATE`），H2C `0x40` 需 `DISRA=0`、`DISPT=1`、`init_ra_lv=1`，并显式启动 TX BA 会话。**2.4G HT 站点的 `RATE_ID` 必须使用 BGN 1SS（40M=`1`、20M=`3`）**；不要因站点 `supp_rates` 无 CCK 位就使用 GN 1SS（`5`），否则固件 RA 在 HT40 下会出现大量重传/低吞吐（2026-12-23 已实测确认并修正）。HT40 数据描述符保留 `DATA_BW`/`DATA_SC` 和短 GI 位；`DISABLE_FB` 保持 0。`RATE_ID` 必须在 `ramask` 被 `rtl8189ftv_tx_ht_ramask()` 裁剪前计算：HT20 的 BGN 掩码不含 OFDM 位，若先裁剪会把 HT20 误判为 GN 1SS（`5`）。固件会通过 C2H `0x0C`（RA report）上报当前 TX rate/SGI/BW：payload[0]=rate（bit7 SGI，0..11 legacy，12..19 MCS0..7），payload[1]=macid，payload[6]=bw（0=20M，1=40M）；驱动按 macid 查找站点并调用 `ieee80211_tx_rate_update()` 更新 `last_rate`。**不要**在 `rtl8189ftv_tx_complete()` 中把 `HAS_RATE_CONTROL` 下未初始化的 `control.rates[0]`（idx=0）标成有效 status，否则每个数据帧都会把 `last_rate` 覆盖成 1.0 Mbit/s 20MHz，OpenWrt 无线页面发送速率会恒显示 1Mbit/s/20MHz。
34. **OpenWrt mmc 编号不稳定与重复 radio**：H5 的 `1c10000.mmc`（SDIO Wi-Fi）与 `1c0f000.mmc`（SD 卡）在 Linux 下可能按 probe 顺序枚举成不同 `mmcN`；`/etc/config/wireless` 若写 `option path '.../mmc_host/mmcN/...'`，换一次启动就可能匹配失败，`S10boot` 的 `wifi config`（`/lib/wifi/mac80211.uc`）随后会按 `/etc/board.json` 再生成一个重复的 `radio1`，导致两个 radio 抢同一个 phy、AP 被反复 stop。应删除 `option path` 和重复 radio，改用稳定 `option macaddr '12:01:36:7c:3a:04'`（`find_phy`/`radio_exists` 都支持 macaddr 匹配）。
35. **`debug=4` 的 printk 洪泛会触发看门狗**：`DEBUG_TX` 在 AP 启动/流量期间逐帧/逐批 `dev_info`，串口 console 阻塞会导致 CPU 卡死并看门狗重启；调试前先 `dmesg -n 1` 关闭 console 输出，或只用聚合计数器/kprobe，不要长时间开启逐帧日志。重载模块时通过有线 SSH 执行 `wifi down; rmmod; insmod /tmp/rtl8189ftv.ko; wifi up`，不要用会断开当前管理链路的 Wi-Fi SSH。
36. **v5.15.6 参考源码的使用方式**：厂商 `os_dep/linux` + `core/` 在 Linux 6.12 上不可直接编译（`complete_and_exit`、`prandom_u32`、`strlcpy`、`netif_napi_add`、cfg80211 key/beacon 回调等 API 已变化），且包含 WEXT/MP/P2P/WoWLAN/BT 共存等不需要的框架；只查 `docs/vendor-v5.15.6-reference.md` 中的纯硬件寄存器序列/表/描述符定义。特别记住：v5.15.6 `H2C_8188F_MACID_CFG(0x40)` 只是头文件宏（未实际调用），默认 `fw_ractrl=TRUE` 由固件 RA 选速；RF 0x18 必须读-改-写；C2H 的 `rpt_sel=1` 帧不能加 drvinfo/shift；SDIO RF 0x1B/0x1C 与 USB 不同；CLM/noise 寄存器为 0x890/0x894/0x8B4(bit16)/0x8D0/0x8F8/0xC50/0x80C(bit25)。

37. **C2H TX report 的 ID 不可靠**：固件 C2H `0x03` CCX TX report 的 `payload[6]` 在部分冷启动/重传场景下不严格等于描述符 SW_DEFINE（实测可能滞后数个 ID），若只按 ID 精确匹配会出现 `matched=0`、所有报告 `timeout/unmatched`，导致 hostapd 认为认证/关联响应未 ACK，随后客户端发 Class 3 帧被 AP 以 reason 7 deauth。应先在 pending slots 中按 ID 精确匹配，未命中则回退到最早到期的 pending slot；vendor `CCX_FwC2HTxRpt_8188f()` 本身也不校验 `seq_no` 且只允许一个 outstanding 报告。

38. **临时 `.ko` 的存放位置**：不要用 `scp` 把测试模块直接放到 `/lib/modules/6.12.122/rtl8189ftv.ko` 或 overlay 下的其他路径；即使只覆盖一次，overlay 也会在重启后继续隐藏 `/rom` 中的正式模块，造成“刷机后仍是旧模块”的假象。临时测试统一放 `/tmp/rtl8189ftv.ko`（重启自动清除）或 `/root/rtl8189ftv.ko`（需手动加载），使用 `wifi down; rmmod rtl8189ftv; insmod /tmp/rtl8189ftv.ko; wifi up` 热加载。测试完成后删除临时文件，并确认 `/etc/modules.d/rtl8189ftv` 未被临时加入 `debug=` 等参数。

---

## 9. 完成标准

一个里程碑/任务完成必须同时满足：

- 代码可在上述交叉编译命令下无错误编译（无新增 warning 更佳）；
- 在 Orange Pi Zero Plus 实板上完成对应验证步骤，且 `dmesg` 无异常 oops/WARN；
- 卸载与重新加载正常；
- 更新 `README.md` 中状态/里程碑说明（如有行为或构建方式变化）；
- 不包含无关修改与临时文件。

遇到无法从源码确定且实板也无法立即验证的硬件细节时，停止猜测：在代码中标注 `TODO`，在回复中说明阻塞点、已确认的事实与下一步验证方法。
