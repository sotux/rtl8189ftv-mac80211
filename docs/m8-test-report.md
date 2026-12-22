# M8 AMPDU/AMSDU 与硬件 TX Report 测试报告

测试时间：2026-12-22
目标板：Orange Pi Zero Plus（Allwinner H5），OpenWrt 25.12.7 / Linux `6.12.122`
主机：通过有线网口 `enp176s0` 连接开发板 LAN `192.168.1.1`；测试使用主机内置 `wlp0s20f3`（信道 6、HT20），外置 USB `wlxa047d762edf1` 保持连接 `CHULAI-2.4G` 不变。
驱动构建：`make clean && make -j4` 交叉编译成功，无 warning/error；代码差异通过 `scripts/checkpatch.pl --strict`（0 errors / 0 warnings / 0 checks）。

## 1. 实现内容

### 1.1 AMPDU

- `rtl8189ftv_ops.c`：启用 `IEEE80211_HW_AMPDU_AGGREGATION`；HT 能力改为 `IEEE80211_HT_MAX_AMPDU_16K`（与厂商 SDIO 建议的 16K 一致）并增加 `IEEE80211_HT_CAP_MAX_AMSDU`。
- `rtl8189ftv_tx.c`：
  - 实现 `.ampdu_action`：`TX_START` 按对端 HT 能力设置 `REG_AMPDU_MAX_LENGTH(0x458)` 与 `REG_AMPDU_MIN_SPACE(0x45c)` 并返回 `IEEE80211_AMPDU_TX_START_IMMEDIATE`；`TX_OPERATIONAL` 按 station/TID 记录会话状态；`TX_STOP_CONT` 清理后调用 `ieee80211_stop_tx_ba_cb_irqsafe()`；`RX_START/RX_STOP` 为空操作。
  - TX descriptor 在 TID 会话 operational 且帧带 `IEEE80211_TX_CTL_AMPDU` 时置 `AGG_ENABLE[12]`、`AMPDU_DENSITY[22:20]`、`MAX_AGG_NUM[21:17]=0x1f`，否则置 `AGG_BREAK[16]`。
  - 每个 station 的 `drv_priv` 保存 `tid_tx_operational` 位图，支持 AP 多客户端各自独立的 BA 会话；`sta_remove` 清理。
- `platform/rtl8189ftv_mac.c`：在既有 `HT_SINGLE_AMPDU`/`MAX_AGGR_NUM`/`AMPDU_MAX_TIME` 基础上补齐 `AMPDU_MAX_LENGTH=0x3fff`、`AMPDU_MIN_SPACE`、`AMPDU_BURST_MODE=0x5f` 初始化。
- `rtl8189ftv_rx.c`：`RXFLTMAP1` 增加 `BIT(8)`（允许 RX BlockAckReq 上报），配合 mac80211 完成 RX BA 会话。

### 1.2 AMSDU

- 启用 `IEEE80211_HW_TX_AMSDU`、`IEEE80211_HW_SUPPORTS_AMSDU_IN_AMPDU` 与 `IEEE80211_HW_SUPPORT_FAST_XMIT`，由 mac80211 软件聚合 A-MSDU。
- 发送缓冲区由 4096 提升到 8192 字节，可容纳最大 7935 字节 A-MSDU + 40 字节 TX descriptor。
- TX 路径使用 `skb_copy_bits()` 复制线性/非线性（`frag_list`）skb 到 SDIO 缓冲区，兼容 A-MSDU 聚合后的 skb 布局。
- RX 侧沿用原有逐 MPDU 上报；A-MSDU 由 mac80211 解封装，硬件 REPORT 不改变普通 RX 帧格式。

### 1.3 硬件 TX Report

- `platform/rtl8189ftv_mac.c`：按上游 `rtl8xxxu` 初始化 `REG_TX_RPT_CTRL(0x4ec).BIT(1)`（报告定时器使能）、`REG_TX_RPT_CTRL+1=0x02`、`REG_TX_RPT_TIME(0x4f0)=0xcdf0`。
- `rtl8189ftv_tx.c`：
  - 对**未聚合**、单播、期待 ACK 且带 `IEEE80211_TX_CTL_REQ_TX_STATUS` 的帧（管理帧、ADDBA、EAPOL 等）设置 `SPE_RPT[19]` 与 `SW_DEFINE[11:0]` 报告 ID，并延迟完成该 skb。
  - 维护 32 个 pending report slot（spinlock 保护）与 200 ms 超时 work；`C2H_CCX_TX_RPT(0x03)` 到达时按 payload 中回显的 12 位 ID 匹配，使用 byte0 bit6/bit7（life time over / retry over）设置真实 ACK/失败状态，并调用 `ieee80211_tx_status_irqsafe()`。
  - 超时/停止/卸载时安全回收 pending skb（超时采用乐观 ACK 兜底并计数；停止时 `ack=false` 完成；卸载时释放）。
  - 聚合数据帧不延迟完成（硬件在 A-MPDU 聚合时按聚合批次上报，无法逐帧关联），完成后标记 `IEEE80211_TX_STAT_AMPDU`，使 minstrel 能按单帧 AMPDU 状态更新速率统计。
- `rtl8189ftv_rx.c`：RX C2H 分支把 `rpt_sel=1` 报文内容交给 `rtl8189ftv_tx_report_c2h()` 解析，不再只计数丢弃。
- 新增调试位 `debug=8`（bit3）：打印 C2H dump、`tx report id/fail/matched`，停止时输出 `frames/events/fail/timeouts/unmatched` 统计。

## 2. STA 模式验证

- 主机内置 `wlp0s20f3` 创建 WPA2-CCMP AP（SSID `rtl8189-test`，信道 6，HT20）；开发板 `wlan0` 用 `wpa_supplicant` 关联。
- 结果：
  - 关联成功，`ping` 主机 0% 丢包（1.9–8.1 ms）。
  - `iw dev wlan0 station dump` 显示 `tx bitrate: 72.2 MBit/s MCS 7 short GI`。
  - `debugfs .../agg_status` 显示 TID 0 的 RX/TX BA 会话均 active（RX=1/TX=1）。
  - 5 秒 TCP `iperf3`（板卡→主机）：sender 12.8 Mbps，receiver 11.9 Mbps；调试日志中观察到 3032 字节 A-MSDU 帧（2 个 1518 字节子帧聚合）。
  - 退出前切换 `debug=8` 并卸载模块，`tx report: frames=2 events=2 fail=0 timeouts=0 unmatched=0`（管理/状态帧报告全部匹配，无超时）。
- 与 M7 单流约 7 Mbps 的旧记录相比，吞吐明显提升；M7 使用信道 13、本次使用信道 6，绝对数值仅供趋势参考。

## 3. AP 模式验证

- 开发板以 `hostapd` 启动 WPA2-CCMP AP（SSID `rtl8189-ap-test`，信道 6，HT20，`wpa_group_rekey=15`），主机内置 `wlp0s20f3` 作为客户端关联。
- 结果：
  - 客户端 `authorized: yes`；双向 `ping` 0% 丢包；等待 15 秒 GTK rekey 后继续 ping 0% 丢包。
  - `agg_status` 显示 TID 0 的 RX/TX 与 TID 7 的 RX BA 会话均 active。
  - 5 秒 TCP `iperf3`：板卡→主机 7.4 Mbps（sender 8.4/receiver 7.4），主机→板卡 12.8 Mbps（sender 18.8/receiver 12.8）。
  - AP 客户端在线期间直接 `rmmod rtl8189ftv` 正常卸载，无 WARN/BUG/oops；统计 `tx report: frames=7 events=7 fail=0 timeouts=0 unmatched=0`。

## 4. 回归与清理

- 连续 5 次 `insmod` / `rmmod` 全部成功，`dmesg` 无 WARNING/BUG/Oops/Call trace/use-after-free/refcount 告警。
- `iw dev wlan0 scan` 正常发现 29 个 BSS。
- 启动/扫描阶段仍偶见 `RX error/overflow HISR=0x4...0021` 日志（M7 已记录），未导致卡死、断连或内核异常；后续 RX 调度优化仍保留在 backlog。
- 测试结束：卸载模块，删除板端 `/tmp` 临时文件，执行 `/etc/init.d/firewall reload` 清理临时规则；主机删除临时 NetworkManager profile，`wlp0s20f3` 恢复未连接状态，外置 USB `wlxa047d762edf1` 保持 `CHULAI-2.4G` 连接。

## 5. 已知限制与后续方向

- 硬件 TX report 仅用于未聚合的 `REQ_TX_STATUS` 单播帧；A-MPDU 聚合数据帧仍以发送完成乐观上报 ACK（但会设置 `TX_STAT_AMPDU` 供 minstrel 更新），因为当前硬件仅按聚合批次给出少量 CCX TX report，无法可靠关联每个聚合子帧。
- 省电模式、LED/电源管理、更多客户端长时间压测仍未实现/验证。
