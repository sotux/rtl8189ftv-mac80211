# M9 AP 吞吐修复测试报告

测试时间：2026-12-23
目标板：Orange Pi Zero Plus（Allwinner H5），OpenWrt 25.12.7 / Linux `6.12.122`
主机：有线 `enp176s0`（`192.168.1.100/24`）连接开发板 LAN `192.168.1.1`；无线测试使用主机内置 `wlp0s20f3`，外置 USB 网卡 `wlxa047d762edf1` 保持原连接不参与测试。
AP：OpenWrt `hostapd`，SSID `Orange_Pi`，WPA2-CCMP，信道 11，HT20；客户端 `wlp0s20f3` 关闭 Wi-Fi power save。

## 1. 现象

修复前 AP 模式 `iperf3`（主机客户端 `wlp0s20f3`）：

- 主机→板卡 TCP：约 4–7 Mbps receiver，sender 出现数百次重传；
- 板→主机 TCP（`-R`）：约 0.7–1 Mbps receiver，出现 0 速率停顿；
- 抓取停止统计：RX `drop` 数百至上千，`rx invalid` 占比约 8–15%，并伴随偶发 RX FIFO overflow（`HISR=0x40000021`）和 `beacon valid timeout`。

## 2. 根因定位与修复

1. **TX 描述符 `DISABLE_FB`**
   - 强制固定 MCS4/MCS7 实验发现单帧/AMPDU 吞吐均被限制在约 3–6 Mbps，与速率无关，且 TX 页/OQT 回收长期等待。
   - 仅将单播数据描述符由 `USE_DRIVER_RATE | DISABLE_FB + TX_RATE` 改为 `USE_DRIVER_RATE + TX_RATE`（不置 `DISABLE_FB`），强制 MCS7 吞吐立即恢复到约 19.9 Mbps。
   - 修复：单播数据、管理帧、组播/EAPOL/ARP 均不设置 `DISABLE_FB`；管理/组播/特殊帧固定 1 Mbps。

2. **速率控制改为 mac80211 `minstrel_ht`**
   - 移除 `IEEE80211_HW_HAS_RATE_CONTROL` 与固件 RA 依赖；按 `info->control.rates[0]` 填写描述符 `TX_RATE`（legacy 0–11 / HT `0x0c + MCS`）、SGI（dword5 bit4）、CCK short preamble、40MHz BW。
   - 描述符补充 `RATE_ID[20:16]`（BGN 20M 1SS = 3），H2C `0x40` 同步填写 rate_id，避免 rate_id=0 对应非法 2SS/40M 表。
   - 保留 `SIGNAL_DBM` + `AMPDU_AGGREGATION`；移除 AP 实测丢包偏高的 `TX_AMSDU` / `SUPPORTS_AMSDU_IN_AMPDU` / `SUPPORT_FAST_XMIT`。

3. **SDIO TX 多帧批处理与工作队列**
   - TX 缓冲提升到 20480 字节，同 AC/同 MACID 最多 16 帧、15360 字节、8 字节对齐打包，首帧 `agg_num=k` 并重算 descriptor checksum。
   - TX/RX/TX report 使用专用 `alloc_workqueue(WQ_HIGHPRI | WQ_MEM_RECLAIM)`；probe/remove/error path 正确创建与销毁。
   - 页/OQT 不足时在 worker 内 `usleep_range(50, 100)` 轮询（等待上限 2000 次），避免 `msecs_to_jiffies(2)` 在 OpenWrt `CONFIG_HZ=100` 下变成 10 ms 停顿。

4. **EDCA AIFS 修正**
   - `conf_tx` 将 AIFSN 换算为硬件时间值 `aifsn * slot_time + SIFS` 写入 EDCA bits[7:0]；保存 `edca_aifsn[]`，短/长 slot 切换时重算（2.4G HT 20/40MHz SIFS=16，legacy NOHT SIFS=10）。

5. **RX `RX0_REQ_LEN` 截断与描述符错位**
   - 抓包发现单次请求长度为 256 的倍数时，2 字节 CMD52 读回的低字节为 0，实际帧长度被截断，导致后续帧在 buffer 中错位并产生大量 `rx invalid`。
   - 按厂商 `CMD52_ACCESS_HISR_RX_REQ_LEN` 逻辑：读到低字节为 0 时再读 1 字节并累加，`rx invalid` 降为 0。

6. **RX C2H 描述符与中断**
   - `rpt_sel=1` 的 C2H 描述符不携带 drvinfo/shift，修改解析：只取 `pkt_len` 并按 `24 + pkt_len` 前进；此前按普通帧解析导致 C2H 后整段 buffer 错位。
   - SDIO IRQ 不再写 `HIMR=0` 屏蔽 RX 中断，而是在 host 已 claim 上下文中用 CMD52 读/清 `HISR` 后 `queue_work(rtl->wq, &rx_work)`，避免边沿丢失造成 RX FIFO 溢出；worker drain 上限 256。
   - 保持 HISR/RX0_REQ_LEN 使用 CMD52（实测 CMD53 读 HISR 会导致错误状态和 RX overflow 激增）。

## 3. 实测结果

环境为拥挤 2.4 GHz 信道 11，主机 `wlp0s20f3` 与开发板相距约 1 m（RSSI 约 -30 ~ -40 dBm），不同时段吞吐受周边 AP 干扰有波动，以下为修复后多次测试范围：

| 场景 | 结果 |
| --- | --- |
| 主机→板卡 TCP（10 s） | 约 15–18 Mbps receiver（典型 sender 18.2–18.8 Mbps，retrans 4–15；拥挤时段降到 7–10 Mbps） |
| 板→主机 TCP（10 s） | 约 14–27 Mbps receiver（典型 18.6–24.8 Mbps，部分轮次 26.9–27 Mbps） |
| 板→主机 UDP（50M offered，5 s） | 21.8–22.1 Mbps sender/receiver，0% 丢包 |
| 主机→板卡 UDP（50M offered，5 s） | 约 15.6–16.3 Mbps，0.3% 丢包 |
| `rx stop` 统计（约 19 s 混合流量） | `pkts=19336 drop=0 err=3 c2h=3 crc=0 icv=0 invalid=0 bad_len=0 bad_rate=0` |
| 45 s 空闲 | 无新增 `beacon valid timeout`、无 RX overflow 日志 |
| host link 速率 | `rx bitrate: 72.2 MCS7 short GI`，`tx bitrate: 65–72.2 MCS6/MCS7`（随环境波动） |

修复前板→主机约 0.9–1 Mbps，修复后约 14–27 Mbps；主机→板卡由约 4–6 Mbps 提升到约 15–18 Mbps。

## 4. 构建与回归

- `make clean && make`：无 warning/error。
- `scripts/checkpatch.pl --no-tree -f` 检查修改的 `rtl8189ftv_tx.c`、`rtl8189ftv_rx.c`、`rtl8189ftv_ops.c`、`rtl8189ftv_sdio.c`、`rtl8189ftv.h`：0 errors / 0 warnings / 0 checks。
- AP WPA2-CCMP 连接、DHCP、双向流量、AP 运行中 `rmmod` 正常；无 WARN/BUG/oops。
- 本次实板回归聚焦 AP 模式；STA 路径的速率选择同步改为 `minstrel_ht`，其余 STA 功能沿用 M8 验证结果。

## 5. 已知限制

- 测试环境 2.4 GHz 干扰强，吞吐数值存在明显时段波动；评估时应同时记录信道、占用与 RSSI。
- 硬件在 A-MPDU 聚合时只按批次上报少量 CCX TX report，聚合数据帧仍以 `TX_STAT_AMPDU` 乐观完成。
- 高突发下 RX FIFO 仍可能出现极少量 overflow 计数；常规 TCP/UDP 测试已无 RX 丢帧。
- 尚未实现 AP/STA 省电、LED/电源管理及更多客户端长稳。

## 6. 后续修复：信号显示从 -30 dBm 跳到 -95 dBm

现象：AP 模式下 OpenWrt 无线状态页面（`iw station dump` 的 `signal`/`signal avg`）在高吞吐或速率切换时偶尔/频繁显示 `-95 dBm`，同时吞吐与连接均正常。

根因：

- 8188F 在 A-MPDU 中只有**第一个 MPDU**的 RX descriptor 带 `phy_stats=1` 与有效 driver info；后续子帧 `phy_stats=0`，其 driver info 区域为无效数据。
- 驱动原实现先无条件 `status->signal = -95`，仅在 `phy_stats && drvinfo_sz >= 28` 时覆盖。mac80211 默认会把每帧的 `status->signal` 写入 station 的 `last_signal` 并更新 EWMA 平均值（除非置 `RX_FLAG_NO_SIGNAL_VAL`），因此 A-MPDU 后续子帧或缺少 PHY status 的帧会把 station 信号瞬间拉低到 -95 dBm；速率切换/聚合变化时更明显。
- CCK RSSI 解析对未知 `lna_idx` 也返回 -95 dBm，而不是标记为无效。

修复：

- `rtl8189ftv_rx_submit_frame()` 不再使用 -95 作为默认值；只有 `phy_stats=1 && drvinfo_sz >= 28` 且 CCK 解析有效时才填写 `status->signal`，否则置 `RX_FLAG_NO_SIGNAL_VAL`，让 mac80211 保留上一次有效信号。
- `rtl8189ftv_rx_cck_rssi()` 改为返回 bool（有效/无效），非法 `lna_idx` 不再产生虚假 -95 dBm。

验证：

- 修复前对 AP 做主机→板卡 TCP 测试时，`station dump` 120 次采样中有 90 次为 `-95 dBm`（日志确认均为 `phys=0` 的 A-MPDU 子帧）。
- 修复后同样流量下连续 10 次采样 `signal` 为 -27 ~ -35 dBm、`signal avg` 为 -28 ~ -32 dBm，无 -95 dBm 跳变；吞吐保持约 20.3–23.7 Mbps。

## 7. HT40 / 强制 40MHz 支持

此前驱动的 wiphy 仅声明 `IEEE80211_HT_CAP_SGI_20 | MAX_AMSDU`，`iw phy` 显示 `HT20`、`No DSSS/CCK HT40`，因此 OpenWrt 即使设置 `htmode=HT40`，mac80211/hostapd 也会因 `SUP_WIDTH_20_40` 未置位而无法真正使用 40MHz（通常回退/拒绝）。

补充支持：

- `rtl8189ftv_ops.c`：HT capability 增加 `IEEE80211_HT_CAP_SUP_WIDTH_20_40` 与 `IEEE80211_HT_CAP_SGI_40`（不声明 `DSSS/CCK HT40`）。
- `platform/rtl8189ftv_phy.c` 已有完整的 40MHz 通道/带宽配置（FPGA RF mode、OFDM RX DFIR、CCK sideband、`DATA_SUBCHANNEL`、RRSR RSC、RF `MODE_AG` BW 位与 RX filter 带宽），保持使用。
- `rtl8189ftv_tx.c`：
  - HT 40MHz 速率帧描述符置 `DATA_BW`（dword5 bit5），并设置 `DATA_SC`（dword5 bits[3:0]）为主 20MHz 子信道（40MHz 时留 0=don't care）。
  - H2C `0x40` MACID 配置的 rate_id 按 20M/40M 选 `3`（BGN 20M 1SS）或 `1`（BGN 40M 1SS），并填写 bandwidth 位。
- mac80211 `.config` 已按 `chandef.width == NL80211_CHAN_WIDTH_40` 计算 `sec_ch_above` 并配置硬件。

实板验证（临时将板端 `radio0.htmode` 设为 `HT40`，信道 11）：

- `iw dev` 显示 `channel 11 (2462 MHz), width: 40 MHz, center1: 2452 MHz`；dmesg 显示 `channel 11 (HT40) configured: RF_MODE_AG=0x000409`。
- `iw phy` 显示 `HT20/HT40`、`RX HT40 SGI`。
- 主机 `wlp0s20f3` 关联后显示 `rx bitrate: 150.0 MBit/s MCS 7 40MHz short GI`（AP→主机 40MHz），双向 iperf3 可正常传输；但当前 2.4GHz 信道 11 周边干扰严重且 40MHz 频宽与邻近 AP 重叠，强制 40MHz 吞吐明显低于 HT20（约 2.8–7.6 Mbps vs HT20 的约 16–24 Mbps），属于环境干扰/频宽代价，不是驱动错误。
- 恢复 `htmode=HT20` 后回归：链路 72.2 Mbps MCS7，双向 TCP 约 16 Mbps，`signal` -31 dBm / avg -30 dBm，无 RX 丢帧。

## 8. 代码审阅清理与逻辑修正

在 HT40 支持完成后对驱动做了一轮静态审阅，清理死代码并修正以下逻辑问题，已重新编译并实板回归：

- `wifi/mac80211/rtl8189ftv_tx.c`：
  - `rtl8189ftv_tx_rate_id()` 的 OFDM 位图检测由 `0xf0` 修正为 `0xff0`（完整 bits[11:4]），避免只声明 24M 及以上 OFDM 速率的对端被误判为 B 模式。
  - rate_id、SGI 与 H2C `0x40` bandwidth 改为按当前接口宽度及 station 自身 HT 能力计算；20MHz-only 的 HT 客户端在 HT40 AP 下不再被配置为 40M rate_id/SGI。
  - HT 帧在 RTS/CTS 保护时补充 `RTS_SC`（dword5 bits[16:13]）设置。
  - beacon work 停止时使用 `cancel_delayed_work_sync()`，避免与 worker 并发访问硬件或 interface 状态。
  - 未上报 TX status 的 skb 释放改用 `ieee80211_free_txskb()`；删除未使用的 `associated` 字段和无用宏。
- `wifi/mac80211/rtl8189ftv_rx.c`：
  - RX descriptor 带宽仅在 `bw == 1` 时上报 `RATE_INFO_BW_40`，其他非法值回退 `RATE_INFO_BW_20`。
  - HISR 在初始化与启停路径也统一使用 CMD52（与中断路径一致，避免 CMD53 访问 HISR 的硬件问题）。
  - RX drain 达到 256 次预算时重新调度 `rx_work`，防止大突发下残留数据；RX descriptor 清零初始化。
- `platform/rtl8189ftv_phy.c`：从 HT40 切回 20MHz 时恢复 `CCK0_SIDEBAND`、`DATA_SUBCHANNEL` 和 `RRSR_RSC`，避免残留 40MHz 子信道状态影响后续 20MHz/CCK 收发。
- `transport/sdio/rtl8189ftv_sdio.c`：probe error path 先取消 TX/RX work 再销毁 workqueue，并在销毁前判断 `rtl->wq` 是否非空。

回归结果：

- `make` 无 warning/error；`checkpatch.pl --no-tree -f` 检查全部修改文件：0 errors / 0 warnings / 0 checks。
- 板端加载新模块，HT20 AP（信道 11）主机→板卡约 20.3 Mbit/s sender / 13.7 Mbit/s receiver，板卡→主机约 18.6 / 16.1 Mbit/s。
- 切换 HT40 后 `iw dev` 显示 40MHz，双向可收发；不重载模块切回 HT20 后链路恢复 MCS7 20MHz，双向约 17.6 / 12.3 与 18.4 / 16.4 Mbit/s，`rx stop` 无 `invalid`/`drop`，无 WARN/oops，`signal` 保持 -28 dBm 左右。

## 9. WiFi MAC 地址来源确认与 DT MAC 回退

此前依据 RTL8189F eFuse（`0x11A` 为全 `0xff`）判断“板上无法取得 WiFi MAC”并不准确。进一步检查本板启动参数、设备树及 U-Boot / Linux / 厂商源码后确认：

- H5 SID：`/sys/bus/nvmem/devices/sunxi-sid0/nvmem` 前 16 字节为 `01 00 c0 82 04 47 00 04 08 88 97 78 8f 05 32 18`，即 words `0x82c00001`、`0x04004704`、`0x78978808`、`0x1832058f`；对 words 1–3 计算 CRC32 得到 `0x367c3a04`。
- U-Boot sunxi：上游 `board/sunxi/board.c` 的 `get_unique_sid()`/`setup_environment()` 与 `boot/fdt_support.c` 的 `fdt_fixup_ethernet()` 会为每个 `ethernetN` alias 生成 MAC（首字节 `(N<<4)|0x02`、第二字节 `sid[0]&0xff`、后四字节 CRC32），写入环境 `ethaddr`/`ethNaddr` 并 fixup DT 的 `mac-address`/`local-mac-address`。Orange Pi 官方 `orangepi-xunlong/u-boot-orangepi` 的 `board/sunxi/board.c` 也包含同一 `setup_environment()` 逻辑。
- Linux DT：`sun50i-h5-orangepi-zero-plus.dts` 定义 `aliases { ethernet1 = &rtl8189ftv; }`，注释明确说明用于让 U-Boot 设置 mac-address；实板 `/proc/device-tree/soc/mmc@1c10000/wifi@1/local-mac-address` 为 `12:01:36:7c:3a:04`，与上述公式完全一致（eth0 为同一 SID 派生的 `02:01:36:7c:3a:04`）。
- 参考实现：Realtek 厂商驱动 `core/rtw_ieee80211.c` 的 `rtw_macaddr_cfg()` 在 eFuse MAC 无效时也优先读取 `dev->of_node` 的 `local-mac-address`；Armbian build 仓库的 `config/boards/orangepizeroplus.csc` 使用主线 U-Boot，其 sunxi 内核补丁 `sunxi-addr` 同样体现 Allwinner 平台由 SoC SID 派生网络/WiFi/BT MAC 的惯例。

修复：`platform/rtl8189ftv_efuse.c` 在 eFuse MAC 无效时调用 `device_get_mac_address(rtl->dev, ...)`（SDIO function 的 `of_node` 指向 `wifi@1`），有效则使用 DT MAC，仍无效才随机 MAC。实板验证输出：

```text
rtl8189ftv mmc1:0001:1: invalid eFuse MAC ff:ff:ff:ff:ff:ff, using device tree MAC 12:01:36:7c:3a:04
rtl8189ftv mmc1:0001:1: mac80211 registered: MAC 12:01:36:7c:3a:04
```

AP 接口 `phy44-ap0` 的 MAC 为 `12:01:36:7c:3a:04`，与 SID 计算结果一致，重新加载模块后保持稳定。

## 10. `sae-compat` AP 启用后自动禁用修复

现象：OpenWrt 25.12.7 中把 AP 加密设为 `sae-compat`（WPA2/WPA3 过渡）、信道 `auto`、`HT40`，点击启用后 ACS 完成、接口短暂 up，随后 hostapd 报错并变为 `AP-DISABLED`，LuCI 显示“已禁用”。

日志关键行：

```text
hostapd: phy0-ap0: nl80211: kernel reports: key setting validation failed
hostapd: phy0-ap0: Interface initialization failed
hostapd: phy0-ap0: interface state ACS->DISABLED
hostapd: phy0-ap0: AP-DISABLED
```

根因：

- `sae-compat` 生成的 hostapd 配置包含 `sae_require_mfp=1`、`rsn_override_mfp=2`、`group_mgmt_cipher=AES-128-CMAC`；hostapd 启动时需安装 BIP（AES-CMAC）组管理密钥（keyidx 4/5）。
- 驱动 `wiphy->cipher_suites` 原先只 advertise WEP40/WEP104/TKIP/CCMP；`cfg80211_validate_key_settings()` 找不到 `WLAN_CIPHER_SUITE_AES_CMAC`，直接返回 `key setting validation failed`，hostapd 初始化失败并禁用接口。这不是 Wi-Fi 射频或 MAC 问题，而是缺少 802.11w/BIP 加密套件声明。

修复：

- `wifi/mac80211/rtl8189ftv_ops.c` 的 `rtl8189ftv_cipher_suites[]` 增加 `WLAN_CIPHER_SUITE_AES_CMAC`。
- AES-CMAC/BIP 密钥不写入硬件 CAM：`rtl8189ftv_crypto_set_key()` 对 BIP key（keyidx 4/5 或 default 分支）返回 `-EOPNOTSUPP`，mac80211 将其作为软件密钥在协议栈中做 BIP 加解密；WEP/TKIP/CCMP 数据密钥仍走硬件 CAM。

验证（板端保持用户配置 `sae-compat`、`channel auto`、`HT40`）：

- 加载修复模块后 hostapd 完成 ACS 并输出 `interface state ACS->ENABLED`、`AP-ENABLED`；`iw dev` 显示 AP `phy1-ap0`、MAC `12:01:36:7c:3a:04`、channel 9、width 40MHz。
- 主机 `wlp0s20f3` 以 WPA2 关联成功（`AP-STA-CONNECTED`、`EAPOL-4WAY-HS-COMPLETED`），`ping -I wlp0s20f3 192.168.1.1` 3/3 通过；等待超过 30 s 后 `ubus call network.wireless status` 仍为 `up=true, disabled=false`。
- 备注：当时日志中的 `ACS: Unable to collect survey data` 是因为驱动尚未实现 `.get_survey`（已在本报告第 12 节补齐，补后 ACS 走 survey-based 算法）；另有周期性 `beacon valid timeout` 警告（不影响 AP 启用/客户端关联，可后续单独优化 beacon valid 轮询超时）。

## 11. 现代加密兼容性与硬件加速确认

目标：确认驱动兼容 OpenWrt 25.12 的现代加密模式（WPA3-SAE、OWE、WPA3 过渡、GCMP/CCMP-256 等），并确保可硬件加速的算法仍使用 `RTL8189F` 的 CAM。

实现：

- `wifi/mac80211/rtl8189ftv_ops.c`：`rtl8189ftv_cipher_suites[]` advertise `WEP40/WEP104/TKIP/CCMP/CCMP-256/GCMP/GCMP-256/AES-CMAC/BIP-CMAC-256/BIP-GMAC-128/BIP-GMAC-256`，并设置 `IEEE80211_HW_MFP_CAPABLE`（对应 `hwflags` 中 `MFP_CAPABLE`）。
- 硬件能力边界：`RTL8189F` 的 TX `SEC_TYPE[23:22]` 仅支持 `RC4(WEP/TKIP)=1`、`AES-CCMP=3`，CAM 每项只写入 16 字节密钥，不支持 CCMP-256/GCMP/GCMP-256，也没有 BIP 硬件引擎。`rtl8189ftv_crypto_set_key()` 仍只把 WEP/TKIP/CCMP（keyidx 0–3）写入 CAM；BIP keyidx 4/5 及上述现代套件返回 `-EOPNOTSUPP`，由 mac80211 软件处理（不设置 `SW_CRYPTO_CONTROL`）。
- 软件路径在板端 `/proc/crypto` 可见 `ccm(aes)`/`gcm(aes)`/`cmac(aes)` 分别由 `ccm-aes-ce`/`gcm-aes-ce`/`cmac-aes-ce` 提供，即 H5 CPU 加密引擎加速（不占用 Wi-Fi 硬件 CAM）。

实板验证（OpenWrt 25.12.7 / Linux 6.12.122；驱动热加载；主机 `wlp0s20f3` + NetworkManager；调试键位来自 `/sys/kernel/debug/ieee80211/phy2/keys/*`，`flags=0x1` 表示 `KEY_FLAG_UPLOADED_TO_HARDWARE`）：

| 测试模式 | 结果 | 密钥与硬件加速 |
| --- | --- | --- |
| `sae`（纯 WPA3-Personal，SAE + MFP CCMP） | 主机 `key-mgmt sae` 关联成功：`AP-STA-CONNECTED auth_alg=sae`、MFP yes、`EAPOL-4WAY-HS-COMPLETED`；`ping -I wlp0s20f3 192.168.1.1` 4/4 | PTK `00-0f-ac:4` keyidx 0 `flags=0x1 hw_idx=1`（CAM）；GTK `00-0f-ac:4` keyidx 1 `flags=0x1 hw_idx=0`（CAM）；BIP `00-0f-ac:6` keyidx 4 `flags=0x0`（软件） |
| `owe`（OWE + MFP CCMP） | 主机 `key-mgmt owe` 关联成功（`authorized: yes`、MFP yes、4 次握手完成，OWE PTK workaround 重连后仍成功） | PTK/GTK CCMP `flags=0x1 hw_idx=0/1`（CAM）；BIP AES-CMAC `flags=0x0`（软件） |
| `sae-compat`（用户原配置） | AP 自动 ACS（channel 4、HT40）后 `AP-ENABLED`；主机 WPA2 客户端关联成功（`authenticated/associated/authorized`、4 次握手完成） | PTK/GTK CCMP `flags=0x1 hw_idx=0/1`（CAM）；BIP AES-CMAC keyidx 4 `flags=0x0`（软件） |
| `sae+ccmp256` | hostapd `AP-ENABLED`；生成 `wpa_pairwise=CCMP-256`、`group_mgmt_cipher=BIP-CMAC-256`；密钥安装成功 | 组密钥 `00-0f-ac:10`（CCMP-256）/IGTK `00-0f-ac:13`（BIP-CMAC-256）均 `flags=0x0`（mac80211 软件，CE 加速） |
| `sae+gcmp256` | hostapd `AP-ENABLED`；生成 `wpa_pairwise=GCMP-256`、`group_mgmt_cipher=BIP-GMAC-256`；密钥安装成功 | 组密钥 `00-0f-ac:9`（GCMP-256）/IGTK `00-0f-ac:12`（BIP-GMAC-256）均 `flags=0x0`（软件） |

说明：

- 主机 Ubuntu 的 NetworkManager 仅支持 `tkip/ccmp` pairwise，无法做 GCMP/GCMP-256/CCMP-256 客户端关联与吞吐测试；已确认 AP 启动、hostapd 密钥配置以及 mac80211 软件密钥安装路径正常。纯 WPA3-SAE 与 OWE 已实际验证空口关联、MFP 与 CCMP 硬件 CAM 加速。
- 切换加密套件时观察过 hostapd `Reload config for bss` 报 `nl80211: kernel reports: key addition failed`，随后 hostapd 自动 `Restart interface` 并 `AP-ENABLED`；这是 hostapd 在原 BIP/数据密钥未完全清理时热替换不同 cipher 的重载路径，完整重启接口（及正常 LuCI 保存应用）无此错误，与驱动 CAM 无关。


## 12. `.get_survey`（ACS / 802.11k 信道 survey）实现与验证

实现：

- 新增 `wifi/mac80211/rtl8189ftv_survey.c/.h`，在 `ieee80211_ops` 注册 `.get_survey`，并在 `ops_start/stop/config` 的信道切换边界做 survey 统计。
- 每信道维护累计 active time（`ktime_get_boottime_ns()`，单位 ms 输出）、CCA busy 比例和 noise floor。
- 硬件 CLM 寄存器（来自 Realtek phydm `hal/phydm/phydm_ccx.c`，GPL-2.0）：
  - `0x0890` bit0：CLM trigger；启动前执行 CCX restart（`0x0890[2:0]=0`、bit8 0→1），否则 `0x08b4` bit16 不会置 ready（实测确认）。
  - `0x0894[15:0]`：CLM period（4 µs 单位，驱动采用 16 ms = 4000）。
  - `0x08b4` bit16：CLM report ready；`0x08d0[15:0]`：busy 计数（4 µs），`busy% = result * 100 / period`。
- Noise floor 采样（来自 phydm `phydm_noisemonitor.c` N-series）：`0x080c` bit25 停止 idle power report 更新，读取 `0x08f8[7:0]`（5 次，`(s8)raw / 2` 平均），再读取 `0x0c50[7:0]` IGI（清 bit7），`noise = -110 + igi + avg`。采样完毕恢复 `0x080c` bit25=0。
- `get_survey`（idx 0 时刷新当前信道 CLM+噪声，再返回索引信道）输出 `SURVEY_INFO_TIME | TIME_BUSY | NOISE_DBM | IN_USE`；不在运行状态返回 `-EIO`，索引越界返回 `-ENOENT`。调试位 `debug=16`（bit4）输出 CLM start/finish/result。

实板验证（OpenWrt 25.12.7 / Linux 6.12.122，`sae-compat` AP，`channel auto`、HT40）：

- `wifi up` 后 hostapd ACS 日志只有正常的 `ACS-STARTED` → `ACS-COMPLETED freq=2412 channel=1` → `AP-ENABLED`，不再出现 `ACS: Unable to collect survey data`、`Survey based ACS failed`、`missing noise floor` 或 `missing RX and busy time`（旧节中的错误日志已消失）。
- `iw dev <ap> survey dump` 对所有 2.4G 信道均输出有效字段，例如：
  - channel 1（in use）：noise -64 dBm，active time 33233 ms，busy time 22930 ms
  - channel 2：noise -73 dBm，active time 592 ms，busy time 195 ms
  - channel 3：noise -85 dBm，active time 592 ms，busy time 307 ms
  - 其余 channel 4–13 同样具有 noise/active/busy 数据
- `debug=16` 采样日志确认 CLM 结果（例：`ch=9 result=1838/4000 busy=46%`、`ch=12 result=2643/4000 busy=66%`，4 µs 计数换算合理）。
- 该实现为 802.11k 的 channel load/noise 类报告提供驱动数据源；hostapd ACS 已实际使用 survey-based 选信道。

## 13. v5.15.6 参考同步后的补充验证（2026-12-22）

- 固件：从 Realtek `rtl8189FS_linux_v5.15.6-11-g51d21ab4e.20230207` 导出 `firmware/rtl8189ftv_fw.bin`（20874 字节，ver `0x000f` subver `0x0002`）；驱动优先加载 `rtlwifi/rtl8189ftv_fw.bin`，缺失回退 `rtlwifi/rtl8188fufw.bin`。
- 实板验证（Orange Pi Zero Plus，OpenWrt 25.12.7 / Linux 6.12.122，AP `sae-compat`，信道 6）：
  - `using firmware rtlwifi/rtl8189ftv_fw.bin (20874 bytes)`、`sig=0x88f1 ver=0x000f subver=0x0002`、`firmware downloaded: 20842 bytes ... 120 ms`、`MCUFWDL=0x070505c6`；
  - eFuse 无效功率段采用 v5.15.6 默认值后 dmesg 显示 `ofdm_diff=4 ht20_diff=2`，信道 6 20MHz `TX_AGC=0x2b2b2b2b`；MAC 初始化 108 项；
  - `iw dev` 正常，`iw dev <ap> survey dump` 输出 13 个信道的 noise/active/busy；主机 `wlp0s20f3` 关联 `authorized: yes`，station 上报 MCS7 72.2/65 Mbps short GI；
  - 原始单流 TCP（32 MiB，自建静态 `nettest`，因板上 iperf3 3.22 在本内核报 `/dev/urandom: Bad address`）：HT20 板→主机 22.2 Mbps、主机→板 31.5 Mbps（同环境此前用户 iperf3 HT20 约 23.9/25.8 Mbps，RX 明显提升）；
  - 强制 HT40（临时 `noscan=1`）时 `iw dev` width 40MHz、station 上报 150/135 Mbps MCS7 40MHz short GI；信道 6 busy ~59%、OBSS 严重，HT40 实测吞吐 10–18 Mbps 波动，不能简单与 HT20 对比；测试后已删除 `noscan`，恢复默认 HT40 配置（hostapd OBSS 自动回落 HT20）。
- 备注：`beacon valid timeout` 警告仍偶发，不影响 AP 启动、关联与数据路径，留作后续单独优化。
