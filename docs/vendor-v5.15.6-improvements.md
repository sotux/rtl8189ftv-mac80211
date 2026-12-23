# 对比 Realtek v5.15.6 的缺陷与性能改善清单

> 日期：2026-12-22  
> 参考源码：`$HOME/projects/rtl8189fs/rtl8189FS_linux_v5.15.6-11-g51d21ab4e.20230207`  
> 当前驱动：`rtl8189ftv-mac80211`（行号基于当前工作区，HEAD `df0d132` 之后的工作区代码）  
> 状态：**按本文逐项修复中**。P0-1 已按方案 2 实施并实板验证（mac80211 `minstrel_ht` 软件速率控制 + A-MPDU 批次采样真实 CCX TX status），实现细节、取舍与测试数据见 [software-rate-control-plan.md](./software-rate-control-plan.md) 第 8 节。
> 关联文档：[vendor-v5.15.6-reference.md](./vendor-v5.15.6-reference.md)、[implementation-plan.md](./implementation-plan.md)、[M9 测试报告](./m9-test-report.md)、[软件速率控制实施计划](./software-rate-control-plan.md)。

本文档记录将本驱动的 TX/RX、速率控制、信道/功率、校准与 survey 实现同 Realtek v5.15.6 对照后发现的缺陷、性能改进点和“已核对无需改动”的项目，作为后续修复和实板验证的顺序依据。

---

## 1. 结论速览

| 优先级 | 项目 | 性质 | 主要位置 |
| --- | --- | --- | --- |
| **P0-1** | TX 完成状态全部乐观 ACK，`minstrel_ht` 得不到真实反馈 | 正确性 / 吞吐根因 | `wifi/mac80211/rtl8189ftv_tx.c` |
| **P0-2** | RX 长度上限 `IEEE80211_MAX_FRAME_LEN` 与声明的 `MAX_AMSDU` 矛盾 | 正确性 / 丢包 | `wifi/mac80211/rtl8189ftv_rx.c`、`rtl8189ftv_ops.c` |
| **P0-3** | TX report 超时把失败报成 ACK；report ID 位宽与厂商不一致 | 正确性 / 管理帧可靠性 | `wifi/mac80211/rtl8189ftv_tx.c` |
| **P0-4** | Beacon work 在异步 TX 之前轮询 `BCN_VALID` | 竞态 / 假超时 | `wifi/mac80211/rtl8189ftv_tx.c` |
| **P1-1** | HT40 主信道/中心信道的 spur、notch、TX power 与 v5.15.6 不一致 | 性能 / 待 A/B | `platform/rtl8189ftv_phy.c` |
| **P1-2** | 缺少厂商 DIG/EDCCA/thermal tracking/DM watchdog | 性能 / 干扰适应性 | `platform/rtl8189ftv_phy.c` |
| **P1-3** | Survey/CLM 快速离开时采样丢失，busy 统计不累计 | 性能 / ACS、802.11k | `wifi/mac80211/rtl8189ftv_survey.c` |
| **P1-4** | RX A-MPDU/A-MSDU 状态字段不完整 | 兼容性 / 吞吐 | `wifi/mac80211/rtl8189ftv_rx.c` |
| **P2** | SDIO 固件下载路径、TX report 覆盖范围、RCR 过滤、`set_tx_power` 等 | 次要改进 / 待核对 | 见第 3 节 |

**建议先修 P0-1～P0-3，再重新评估 HT40 与速率控制；否则 `iperf3` 的 MCS/重传表现会被假 ACK 掩盖。**

---

## 2. P0：优先修正的明确问题

### P0-1 TX 完成状态全部“乐观 ACK”，`minstrel_ht` 实际没有真实反馈

**现状**

- `wifi/mac80211/rtl8189ftv_tx.c:920` 的对每个非 `SPE_RPT` 帧，在 SDIO 写入完成后立刻调用：

  ```c
  rtl8189ftv_tx_complete(rtl, skb, true);
  ```

- `rtl8189ftv_tx_complete()`（约 `:478`）给所有成功帧设置 `IEEE80211_TX_STAT_ACK`；A-MPDU 帧还固定设置：

  ```c
  info->status.ampdu_len = 1;
  info->status.ampdu_ack_len = 1;
  ```

- 因此单播数据、聚合数据和管理帧无论空中是否真正被 ACK，mac80211 都会看到成功。

**与厂商对比**

- Realtek v5.15.6 默认 `fw_ractrl=TRUE`，常规数据 TX descriptor 不写 `USE_DRIVER_RATE`/`TX_RATE`，由固件内部依据真实 ACK/重传做速率控制。
- 主线 `rtl8xxxu` 虽然也在发送后乐观 ACK，但设置了 `IEEE80211_HW_HAS_RATE_CONTROL`，不依赖 mac80211 的 `minstrel`。
- 当前驱动是“mac80211 `minstrel_ht` + 乐观 ACK”的混搭，`minstrel_ht` 无法看到失败/重传，无法降速或探测。

**影响**

在高干扰 2.4G/HT40 场景下，速率控制可能长期维持高 MCS，导致重传、吞吐抖动、周期性 0 速率；也会让后续 HT40/固件 RA 的 A/B 测试失真。

**修复方向（二选一）**

1. **恢复固件 RA**：数据 descriptor 去掉 `USE_DRIVER_RATE`/`TX_RATE`，调整或移除 H2C `0x40` 的 `DISPT|DISRA`，并考虑设置 `HAS_RATE_CONTROL`。此前固件 RA 实验退化可能受到描述符/其他 TX 问题干扰，应重新验证 HT20/HT40 与干扰环境。
2. **保留 `minstrel_ht`**：实现真实 TX status。至少不能让超时/未确认帧报 ACK；需要让硬件 TX report 覆盖用于速率反馈的帧，或设计合理的采样/聚合反馈机制；A-MPDU 的 `ampdu_len`/`ampdu_ack_len` 不能恒为 1。

**完成情况（P0-1，已实板验证）**

- 采用方案 1：设置 `HAS_RATE_CONTROL`，单播数据 descriptor 不再写 `USE_DRIVER_RATE`/`TX_RATE`，由固件 RA 选择速率；仅保留 HT 的 `DATA_BW`/`DATA_SC`/`DATA_SHORT`。
- 修正 H2C `0x40`：`DISRA=0`、`DISPT=1`、`init_ra_lv=1`，并按厂商规则裁剪 HT rate mask（BGN40 `0x000ff015`、BGN20 `0x000ff005`）；2.4G HT 站点使用 BGN 1SS（40M=`1`、20M=`3`）。
- 修正 `platform/rtl8189ftv_mac.c` 的 `ARFR0/ARFR1` 表，与厂商 `halhwimg8188f_mac.c` 字节表一致（`0x3e0ff000`、`0x000ff000`）。
- 改用 `.sta_state` 在 ASSOC/AUTHORIZED 下发 Media Status/H2C `0x40`，并在 AUTHORIZED 时为 TID 0..7 调用 `ieee80211_start_tx_ba_session()`，避免 `HAS_RATE_CONTROL` 下 mac80211 不启动 A-MPDU；STA 关联路径同时更新 AP 站点的 `rate_id`。
- 实板（Orange Pi Zero Plus，OpenWrt 25.12.7，HT40）验证：`tx stop` 显示 `ampdu` 占绝大多数、无 WARN/oops，iperf3 board→host 无 0 速率区间，host→board 约 42–44 Mbps。固件 RA 模式下必须解析 C2H `0x0C` RA report 并调用 `ieee80211_tx_rate_update()` 上报真实 TX rate；TX completion 不要伪造 `control.rates[0]`，否则 `iw station dump`/OpenWrt 页面会恒显示 1.0 Mbit/s 20MHz。

**P0-1 后续修正（2026-12-23）：2.4G HT 的 `RATE_ID` 不能用 GN（5）**

- 现象：板端 TX 方向 `iperf3 -R` 出现大量 TCP 重传（`Retr` 数百），吞吐下降。
- 根因：`rtl8189ftv_tx_rate_id()` 把仅含 OFDM 能力的 2.4G HT 站点误判为 GN 1SS（`rate_id=5`），固件 RA 使用 GN 表/掩码；实测 GN 表在 HT40 下吞吐约 9 Mbps 且重传明显。
- 修正：只要站点有 OFDM/CCK 且支持 HT，就使用 2.4G BGN 1SS 表（40M=`1`、20M=`3`）；`rtl8189ftv_tx_ht_ramask()` 同步使用 BGN mask。
- 实测（同一干扰环境、干净加载）：BGN 修正后 board→host `iperf3` TCP `Retr=0`（此前 GN 表约 3–8、minstrel 旧实现约 150–221 次重传），固件 RA 生效，无 WARN/oops。

**RA report 显示修正（2026-12-23）**

- 现象：OpenWrt 无线页面/`iw station dump` 的 `tx bitrate` 恒为 `1.0 MBit/s`、`20MHz`，与主机侧观察到的 MCS/40MHz 实际发送不符。
- 根因：`HAS_RATE_CONTROL` 下 mac80211 跳过 `ieee80211_tx_h_rate_ctrl()`，`control.rates[0]` 保持零值（legacy idx 0 = 1Mbps，无 40MHz flag）；`rtl8189ftv_tx_complete()` 对其设置 `count=1` 后，每个 TX status 都会把 station `last_rate` 更新为 1Mbps/20MHz。
- 修正：解析固件 C2H `0x0C` RA report（payload[0]=rate，bit7=SGI，0..11 legacy、12..19 MCS0..7；payload[1]=macid；payload[6]=bw），按 macid 查找站点并调用 `ieee80211_tx_rate_update()`；TX completion 中把 status rate 置为 `idx=-1,count=0`，不再上报伪造速率。
- 实板验证：`iw dev phyX-ap0 station dump` 显示实际 `MCS 4/6 40MHz`（如 `81.0 MBit/s MCS 4 40MHz`、`121.5 MBit/s MCS 6 40MHz`），`expected throughput` 从 0.875 Mbps 恢复为 70–107 Mbps，无 WARN/oops。

**冷启动关联失败修正（2026-12-23）**

- 现象：刷机冷启动后客户端能收到认证/关联响应并显示关联成功，但很快被 AP 以 `Reason 7 (CLASS3_FRAME_FROM_NONASSOC_STA)` 去认证，OpenWrt 显示未连接；重新 `rmmod/insmod` 模块后恢复，但重启必现。
- 根因：冷启动时固件 C2H TX report 的 `payload[6]` 未严格回显当前描述符 SW_DEFINE，驱动只按 ID 匹配导致所有报告 `unmatched` 并 200ms 超时，mac80211 把认证/关联响应判为未 ACK，hostapd 重试并拒绝 Class 3 帧。
- 修正：`rtl8189ftv_tx_report_c2h()` 先按 report ID 精确匹配，未命中时回退匹配最早到期的 pending slot（与 vendor 不校验 `seq_no`、单 outstanding 的语义兼容）。
- 实板验证：冷启动 `debug=0` 下 hostapd 正常完成 authenticated/associated/EAPOL-4WAY-HS-COMPLETED，`iw station dump` 显示关联成功且 RA report 更新 TX rate，无 WARN/oops。

**P0-1 方案切换（2026-12-23）：从方案 1（固件 RA）切换到方案 2（mac80211 软件 RC + 真实 TX status）**

- 2026-12-23 复测确认固件 RA 仍是 board→host 的主要瓶颈：HT20 信道 6 下固件 RA 约 10.7 Mbps（host 接收仅 MCS3 26 Mbps），而临时固定 MCS7、`DISABLE_FB=1` 可达 24.8 Mbps、接收端 0% 丢包；固定 MCS5 为 20.7 Mbps。
- 因此 P0-1 改用**方案 2**：移除 `HAS_RATE_CONTROL`，恢复 `minstrel_ht`；按 `info->control.rates[0]` 填写 `USE_DRIVER_RATE`/`TX_RATE`/`DATA_BW`/`DATA_SHORT`/`RATE_ID`；H2C `0x40` 改回 `DISPT|DISRA` 并去掉 `init_ra_lv`；关闭 C2H `0x0C` 对 station 速率的覆盖；为单播数据启用真实 TX status（CCX `0x03` report 成功/失败，禁止 SDIO 写完后乐观 ACK）。
- 阶段 1 先关闭 TX A-MPDU，避免 `ampdu_len`/`ampdu_ack_len` 无真实 BlockAck 状态；阶段 2 再调查 BA/BlockAck 状态或确认长期关闭 TX A-MPDU。详细步骤、测试矩阵与验收标准见 [software-rate-control-plan.md](./software-rate-control-plan.md)。
- 当前代码（`466d730`）仍是方案 1，以上为待实施状态；P0-2/P0-3/P0-4 修复保持不变。

### P0-2 RX 长度上限与 `IEEE80211_HT_CAP_MAX_AMSDU` 矛盾

**现状**

- `wifi/mac80211/rtl8189ftv_ops.c:58` 声明了：

  ```c
  IEEE80211_HT_CAP_MAX_AMSDU
  ```

- `wifi/mac80211/rtl8189ftv_rx.c:209` 却在接收时丢弃：

  ```c
  pkt_len < 14 || pkt_len > IEEE80211_MAX_FRAME_LEN
  ```

`IEEE80211_MAX_FRAME_LEN` 约 2.3KB，而 HT A-MSDU 最大可达 3839（未置 `MAX_AMSDU`）或 7935（置 `MAX_AMSDU`）字节。对端发送较大 A-MSDU 时，当前驱动会把它计入 `rx_bad_len` 并静默丢弃。

**建议**

- 将 RX 长度限制提高到 `RTL8189FTV_RX_DMA_SIZE` 范围内，并确认 mac80211 能够正常处理硬件上交的 A-MSDU；
- 在未验证 A-MSDU 支持前移除 `IEEE80211_HT_CAP_MAX_AMSDU`，但要注意：去掉该位只是从 7935 降到 3839，仍需允许 3839 字节 A-MSDU 或明确对端不会发送 A-MSDU。
- 重新测试 AP/STA 的 TCP/UDP 吞吐与 `rx_bad_len` 统计。

**完成情况（P0-2，已实板验证）**

- 将 `rtl8189ftv_rx_submit_frame()` 的长度上限从 `IEEE80211_MAX_FRAME_LEN` 提高到 `IEEE80211_MAX_MPDU_LEN_HT_7935 + 64`，与声明的 `IEEE80211_HT_CAP_MAX_AMSDU` 对齐。
- 实板验证 host→board iperf3 约 36 Mbps，`rx stop` 中 `bad_len=0`、`drop=0`，无 WARN/oops。

### P0-3 TX report 超时把失败当成功；report ID 位宽需对齐

**现状**

- `wifi/mac80211/rtl8189ftv_tx.c:624` 的超时处理：

  ```c
  for (i = 0; i < n; i++)
      rtl8189ftv_tx_complete(rtl, expired[i], true);
  ```

  管理帧、ADDBA、EAPOL 等 200ms 内没有收到 C2H TX report 时，会被上报为 ACK 成功，掩盖关联、重连或密钥协商失败。

- `wifi/mac80211/rtl8189ftv_tx.c:1936` 的 report ID：

  ```c
  report_id = payload[6] | ((u16)(payload[7] & 0x0f) << 8);
  ```

  厂商 `CCX_FwC2HTxRpt_8188f()` 只把 `payload[6]` 当作 `seq_no`，且厂商 `SW_DEFINE` 实际按 8 位 `seq_no` 使用。若硬件只回显低 8 位，累计发送超过 255 个 report 帧后会出现大量 `unmatched` 和超时。

**建议**

- 超时应调用 `rtl8189ftv_tx_complete(rtl, expired[i], false)`，或进入失败重试/统计流程；
- report ID 改为 8 位，或实板打印 `payload[6..7]` 确认硬件是否确实回显高 4 位；
- 检查 `tx_report_unmatched`、`tx_report_timeouts` 在长时间运行中是否增长。

**完成情况（P0-3，已实板验证）**

- `rtl8189ftv_tx_report_work()` 超时改为调用 `rtl8189ftv_tx_complete(rtl, expired[i], false)`，不再把失败报成 ACK。
- `SW_DEFINE` 报告 ID 改为 8 位，`rtl8189ftv_tx_report_c2h()` 只读取 `payload[6]`，与厂商 `CCX_FwC2HTxRpt_8188f()` 一致。
- 实板验证（开 `debug=8`）：`tx report: frames=16 events=16 fail=0 timeouts=0 unmatched=0`，board→host iperf3 约 25–40 Mbps，无 WARN/oops。

### P0-4 Beacon work 的 `BCN_VALID` 轮询时序不正确

**现状**

`wifi/mac80211/rtl8189ftv_tx.c:1323` 附近的 `rtl8189ftv_tx_beacon_work()`：

```c
rtl8189ftv_tx_handler(rtl->hw, NULL, skb);
for (i = 0; i < 300; i++) {
    usleep_range(50, 100);
    ... 读取 BCN_VALID ...
}
```

`rtl8189ftv_tx_handler()` 只把 beacon 排入 `tx_pending`，真正写入硬件由另一个异步 `tx_work` 完成。当前 `rtl->wq` 用 `alloc_workqueue(..., 0)` 创建，`max_active=0` 表示默认并发度，不是严格单线程有序队列。

**影响**

- 可能轮询到旧 beacon 的 `BCN_VALID` 状态；
- `tx_work` 尚未执行时提前超时，出现 `beacon valid timeout`；
- 与 tx_work 并发时缺乏同步保证。

**建议**

- 让 beacon 发送完成由 `tx_work` 触发检查，或在 `tx_beacon_work` 中等待明确完成信号后再轮询；
- 或改用单独的 delayed work 在发送后延迟检查，避免在 `beacon_work` 内直接假定发送已发生；
- 测试 AP 启动、Beacon 更新、CSA 和 `wifi reload` 时是否仍出现超时日志。

**完成情况（P0-4，已实板验证）**

- 将 `BCN_VALID` 轮询从 `rtl8189ftv_tx_beacon_work()` 移到 `tx_work()` 中实际完成 Beacon SDIO 写入之后，新增 `rtl8189ftv_tx_wait_bcn_valid()`。
- 实板多次 `wifi down`/`wifi up` 循环及客户端重连后，无 `beacon valid timeout`、无 WARN/oops，A-MPDU 正常。

---

## 3. P1：性能与稳定性改进

### P1-1 HT40 主信道/中心信道的 spur、notch、TX power

`platform/rtl8189ftv_phy.c:1328` 的 `rtl8189ftv_phy_config_channel()` 当前顺序：

1. RF 0x18 写 primary；
2. `rtl8189ftv_phy_spur_calibration(rtl, primary)`；
3. 设置 BB 带宽；
4. 最终 RF 0x18 写 `center | BW`；
5. TX power 使用 `primary`。

**厂商 v5.15.6 的行为**

- `core/rtw_wlan_util.c:set_channel_bwmode()` 先计算 `center_ch = rtw_get_center_ch(...)`；
- 传给 HAL 的 `current_channel`、`phy_SwChnl8188F()` 的 RF 0x18、`phy_SpurCalibration_8188F()` 和 `rtw_hal_set_tx_power_level()` 均使用 **中心信道**；
- 当前代码 `platform/rtl8189ftv_phy.c:1348` 的注释“Vendor calibrates spurs relative to the primary channel LO”与 v5.15.6 源码不符。

**建议**

- 保持 RF 0x18 读-改-写（保留 bits14..12）和 IQK 不动；
- 在同一板、同一信道做 A/B：当前 primary 方案 vs v5.15.6 center 方案；
- 重点关注主 1/中心 3、主 5/中心 7 等 spur 表和功率组不同的信道，以及主 6/中心 8；
- 先修 P0-1，否则速率控制失真会干扰吞吐结论。

**完成情况（P1-1 A/B 结论）**

- 在 P0-1 固件 RA 修复后，于同一板/同一信道 6 HT40（主机经 Wi-Fi 连接 AP）做了 A/B：
  - 当前 primary 方案：board→host iperf3 约 25–36 Mbps，A-MPDU 正常；
  - v5.15.6 center 方案（spur calibration 和 TX power 改传 `center`）：连续测试约 12–14 Mbps，吞吐明显下降。
- 结论：保留 primary 方案（`spur_calibration(primary)`、`set_tx_power(primary, ht40)`），不采纳 center 改动；后续如要继续，需要进一步确认 HT40 center 下 notch filter 和功率组对 1T1R 的影响。

### P1-2 缺少 DIG/EDCCA/thermal tracking/DM watchdog

当前驱动只有 PHY 初始化时的一次配置和第一次 `ops_start()` 的 path-A IQK，尚未实现厂商的：

- `rtl8188f_HalDmWatchDog()`；
- phydm DIG（动态 IGI）和 EDCCA 动态调整；
- `odm_txpowertracking_check()` / 温度跟踪；
- 周期性 IQK recovery。

在 2.4G OBSS 很重（实测 2427/2447 MHz busy 达 80–86%）的环境下，固定 IGI/EDCCA 和固定 TX 功率可能不适应干扰和温度变化。

**建议**

作为独立里程碑，先移植最小周期的 DIG/EDCCA/thermal tracking，并做开关对比；注意 AP 模式下动态 CCA/IGI 可能改变吞吐与兼容性，必须用 `iw survey dump`、`/proc/net/wireless`、iperf3 与长稳验证。

### P1-3 Survey/CLM 快速换信道容易丢失 busy 样本

`wifi/mac80211/rtl8189ftv_survey.c:266` 的 `survey_channel_leave()`：

```c
rtl8189ftv_survey_finish_clm(rtl, 0);
```

`wait_ms=0` 只检查一次 `CLM_READY`；如果扫描在信道停留短于 CLM 16ms 周期，忙时样本就丢失。`survey_get(idx==0)` 又会阻塞最多 60ms；`busy_pct` 只保存最后一次样本百分比，未按信道累计 busy time。

**建议**

- channel leave 时短等待 ready，或由异步 delayed work 收尾；
- 每信道累计 busy time 和 noise 样本，而不是只保留最新比例；
- 避免在 `get_survey()` 中长时间阻塞；
- 可提升 OpenWrt ACS 和 802.11k 邻居报告准确性。

**完成情况（P1-3，已实板验证）**

- `survey_channel_leave()` 的 CLM 收尾增加 `RTL8189FTV_CLM_LEAVE_WAIT_MS`（20 ms）短等待，减少快速换信道时丢失 busy 样本。
- `survey_entry` 新增 `busy_ns`，每次有效 CLM 结果按 4 us 单位累计 busy 时间；`survey_get()` 返回累计 `time_busy`，并把 `idx == 0` 的路径改为非阻塞收尾/重启 CLM，避免长时间阻塞。
- 实板 `iw dev phyX-ap0 survey dump` 可看到 `channel active time` / `channel busy time` / `noise`，无 WARN/oops。

### P1-4 RX A-MPDU/A-MSDU 状态字段不完整

`wifi/mac80211/rtl8189ftv_rx.c:153` 只解析了部分 RX descriptor 字段，没有使用 `QOS`/`AMSDU` 标志，也没有设置：

- `RX_FLAG_AMPDU_IS_LAST`；
- `RX_FLAG_AMPDU_DELIM_CRC_ERR`；
- `RX_FLAG_SHORTPRE` 等。

部分重组/解析由 mac80211 和硬件完成，但 P0-2 的长度限制是明确问题。如果后续启用 A-MSDU 或更复杂的 A-MPDU 场景，建议对照厂商 `rtl8188f_query_rx_desc_status()` 补齐相关字段，并在抓包/吞吐测试中确认。

**完成情况（P1-4，已实板验证）**

- 解析 `rtl8189ftv_rx_desc` 的 `splcp` 字段，根据其设置 HT 的 `RX_ENC_FLAG_SHORT_GI` 或 CCK 的 `RX_ENC_FLAG_SHORTPRE`；其余未使用的 A-MSDU/序列字段不保留冗余解析。
- 8188F 的 RX descriptor 没有暴露 A-MPDU last/delimiter CRC 字段，暂不伪造 `RX_FLAG_AMPDU_IS_LAST`/`RX_FLAG_AMPDU_DELIM_CRC_ERR`。
- 实板验证 host→board iperf3 约 27 Mbps，`rx_bad_len=0`、`rx_bad_rate=0`、无 WARN/oops。

---

## 4. 次要观察与待核对项

1. **TX report 只覆盖未聚合的 `REQ_TX_STATUS` 帧**：普通数据帧和 A-MPDU 帧没有真实 ACK（和 P0-1 同源）；如果保留 minstrel，需要重新设计数据帧反馈方式。
2. **RCR 控制帧过滤**：`wifi/mac80211/rtl8189ftv_rx.c` 的 `rx_config_filters()` 只在 `FIF_CONTROL` 时打开 `RCR_ACCEPT_CTRL_FRAME`；需确认 AP 模式下 mac80211 是否始终请求 `FIF_CONTROL`/`FIF_PSPOLL`，否则硬件可能过滤 PS-Poll/BAR 等控制帧。此项目前标记为待核对，不作为已确认 bug。
3. **`H2C 0x40`**：v5.15.6 只有 `H2C_8188F_MACID_CFG` 的宏定义，没有实际调用；当前驱动发送 `DISPT|DISRA` 是 minstrel 方案的一部分。若切换到固件 RA，需要整体调整，不能只去掉 `USE_DRIVER_RATE`。
4. **固件下载效率**：`firmware/rtl8189ftv_fw.c` 的 `fw_write_block()` 按 4 字节 CMD53 写入，尾部逐字节写；厂商还有 8 字节阶段。只影响加载时间，不影响运行期吞吐，低优先级。
5. **`set_tx_power`/`get_tx_power` 未实现**：影响用户态功率查询/设置；不是当前吞吐 bug，后续可补 cfg80211 回调。
6. **`rate_id` 与描述符细节**：当前 `rtl8189ftv_tx_rate_id()` 映射已按 M9 实测修正为 BGN 20M 1SS=3、40M 1SS=1；建议在更多 STA HT 能力组合下核对 `RATE_ID`/`TX_RATE`/`DATA_BW` 是否都与厂商 1T1R 表匹配。

---

## 5. 已核对：确认无需改动或不要误改的地方

以下项目已和 v5.15.6 源码逐项对比，后续不要盲目“同步”：

1. **PHY 表的 `0xA08` / `0xA78` / `0xC84` 差异不是 bug**
   - 厂商 `hal/phydm/rtl8188f/halhwimg8188f_bb.c` 使用条件表：`0x80000400 ... 0x40000000` 分支匹配 SDIO 接口，SDIO 分支值为 `0x8C038300`、`0x8900`、`0x21F60000`；USB 分支才是 `0x8C898300`、`0x900`、`0x11F60000`。
   - 当前驱动正好使用 SDIO 分支；`0xE60` 的两条表项是顺序覆盖，最终值也一致。
   - `docs/vendor-v5.15.6-reference.md` §14.2 第 11 条的“表同步差异”应结合上述条件分支理解，不应直接照抄 USB 分支值。
2. **HT40 子信道编码正确**
   - 当前 `sec_ch_above ? 2 : 1`、`CCK0_SIDEBAND`、`REG_DATA_SUBCHANNEL`、`REG_RESPONSE_RATE_SET` 与厂商 `phy_GetSecondaryChnl_8188F()` / `phy_PostSetBwMode8188F()` 对应，无需修改。
3. **TX 功率分组与 eFuse diff**
   - 1T1R eFuse 布局（`txpwr[11]` 的 MSB/LSB diff、HT20/BW40/OFDM diff）和 channel group 映射与厂商 `rtw_get_ch_group()` 一致。
4. **Crystal cap 写入**
   - `rtl8189ftv_phy_set_crystal_cap()` 写 `REG_AFE_XTAL_CTRL(0x24)` 的 bits[22:17]/[16:11]，与厂商 `phydm_set_crystal_cap_reg()` 对 8188F/8188E 的 `0x7ff800` mask 等效。
5. **上电/固件下载/eFuse/CAM**
   - 上电/下电序列、`MCUFWDL` 下载流程、eFuse 解析、MAC 回退、CAM 写序列已在实板验证；未发现明确 bug。
6. **SDIO TX FIFO 对齐与多帧 `agg_num`**
   - 当前 `rtl8189ftv_sdio_write_tx_fifo()` 的 4/512 字节对齐、`fifo_len>>2` 地址和首帧 `agg_num=k` 重算 checksum 与厂商 `sdio_write_port()` / `rtl8189fs_xmit.c` 一致。
7. **EDCA CW 编码**
   - `fls(cw_min)` / `fls(cw_max)` 与厂商 WMM 编码（如 CWmin=15 编码为 4）一致；AIFS 为 `aifs * slot + sifs`。
8. **H2C media status role 语义**
   - 厂商对 STA 关联的对端角色填 `H2C_MSR_ROLE_AP`，AP 侧每个 STA 填 `H2C_MSR_ROLE_STA`；当前实现与之一致，并非写反。
9. **现代加密兼容性**
   - CCMP/TKIP/WEP 走硬件 CAM；CCMP-256/GCMP/BIP 由 mac80211 软件回退，这是 RTL8188F/8189F 硬件能力限制，不是驱动错误。H5 CPU 的软件 AES 性能会限制 GCMP/WPA3 纯软件路径吞吐，但无法通过当前硬件加速。

---

## 6. 建议修复顺序与验证清单

### 阶段 A：修正 TX/RX 正确性（P0）

1. 修复 `rtl8189ftv_tx_work()`/`rtl8189ftv_tx_complete()` 的乐观 ACK 模型：
   - 明确选择固件 RA 或 minstrel 真实反馈方案；
   - 超时/失败帧不能报 ACK；
   - A-MPDU 状态不能再固定 `ampdu_len=1/ack_len=1`。
2. 修复 `tx_report_work()` 超时状态和 8/12 位 report ID。
3. 修复 RX 最大帧长，使其与 `MAX_AMSDU` 能力一致；验证大 A-MSDU 下的 `rx_bad_len`、丢包和吞吐。
4. 调整 beacon work 的 `BCN_VALID` 检查时序。

**阶段 A 验收**

- `iw dev wlan0 station dump` 能看到合理的 rate/retry 变化；
- 强制 HT20/HT40、干扰环境下 `minstrel_ht` 能随误码降速并恢复；
- 长时间运行 `tx_report_unmatched`、`tx_report_timeouts` 不持续增长；
- AP 启停、CSA、Beacon 更新无 `beacon valid timeout`；
- `rx_bad_len`/`rx_dropped` 无异常增长。

### 阶段 B：HT40 与 PHY 性能 A/B（P1-1）

- 保持 RF 0x18 读-改-写与 IQK；
- 只切换 spur/notch 和 TX power 使用 primary 还是 center；
- 在主 1/3、5/7、6/8 等组合记录 `iw survey dump`、吞吐、TX 重传和 RF/BB 寄存器回读；
- 结论写入 `docs/vendor-v5.15.6-reference.md` 或新的测试报告。

### 阶段 C：干扰适应性与动态校准（P1-2/P1-3）

- 先实现最小周期 DIG/EDCCA/thermal tracking；
- 改进 survey CLM 收尾和累计统计；
- 对比开关前后的 OBSS busy 环境吞吐与长稳。

---

## 7. 参考位置

- 驱动 TX：`wifi/mac80211/rtl8189ftv_tx.c`（`rtl8189ftv_tx_work`、`rtl8189ftv_tx_complete`、`rtl8189ftv_tx_report_work`、`rtl8189ftv_tx_report_c2h`、`rtl8189ftv_tx_beacon_work`）
- 驱动 RX：`wifi/mac80211/rtl8189ftv_rx.c`（`rtl8189ftv_rx_submit_frame`、`rtl8189ftv_rx_config_filters`）
- 驱动能力：`wifi/mac80211/rtl8189ftv_ops.c`（HT cap、cipher suites、ops）
- PHY/信道/功率：`platform/rtl8189ftv_phy.c`（`rtl8189ftv_phy_config_channel`、`rtl8189ftv_phy_set_tx_power`、`rtl8189ftv_phy_spur_calibration`）
- Survey：`wifi/mac80211/rtl8189ftv_survey.c`
- 厂商参考：
  - `core/rtw_wlan_util.c`：`set_channel_bwmode()`
  - `hal/rtl8188f/rtl8188f_phycfg.c`：`phy_PostSetBwMode8188F()`、`phy_GetSecondaryChnl_8188F()`
  - `hal/rtl8188f/rtl8188f_hal_init.c`：`CCX_FwC2HTxRpt_8188f()`、`rtl8188f_fill_default_txdesc()`、`SCMapping_8188F()`
  - `hal/phydm/rtl8188f/halhwimg8188f_bb.c`：BB 条件表
  - `hal/hal_com.c`：`rtw_hal_set_FwMediaStatusRpt_cmd()`
  - `core/rtw_mlme.c`：H2C media status role 映射
