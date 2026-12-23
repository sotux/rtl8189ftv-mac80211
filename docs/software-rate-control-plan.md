# RTL8189FTV 软件速率控制（P0-1 方案2）实施计划

> 日期：2026-12-23  
> 代码基线：`466d730`（本计划文档基线 `93d829d`）  
> 目标板：Orange Pi Zero Plus（Allwinner H5 + RTL8189FTV SDIO）  
> 测试环境：OpenWrt 25.12.7，Linux 6.12.122，mac80211 backports 6.18.67，主机 `wlp0s20f3`  
> 关联文档：[performance-optimization-plan.md](./performance-optimization-plan.md)、[vendor-v5.15.6-improvements.md](./vendor-v5.15.6-improvements.md)、[m9-test-report.md](./m9-test-report.md)

## 1. 决策

`docs/vendor-v5.15.6-improvements.md` 的 **P0-1** 有两个修复方向：

1. 方案 1：恢复固件 RA（`HAS_RATE_CONTROL` + H2C `0x40` rate mask），由固件选速；
2. 方案 2：保留 mac80211 `minstrel_ht`，为驱动补齐真实 TX status 反馈。

当前代码（`b888c97` 之后、`466d730`）采用的是**方案 1（固件 RA）**。  

**2026-12-23 决定：P0-1 切换为方案 2（mac80211 软件速率控制 + 真实 TX 状态）。**

原因：

- 固件 RA 在本板/本环境下长期退化到 MCS0~MCS3，HT20 板→主机只有约 10 Mbps；
- 同一位置固定 MCS7（清空 HT40 干扰、HT20 信道 6）实测 **24.8 Mbps、接收端 0% 丢包**，证明空口/RF/TX 通路可达高 MCS；
- 方案 1 只是把速率决策交给不可控的固件算法，方案 2 能由 mac80211 `minstrel_ht` 基于明确的重传/成功反馈选速，更符合原生 mac80211 驱动的长期目标；
- P0-3 已把 TX report 超时改为失败、报告 ID 改为 8 位；P0-4 已修正 Beacon 轮询。这些是方案 2 的基础，切换时保留。

## 2. 现状与差距

### 2.1 当前固件 RA 代码路径

- `wifi/mac80211/rtl8189ftv_ops.c`
  - `rtl8189ftv_wifi_register()` 设置 `IEEE80211_HW_HAS_RATE_CONTROL`，mac80211 不运行 `minstrel_ht`；
  - `.sta_state` 在 `AUTHORIZED` 时手动启动 TID 0..7 的 TX BA 会话。
- `wifi/mac80211/rtl8189ftv_tx.c`
  - 单播数据描述符不写 `USE_DRIVER_RATE`／`TX_RATE`，由固件 RA 选速；
  - H2C `0x40` 当前为 `DISRA=0`、`DISPT=1`、`init_ra_lv=1`（`cmd[2]` 的 `BIT(5)`）；
  - 解析 C2H `0x0C` RA report，并通过 `ieee80211_tx_rate_update()` 更新 station 显示速率；
  - `tx_work()` 在 SDIO 写入成功后对 batch 中所有帧直接 `rtl8189ftv_tx_complete(..., true)`；
  - 仅对 `!ampdu && REQ_TX_STATUS` 的帧设置 `SPE_RPT`，普通单播数据通常没有 `REQ_TX_STATUS`；
  - A-MPDU batch 中所有帧直接乐观 ACK；
  - `rtl8189ftv_tx_complete()` 把 `status.rates[]` 全部清为 `idx=-1/count=0`（这是为适配固件 RA 显示而加的）。
- `wifi/mac80211/rtl8189ftv_rx.c`
  - 分发 C2H `0x03` TX report 和 `0x0C` RA report；
  - 当前没有解析 BlockAck／逐 MPDU 的 ACK 状态。
- 工作区临时实验代码（未提交，不属于本计划基线）：
  - `force_tx_rate`、`force_tx_no_fb`、`force_no_ampdu` 模块参数；
  - `tx timing` 统计；
  - eFuse map dump。
  - 这些只用于之前 A/B，正式实现前必须清理，不能带入最终提交。

### 2.2 已取得的对照数据（HT20、信道 6、board→host UDP 反向）

| 配置 | 吞吐 | 丢包 | host 接收速率 |
|---|---:|---:|---|
| 固件 RA（当前代码） | 10.7 Mbps | 0% | MCS3 26 Mbps |
| 固定 MCS5，`DISABLE_FB=1` | 20.7 Mbps | 0% | MCS5 SGI 57.8 Mbps |
| 固定 MCS7，`DISABLE_FB=1` | **24.8 Mbps** | 0% | **MCS7 SGI 72.2 Mbps** |
| 固定 MCS2，`DISABLE_FB=1` | 8.6 Mbps | 2.8% | MCS2 SGI 21.7 Mbps |
| 固定 MCS0 | 2.9 Mbps | — | — |
| 固定 6M legacy | 2.55 Mbps | — | — |

补充观察：

- 固件 RA 的 C2H `0x0C` report 在流量期间降到 MCS0~MCS4，`payload[5]` 的 `per`/重试比很高；
- 之前 HT40 固定 MCS7 表现差是因为 40MHz 副信道被周边 AP 占用（OBSS），HT20 下可以稳定 MCS7；后续测试必须同时记录 `iw survey dump` 的信道占用；
- TX work 的时间统计显示 `wait_pg` 占绝大多数时间（约 90%），但它是 TX FIFO 页回收等待；先修速率控制/状态反馈，再回头优化 TX 页/OQT 调度。

## 3. 目标架构

```
mac80211 minstrel_ht
    │  info->control.rates[0]（MCS/legacy、BW、SGI、count）
    ▼
rtl8189ftv_tx_prepare()
    │  写描述符：USE_DRIVER_RATE、TX_RATE、DATA_BW/DATA_SC、DATA_SHORT、RATE_ID
    │  H2C 0x40: DISPT|DISRA（关闭固件 RA/power training）
    ▼
Hardware / firmware（只负责发送、硬件重试、CCX TX report）
    │  C2H 0x03 CCX TX report：payload[0] bit6/bit7 = life/retry over
    ▼
rtl8189ftv_tx_report_c2h() / tx_report_work()
    │  成功/失败状态 + 实际使用速率
    ▼
rtl8189ftv_tx_complete() → ieee80211_tx_status_irqsafe()
    │  IEEE80211_TX_STAT_ACK / failure + status.rates[0]
    ▼
minstrel_ht 更新 per-station/per-rate 成功率
```

驱动职责：

- 不维护软件速率表，不自己实现 RA；只把 `control.rates[0]` 翻译成硬件描述符字段；
- 管理帧、Beacon、组播、EAPOL/ARP 等特殊帧保持现有 1M/特殊处理；
- 固件不再负责速率选择，H2C `0x40` 关闭固件 RA；
- 任何 `minstrel_ht` 依赖的数据帧都必须在真实发送结果后上报 TX status，不能乐观 ACK。

## 4. 分阶段实施

### 阶段 0：基线清理

- 确认当前代码基线为 `466d730`（文档提交 `93d829d` 不改变代码）。
- 移除或隔离当前未提交的临时实验代码：
  - `force_tx_rate`、`force_tx_no_fb`、`force_no_ampdu`；
  - `tx timing` 统计；
  - eFuse map dump（除非改为独立 `debug` 开关且确认有价值）。
- 保留 `debug` 位开关，但性能测试必须 `debug=0`。
- 在实施前记录一次当前固件 RA 基线：HT20 channel 6 / HT40 channel 6，host→board 与 board→host，TCP/UDP 各 3 次；记录信道 busy 和 RSSI。

### 阶段 1：mac80211 软件速率控制最小可用版本

目标：让 `minstrel_ht` 真正控制单播数据速率，并拿到真实 TX status；先允许关闭 TX A-MPDU 以排除聚合状态缺失。

#### 1.1 移除 `HAS_RATE_CONTROL`

`wifi/mac80211/rtl8189ftv_ops.c`：

- 删除 `ieee80211_hw_set(hw, HAS_RATE_CONTROL);`；
- 先移除 `.sta_state` 中手动 `ieee80211_start_tx_ba_session()` 循环（阶段 1 不允许 TX A-MPDU；阶段 2 再评估）；
- `.ampdu_action` 暂时只保留 RX/STOP 必要处理，或对 `IEEE80211_AMPDU_TX_START` 返回 `-EOPNOTSUPP`（按 mac80211 行为验证），确保 mac80211 不启用 TX A-MPDU；
- 保留 `AMPDU_AGGREGATION` 前先验证 RX A-MPDU 是否仍正常；如果移除该 hw flag 会破坏 host→board RX 吞吐，则保留 flag、只在 TX 侧禁止 `AGG_ENABLE` 和 `SPE_RPT` 条件，避免影响 RX。

#### 1.2 按 `control.rates[0]` 填 TX 描述符

`wifi/mac80211/rtl8189ftv_tx.c` 的 `rtl8189ftv_tx_prepare()`：

- 对非管理、非组播、非特殊单播数据（`sta && !special && !is_bmc && !is_mgmt`）：
  - 读取 `struct ieee80211_tx_rate *txrate = &tx_info->control.rates[0];`
  - `txrate->idx < 0` 时退回 legacy 1M，避免描述符未初始化；
  - 传统速率：将 `txrate->idx` 映射为硬件 `tx_rate`（2.4G 标准 legacy 0..11；建议显式通过 `sband->bitrates[]`/`hw_value` 确认，不依赖臆测）；
  - HT 速率：`txrate->flags & IEEE80211_TX_RC_MCS` 时 `hw_rate = 12 + txrate->idx`（MCS0..7；超出范围退回低速率）；
  - 置 `USE_DRIVER_RATE`；
  - `dword4` 低 7 位写 `TX_RATE = hw_rate`；
  - `dword5` 写 `DATA_BW`：仅在 `IEEE80211_TX_RC_40_MHZ_WIDTH` 且 AP/STA 当前为 HT40 时置 bit5；否则写 `DATA_SC` 子信道（20MHz in 40MHz BSS）；
  - `dword5` 写 `DATA_SHORT`：`IEEE80211_TX_RC_SHORT_GI` 时置 bit4；legacy 时按 `control.short_preamble`；
  - 保留 `RATE_ID[20:16]`：2.4G HT 必须是 BGN 1SS（40M=`1`、20M=`3`），并且 `RATE_ID` 必须在 `rtl8189ftv_tx_ht_ramask()` 裁剪前计算；
  - **保持 `DISABLE_FB=0`**：历史实测（M9）单播数据置 `DISABLE_FB=1` 会导致 TX 页/OQT 回收周期性停顿，吞吐掉到 5 Mbps 以下；如要 A/B `DISABLE_FB`，必须单独记录并回退；
  - 保留 `DATA_RATE_FB_LIMIT` 的现有值；阶段 1 不实现多速率链，`control.rates[1..3]` 暂不使用（minstrel_ht 仍会按每帧 status 调整下一次 rates[0]；若后续需要硬件 fallback 链，再单独设计）。
- 管理/Beacon/组播/EAPOL/ARP 保持现有 `USE_DRIVER_RATE + TX_RATE=1M` 路径，不受软件 RC 影响。

#### 1.3 关闭固件 RA 配置

`rtl8189ftv_tx_h2c_rate_mask()`：

- 恢复 `DISRA` 宏并置位：
  - `cmd[3] = RTL8189FTV_H2C_MACID_CFG_DISPT | RTL8189FTV_H2C_MACID_CFG_DISRA | (ht40 ? BIT(0) : 0);`
- 移除 `cmd[2]` 中的 `BIT(5)`（`init_ra_lv=1` 是固件 RA 参数，软件 RC 不启用）：
  - `cmd[2] = (rate_id & 0x1f) | (sgi ? BIT(7) : 0);`
- 仍保留 rate mask/rate_id 字段供硬件表/H2C 使用；确认 AP STA 的 `sta->deflink.supp_rates` 与 HT MCS mask 正确。

#### 1.4 关闭固件 RA report 覆盖 station 速率

- `rtl8189ftv_tx_ra_report()` 在软件 RC 下不要调用 `ieee80211_tx_rate_update()`；
- 建议阶段 1 直接将 C2H `0x0C` 处理改为 debug-only/return，避免固件残留 report 覆盖 mac80211 的 RC 结果；
- station 显示速率改由 mac80211 的 TX status（`status.rates[0]`）驱动；验证 `iw station dump` 不再恒显示 1M/20MHz。

#### 1.5 真实 TX status（阶段 1：非聚合单帧）

- 对每个需要速率反馈的单播数据帧（不能只依赖 `IEEE80211_TX_CTL_REQ_TX_STATUS`；普通数据帧通常不置该位）：
  - 在 `tx_prepare()` 设置 `SPE_RPT`（dword2 bit19）和 8 位 `SW_DEFINE` id（dword6），`tx_report_frames++`；
  - 条件：`sta && !ampdu && !is_bmc && !is_mgmt && !special && !NO_ACK && !beacon`；
  - 阶段 1 将 `ampdu` 强制为 false（或确保 TX BA 不建立），保证每帧都能拿到 CCX report；
- `tx_work()`：
  - `k_send == 1` 且 `SPE_RPT` 时沿用 `rtl8189ftv_tx_report_track()`，SDIO 写完后不要立即 `tx_complete`，等待 C2H；
  - 非 report 帧（管理/组播）仍按原逻辑完成；
  - 若 `tx_report_slots` 不足/高吞吐下出现 `tx_report_unmatched`，将槽位从 32 提升到 64/128 并实测；注意 `tx_report_lock` 和 report 匹配顺序；
- `tx_report_c2h()`：
  - 成功：`fail = payload[0] & (BIT(6)|BIT(7))` 为 0；失败：置位；
  - 沿用 P0-3 的 200ms 超时转失败，不得超时报 ACK；
  - 冷启动回退匹配 earliest pending slot 保留（保证认证/关联帧）；
- `tx_complete()`：
  - 对软件 RC 不能无条件清空 rates：
    - 调用 `ieee80211_tx_info_clear_status(info)` 后，若 `info->status.rates[0].idx >= 0`，设置 `status.rates[0].count = 1`，其余 rates 置 `idx=-1, count=0`；如果 `idx < 0`（无 rate），按 1M 回退并上报；
    - `ack && !no_ack` 才置 `IEEE80211_TX_STAT_ACK`；
    - 失败时清除 ACK，让 `minstrel_ht` 看到失败；
    - 阶段 1 不报告 `TX_STAT_AMPDU`（因为 TX A-MPDU 关闭）；如 RX 仍有 A-MPDU，不混淆 TX status；
  - `status.rates[0]` 的 idx/flags 来自 `control.rates[0]`（硬件实际使用的 rate、40MHz、SGI）；如果 firmware 实际重试/降级（`DISABLE_FB=0` 时可能发生），从 CCX report 无直接 rate 字段，阶段 1 先按发送设定速率上报，后续若发现偏差再考虑记录硬件实际 rate。

### 阶段 2：A-MPDU 与更准确的反馈

阶段 1 验收后再决定是否恢复 TX A-MPDU。需要先做实验确认硬件/固件能力，不能直接重新打开乐观 ACK：

1. **确认 CCX report 是否支持 A-MPDU**：
   - 在 A-MPDU batch 首帧/所有帧置 `SPE_RPT`，抓 `debug` C2H `0x03`，观察是否返回多个 report、id 是否匹配、flag 是否有意义；
   - 对照 vendor `CCX_FwC2HTxRpt_8188f()`：它只读取 payload[0] 的 retry/life over 和 payload[6] seq_no，没有每 MPDU 计数。
2. **BlockAck/BA bitmap 路径调查**：
   - 检查硬件是否把 BA 帧上交/过滤（`RXR`、`RXFLTMAP1_BAR`、vendor BA/AMPDU 处理）以及能否解析 BA bitmap；
   - 如果硬件/固件只把 BA 用于内部重传、不向驱动暴露每 MPDU ACK：
     - **保持 TX A-MPDU 关闭**，以单帧 CCX feedback 为准；记录吞吐上限；
     - 或在确认安全性后设计“有限聚合 + 采样反馈”的降级策略，但必须明确不能伪造 `TX_STAT_AMPDU` ACK，且需单独测试；
   - 若可暴露 BA bitmap：实现每 MPDU 状态，正确设置 `status.ampdu_len`/`status.ampdu_ack_len` 和 `status.rates[]`，再恢复 TX A-MPDU 并对比。
3. **速率链/重试**：
   - 若 mac80211 下发 `control.rates[1..]`，评估硬件是否支持多速率 fallback；当前计划用 `control.rates[0]` + 硬件重试，暂不实现 4 段 firmware 重试链；
   - 记录 `status.rates[0].count` 能反映的粒度限制（CCX report 只给 fail flag，无 retry count），必要时在调试计数中记录失败率供验证。

### 阶段 3：调优与回归

- 关闭/移除 C2H RA report 显示路径，确认 `station dump` 的 `tx bitrate` 来自 `minstrel_ht`；
- 检查 `tx_credit_waits`/`tx_credit_retries`、`beacon valid timeout`、`tx_report_timeouts/unmatched`；
- 若单帧 CCX 吞吐达不到目标，优先排查：
  1. `tx_report_slots` 容量/匹配、C2H 处理延迟；
  2. SDIO TX 单帧开销、`tx_work` 调度；
  3. TX page/OQT 页回收（之前 `wait_pg` 占 90% 时间）；
  4. 是否需要在非聚合路径优化批处理（注意 `SPE_RPT` 当前会禁用 `tx_scan_batch` 批处理，这是预期行为；不能为了吞吐牺牲状态准确性）；
- 回归 P0-2（RX 长度）、P0-3（TX report 超时/ID）、P0-4（Beacon 轮询）行为；
- 检查加密/STA/AP/cold boot 关联/重连/长稳。

## 5. 测试与验收

### 5.1 命令与记录项

每次测试前恢复板端配置到目标信道/带宽，`debug=0`；主机 `iw dev wlp0s20f3 get power_save` 为 off；确认 `ip route get 192.168.1.1` 走无线接口（避免有线同网段干扰）。

```sh
# 主机
ip route get 192.168.1.1
iw dev wlp0s20f3 station dump | grep -E 'signal|bitrate|packets|retries|failed'
iperf3 -c 192.168.1.1 -t 10           # host -> board
iperf3 -c 192.168.1.1 -R -t 10        # board -> host
iperf3 -c 192.168.1.1 -R -u -b 100M -t 10

# 板端（AP 接口名不固定，用 iw dev 查询）
ap=$(iw dev | awk '/Interface/{iface=$2} /type AP/{print iface}')
iw dev "$ap" station dump | grep -E 'tx bitrate|rx bitrate|signal|packets'
iw dev "$ap" survey dump | sed -n '/2437 MHz/,+4p'
# 测试后 wifi down 查看 dmesg 的 tx stop / rx stop / tx timing
```

每组记录：

- host→board 与 board→host TCP/UDP 吞吐（各 3 次）；
- host 侧 `rx bitrate`/`tx bitrate`、板端 `tx bitrate`/`rx bitrate`；
- `tx stop`：`pkts/bytes/batches/ampdu/waits/retries/drop/err`；
- `rx stop`：`drop/err/c2h/crc/icv/invalid/bad_len/bad_rate`；
- `dmesg` 中 `WARN`/`BUG`/`oops`/`beacon valid timeout`；
- 若有 `debug=8` 诊断，仅短时间使用，不能用于吞吐数字。

### 5.2 阶段验收标准

- 阶段 1：
  - `HAS_RATE_CONTROL` 已移除，`minstrel_ht` 实际控制速率；
  - 单播数据 TX 描述符显示 `USE_DRIVER_RATE=1`、`TX_RATE` 随流量变化、`DISABLE_FB=0`；
  - 每个数据帧最终都有 TX status（成功/失败），不再在 SDIO 写完后乐观 ACK；
  - `tx_report_unmatched`/`timeouts` 在常规流量下可控（记录基线，不出现大量增长）；
  - HT20 channel 6 board→host 持续 TCP/UDP 达到 **20~30 Mbps 或以上**（优先目标 25 Mbps），host→board 不明显回退（目标 25~35 Mbps）；
  - `iw station dump`/OpenWrt 无线页面速率不再恒显示 1Mbps/20MHz；
  - 冷启动认证/关联、WPA2-CCMP、STA/AP、无 `WARN/oops`。
- 阶段 2（若恢复 A-MPDU）：
  - 必须能解释每个聚合帧的 ACK/失败状态，`ampdu_len`/`ampdu_ack_len` 不是固定 1；
  - 若无法获得真实 BA 状态，则保持 TX A-MPDU 关闭，并在文档中记录取舍和吞吐；
  - 对比阶段 1 吞吐与重传，确认净收益后再启用。
- 最终：
  - `make -j4 W=1` 无新增 warning；`scripts/checkpatch.pl --no-tree -f` 0 errors/warnings；
  - 清理临时调试参数和 `.ko`/`.o` 产物；
  - 记录最终推荐配置（HT20/HT40、信道、A-MPDU 状态）；
  - 若更新固件包，重新生成 OpenWrt tarball 并更新 `openwrt-cust` 的 `PKG_SOURCE_VERSION`/`PKG_MIRROR_HASH`（按 Agent.md 规则）。

## 6. 风险与回滚

| 风险 | 影响 | 应对 |
|---|---|---|
| 去掉乐观 ACK 后，真实失败率暴露，短期吞吐下降 | 可能低于固件 RA 的 10 Mbps | 先固定 MCS7/HT20 验证链路，再调 `tx_report_slots`/超时；对比阶段 1 与基线 |
| CCX report 只有 pass/fail，无重试次数 | minstrel 统计粒度粗 | 记录 `status.rates[0].count=1` 的局限；失败率由多个帧统计；后续评估 BA 状态 |
| 单帧 CCX report 使 `SPE_RPT` 帧无法批处理 | SDIO 开销上升 | 作为阶段 1 安全代价接受；阶段 2 调查 A-MPDU 后再优化 |
| TX A-MPDU 关闭影响吞吐 | 可能达不到 HT40/高突发目标 | 阶段 2 研究 BA 状态；不能确认安全状态前不恢复 |
| `DISABLE_FB=1` 历史陷阱 | TX 页/OQT 停顿，吞吐 <5 Mbps | 保持 `DISABLE_FB=0`，不在正式代码中默认置位 |
| H2C `0x40` 误配 `DISRA/rate_id` | 固件仍参与 RA 或选错表 | 阶段 1 按本计划改 `DISPT|DISRA`、去掉 `init_ra_lv`，保留 BGN 1SS rate_id 并实板验证 |
| 回滚 | 方案 2 出现不可接受回退 | 保留方案 1 的 `466d730` 作为回滚基线；P0-2/P0-3/P0-4 独立保留 |

## 7. 执行清单

- [x] 阶段 0：清理未提交临时实验代码并记录固件 RA 基线（临时 timing/eFuse 调试代码已清理）
- [x] 阶段 1.1：移除 `HAS_RATE_CONTROL`；阶段 1 曾临时关闭 TX BA，最终在阶段 2 恢复 A-MPDU
- [x] 阶段 1.2：按 `control.rates[0]` 填 `USE_DRIVER_RATE`/`TX_RATE`/BW/SGI/`RATE_ID`，保持 `DISABLE_FB=0`
- [x] 阶段 1.3：H2C `0x40` 切到 `DISPT|DISRA`、去掉 `init_ra_lv`
- [x] 阶段 1.4：关闭 C2H `0x0C` 对 station 速率的覆盖
- [x] 阶段 1.5：单播数据真实 CCX TX status（成功/失败）；最终采用 A-MPDU 批次采样，未采样帧不伪造 ACK
- [x] 阶段 1 实板验证：HT20 信道 6、TCP/UDP、双向吞吐、模块加载/卸载、无 WARN/oops（STA/HT40 沿用前序 M7–M9 回归）
- [x] 阶段 2：调查 CCX/A-MPDU/BA 状态；确认无每 MPDU BA bitmap 暴露，采用“同速率批次 + 每个 A-MPDU 采样一个代表 MPDU”的方案并记录取舍
- [x] 阶段 3：调优 `tx_report_slots`（256）/超时（200 ms）/批次采样、速率统一分组、`wait_pg` 轮询延迟；记录最终吞吐
- [x] 清理临时参数与构建产物，`make -j4 W=1`、`checkpatch.pl`、文档更新
- [ ] 推送并更新 `openwrt-cust`（待后续需要时执行）

## 8. 实施记录（2026-12-23）

### 8.1 最终实现

- `wifi/mac80211/rtl8189ftv_ops.c`
  - 移除 `IEEE80211_HW_HAS_RATE_CONTROL`，由 mac80211 `minstrel_ht` 控制速率；
  - 保留 `AMPDU_AGGREGATION`，AP/STA 关联授权后启动 HT TID 的 TX BA 会话。
- `wifi/mac80211/rtl8189ftv_tx.c`
  - 单播数据按 `control.rates[0]` 填 `USE_DRIVER_RATE`、`TX_RATE`、`DATA_BW`/`DATA_SC`、`DATA_SHORT`，保留 `RATE_ID` 与 `DISABLE_FB=0`；
  - H2C `0x40` 使用 `DISPT|DISRA`，移除 `init_ra_lv`；
  - 删除 C2H `0x0C` 固件 RA report 路径，station 速率只由 mac80211 TX status 驱动；
  - `tx_complete()` 从 TX 描述符还原实际 rate/BW/SGI/短前导并上报 `status.rates[0]`；管理/认证/关联帧继续按 `REQ_TX_STATUS` 等待真实 CCX report；
  - **关键修复**：TX 批处理按 `(qsel, macid, BMC, TX_RATE, BW/SGI, AGG_ENABLE)` 统一分组，避免把不同速率或非聚帧混入同一个 A-MPDU；否则 minstrel 的采样帧状态会被错误归属，实测速率停在 MCS3 附近；
  - A-MPDU 批次采样：整批 MPDU 写同一个 CCX report ID，只跟踪一个代表 MPDU；采样条件按当前速率自适应——未达到最高率（MCS7 + SGI + 对应 BW）的 A-MPDU 每 2 ms 采样一次以加速收敛，稳定在最高率后每 25 ms 采样一次以降低 SPE_RPT 开销；收到真实 C2H `0x03` 后将该代表 MPDU 的成功/失败上报，并按 `ampdu_len=k_send` 设置 `IEEE80211_TX_STAT_AMPDU`/`status.ampdu_len` 供 minstrel_ht 批量计分（固件无逐 MPDU BA bitmap 的近似）；未采样 MPDU 用 `ieee80211_free_txskb()` 释放，不伪造单帧 ACK；超时同样不伪造失败；
  - 报告槽位 256 个；优先按 CCX report ID 精确匹配，ID 不匹配时回退到截止时间最早的 pending slot（不限管理帧），用于容忍固件 report ID 不可靠/延迟；
  - HT 且当前无已关联非 HT STA 时不给 HT 数据帧设置 `CTS_SELF_ENABLE`（legacy/管理帧以及存在非 HT STA 时仍保留 CTS-to-self 保护），避免 hostapd 始终广播 CTS-protection 时为每个 HT A-MPDU 附加不必要的保护开销；
  - `tx_report_no_slot`/`unmatched`/`timeouts` 纳入 `debug=8` 的 `tx report` 统计；清理所有临时 timing 调试统计。

### 8.2 CCX/A-MPDU 实验结论与取舍

- 非聚合单帧（`AGG_ENABLE=0`）CCX report 基本 100% 返回；
- `AGG_ENABLE=1` 的 A-MPDU 下，固件只在部分批次/MPDU 返回 CCX report（实测每 MPDU 约 6–24%，整批相同 ID 时每 A-MPDU 约 0.5–0.7 个 report）；没有可用的每 MPDU BlockAck bitmap；
- 未聚合的 `AGG_BREAK` 探针混入活跃 BA 会话会导致吞吐崩溃/Beacon valid timeout，因此不可行；
- 关闭 TX A-MPDU 时单帧 MCS7 吞吐只有约 7–10 Mbps；恢复 A-MPDU + 采样反馈后可达 15–24 Mbps，因此最终保留 A-MPDU，并明确采用**代表 MPDU 采样**而非整批乐观 ACK/伪造 `ampdu_len`；
- 这与阶段 2 中“能解释每个聚合帧 ACK/失败状态”的严格条件不完全一致，属于当前 8188F 固件能力限制下的取舍，后续若获得 BA bitmap 或稳定 per-MPDU 上报再替换。

### 8.3 最终实板测试

环境：Orange Pi Zero Plus + RTL8189FTV，OpenWrt 25.12.7 / Linux 6.12.122，AP HT20 信道 6，WPA2-CCMP；主机 `wlp0s20f3` 关联 `Orange_Pi`，power save off，RSSI 约 -28～-42 dBm。

| 场景 | 结果 |
|---|---|
| board→host TCP（5 s，`iperf3 -R`） | sender 约 20.4 Mbps / receiver 约 19.0 Mbps，0 重传 |
| board→host UDP（100M offered，5 s） | 约 20.6 Mbps sender/receiver，丢包约 0.2% |
| host→board TCP（5 s） | sender 约 27.3 Mbps / receiver 约 22.4 Mbps |
| 板端 station 速率（传输中/结束时） | AP→host `MCS 7 short GI 72.2 Mbps`，host→AP `MCS 7 short GI` |
| `tx stop`（模块运行期间多次 5 s 流量累计） | `ampdu=24259/24742`，`retries=0`，`drop=0`，`err=0` |
| `tx report` | 典型 `frames≈4280, events≈2227, fail≈7, timeouts≈2053, unmatched≈150, no_slot=0`；丢报告不伪造失败 |
| RX | `drop=0`，`err=1`（偶发），`crc/icv/invalid/bad_len/bad_rate=0`；无 WARN/BUG/oops |
| 构建与风格 | `make -j4 W=1` 通过（仅既有 `MODULE_DESCRIPTION` 警告），`checkpatch.pl --no-tree -f` 0 errors / 0 warnings |

说明：2.4 GHz 环境在不同时段波动明显，同一代码固定 MCS7/无采样时也测到过 UDP 17.6 Mbps、TCP 15.3 Mbps，以及较好的 24 Mbps；表中为最终清理版本的一次代表性结果。`tx timing` 临时统计已移除，不再输出；TX page/OQT 等待仍是后续吞吐优化点。

### 8.4 后续 TX 吞吐优化（2026-12-23，HT40/WPA3 环境）

- 速率反馈：将原先“每个 A-MPDU 都采样”改成了自适应采样：未达到 MCS7/SGI/HT40 时 2 ms 采样，稳定最高率后 25 ms 采样；整批同 ID + `ampdu_len` 权重上报，并对固件 report ID 延迟/错配做 pending-slot 回退。固定 MCS7、无 SPE_RPT、无 HT CTS 时实测 UDP TX 可达约 74 Mbps，证明 SPE_RPT 开销是之前 UDP TX 低至约 52 Mbps 的主要原因。
- 聚合与保护：批处理要求每帧 `AGG_ENABLE=1` 且聚合参数一致，避免 BA 建立/拆除期间非聚帧混入；HT 帧在没有非 HT STA 时省略 CTS-to-self，实测一小时内 CTS 计数从每包一次降到仅 71 次，legacy/管理帧及多客户端混合场景仍保持保护。
- 未保留的实验：AVAL/TQPNT 页信用中断（阈值语义/调度未达预期，UDP 反降至 35–59 Mbps）、延长 OQT/页轮询间隔到 180 µs（等待反而拉长）、关闭所有 HT CTS 之外的 EDCA TXOP 改动、增大 pending/OQT 阈值、固定 MCS7、禁用采样等均未优于当前组合，已回退。
- 最终实板结果（Orange Pi Zero Plus，OpenWrt 25.12.7 / Linux 6.12.122，SDIO mmc0 50 MHz 4-bit high-speed，AP HT40 信道 6，WPA3-SAE，主机 `wlp2s0` 192.168.1.208，RSSI -32 dBm，MCS7 40 MHz SGI 150 Mbps）：
  - board→host UDP（3 s warmup + 8 s，200M offered）：sender 73.2 / receiver 73.1 Mbps，0 丢包；
  - board→host TCP（3 s warmup + 8 s）：sender 66.2 / receiver 63.2 Mbps，0 重传；
  - host→board UDP：sender/receiver 86.4/86.3 Mbps；TCP：sender/receiver 73.5/69.5 Mbps；
  - `tx stop`：`ampdu=155767/155843`，`retries=0`，`drop=0`，`err=0`；`tx report`：`frames=1796 events=1627 fail=0 timeouts=169 unmatched=43 no_slot=0`；RX `drop=0`，无 WARN/oops。
- 构建注意：需使用 OpenWrt 正在使用的 `linux-sunxi_cortexa53/linux-6.12.122` 与对应 `symvers/mac80211.symvers`，并加 `CONFIG_DEBUG_INFO_BTF_MODULES=` 关闭 BTF 校验，否则板端加载模块会因 BTF 校验失败；`make` 无 warning，`checkpatch.pl --no-tree` 0 errors/0 warnings。

### 8.5 TX report 生命周期修复与 AMPDU retry 位核对（2026-12-23）

- **修复 TX report 与 tx_work 的 use-after-free 竞态**：压力测试在 `rtl8189ftv_tx_work()` 的 `__skb_dequeue(&batch)` 发生内核 Oops（写 NULL+8，`panic_on_oops=1` 后看门狗/panic 重启）。原因是采样/管理帧 `report_skb` 在写入 SDIO 前已登记到 report slot，但 skb 仍挂在本地 `batch` 链表；C2H handler 在另一个 worker 上下文收到 report 后调用 `rtl8189ftv_tx_complete_ex()` 释放该 skb，随后 `tx_work` 再遍历本地 batch 时链表已被破坏。修复：登记 report slot 前先 `__skb_unlink()` 将 `report_skb` 从本地 batch 摘除，由 C2H handler 独占其生命周期；SDIO 写失败时 `rtl8189ftv_tx_report_cancel()` 返回是否真正移除了 slot，仅在仍持有 skb 时重新入队 drop，避免触碰已被 report 释放的 skb。修复后 30 s 200M UDP + 15 s TCP 压力测试稳定，无 Oops。
- **`FWHW_TXQ_CTRL` bit7（`EN_AMPDU_RTY_NEW`）核对**：原厂 8188F SDIO 初始化顺序是先由 `_InitRetryFunction()` 置 bit7，随后立即由 `_InitBurstPktLen_8188FS()` 清 bit7，因此驱动保留清零与厂商最终状态一致。实板 A/B：置 bit7 后 20 s UDP 从 ~50.8/0% 丢包降到 ~38.2/8.3% 丢包、TCP receiver 从 ~47.7 降到 ~32.8 Mbps；保持清零。
- 当前 2.4 GHz 环境（其它 AP 干扰）实测 HT40 MCS7 40MHz SGI：板端 TX UDP ~50–58 Mbps（0–0.4% 丢包）、TCP receiver ~44–48 Mbps；同期 host→board UDP ~59 Mbps、TCP receiver ~53 Mbps，环境吞吐上限整体低于此前约 73/63 Mbps 的干净环境。
