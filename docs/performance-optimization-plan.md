# RTL8189FTV mac80211 速率优化计划与对照测试记录

> 日期：2026-12-23  
> 当前驱动：`466d730`（含固件 RA C2H 0x0C 显示修正与 C2H TX report 回退匹配）  
> 测试平台：Orange Pi Zero Plus（全志 H5 + RTL8189FTV SDIO）+ 主机 `wlp0s20f3`，OpenWrt 25.12.7，内核 6.12.122，mac80211 backports 6.18.67
>
> **2026-12-23 决策更新**：P0-1 从方案 1（固件 RA）切换为方案 2（mac80211 `minstrel_ht` 软件速率控制 + 真实 TX status）。正式实施计划见 [software-rate-control-plan.md](./software-rate-control-plan.md)；本文保留前期对照测试与探索记录，步骤 1~5 中的固件 RA 路线已被正式计划替代。方案 2 最终实现与实测数据见该计划文档第 8 节。

## 1. 对照测试方法与结果

测试条件：

- 主机无线关闭省电（`Power save: off`），板端 AP 与主机距离很近，信号约 `-33 ~ -39 dBm`
- 每组配置跑 2 次 5 秒 TCP `iperf3`，每次测试前重启 `iperf3 -s`
- 测试后恢复原配置：channel 6 / HT40
- 测试期间主机关联正常，无 WARN/oops

测量结果（接收端 TCP Mbps）：

| 配置 | 方向 | 两次结果 | 平均 | 备注 |
|---|---|---:|---:|---|
| ch6 HT40 | host→board | 28.5 / 12.5 | 20.5 | 板端 RX 约 MCS6 40MHz |
| ch6 HT40 | board→host | 2.3 / 7.5 | 4.9 | 传输中板端 TX 掉到 MCS0~MCS2 |
| ch6 HT20 | host→board | 29.0 / 17.7 | 23.4 | 当前最佳 |
| ch6 HT20 | board→host | 5.5 / 10.5 | 8.0 | 当前最佳，但仍远低于应有水平 |
| ch1 HT20 | host→board | 24.8 / 11.1 | 17.9 | |
| ch1 HT20 | board→host | 5.0 / 2.5 | 3.8 | |
| ch11 HT20 | host→board | 20.5 / 13.1 | 16.8 | |
| ch11 HT20 | board→host | 6.9 / 4.4 | 5.7 | |
| ch13 HT20 | host→board | 7.2 / 5.0 | 6.1 | 当前环境不建议使用 |
| ch13 HT20 | board→host | 7.3 / 6.5 | 6.9 | 当前环境不建议使用 |

其他观察：

- **主要瓶颈是 board→host（板端 TX）方向**：主机信号很好，host→board 可到 20~30 Mbps，但 board→host 只有 4~8 Mbps。
- 传输期间主机侧实际收到的 AP 速率经常落到 MCS0/MCS1；板端 C2H RA report 也显示固件 RA 在流量期间降到 MCS0~MCS3。
- 板端 TX stop 统计显示 A-MPDU 比例很高（`ampdu=38134 / 38831`），但 `tx_credit_waits=169788`，TX 页/OQT 等待次数很高；dmesg 仍有周期性 `beacon valid timeout`。
- 因此不能用“HT40 干扰”单独解释；换 HT20 只能小幅改善，达不到应有的 25~40 Mbps 水平。

## 2. 优化目标与验收标准

目标：先恢复 board→host 的应有吞吐，再保证 host→board 稳定。

验收标准（近似，受 2.4GHz 环境影响）：

- HT20 channel 6 或 HT40 channel 6 下，board→host 持续 TCP 达到 **20~30 Mbps 或以上**
- host→board 达到 **25~35 Mbps 或以上**
- 传输期间主机侧观察到的 AP TX 速率不长期掉在 MCS0/MCS1（强信号下应能稳定在 MCS4~MCS7 或至少快速恢复）
- `dmesg` 无 WARN/oops、无持续 `beacon valid timeout` 洪泛
- 每次改动编译 `W=1` 无新增 warning，并完成实板验证

## 3. 优化步骤（按优先级）

### 步骤 1：固定高速率 A/B 实验，区分固件 RA 与 RF/TX 路径

目的：确认 board→host 低速是“固件 RA 选速/反馈问题”还是“板端 TX 射频/描述符/调度问题”。

做法：

1. 临时加入调试模块参数（例如 `force_tx_rate`），在数据描述符中设置 `USE_DRIVER_RATE`、固定 MCS7 / 40MHz / SGI，绕过固件 RA。
2. 保持 HT40 channel 6，跑 board→host `iperf3`，同时观察主机侧 `iw station dump` 的 `rx bitrate` 和 TCP 重传。
3. 判断：
   - 固定 MCS7 能到 25~40 Mbps 且主机侧稳定 MCS7 → RF/TX 数据通路基本正常，后续重点修固件 RA 配置/反馈；
   - 固定 MCS7 仍只有 5~10 Mbps 或主机侧误码/重传严重 → 重点查板端 TX 校准/IQK/功率、SDIO TX 调度和 A-MPDU。

### 步骤 2：补充 C2H RA report 诊断

目的：确认固件 RA 为什么把速率降低。

做法：

- 在 `rtl8189ftv_tx_ra_report()` 的调试日志中增加 `payload[3]`（状态/原因）、`payload[5]`（PER/retry ratio）、`payload[6]`（带宽）和 macid。
- 在流量期间收集 RA report 变化，判断是否因为固件认为 PER 过高、还是 rate mask/rate_id/H2C 0x40 配置问题。

### 步骤 3：TX work 页/OQT 等待与 Beacon 超时优化

- 统计 `tx_credit_waits`、`tx_credit_retries`、批次数和每批等待时间，定位是否大量 50~100us 等待造成 TX 吞吐受限。
- 检查 `tx_free_pg`/`tx_oqt_free` 刷新和扣减逻辑、批次大小、`TX_STOP_THRESHOLD`/`TX_WAKE_THRESHOLD`、Beacon 插入顺序。
- 检查 `beacon valid timeout` 的根因（Beacon 写入后的 `BCN_VALID` 轮询、队列阻塞或页回收）。

### 步骤 4：A-MPDU 配置对照

- 在固定速率和固件 RA 两种模式下，对比打开/限制/关闭 A-MPDU 的 board→host 吞吐与主机侧速率。
- 检查 BA 会话状态、`AMPDU_MAX_LENGTH`、`AMPDU_MIN_SPACE`、density 和聚合批处理是否匹配。

### 步骤 5：回归与部署配置

- 在最优代码上重复 ch6 HT40 与 ch6 HT20 对照，记录 3 次以上吞吐、主机侧 MCS、`dmesg` 和 TX/RX 统计。
- 根据结果确定默认推荐配置；所有临时调试参数在完成后移除或仅保留在 debug 开关下。

## 4. 执行记录（待填充）

- [ ] 步骤 1 固定高速率 A/B 实验
- [ ] 步骤 2 RA report 诊断
- [ ] 步骤 3 TX work 页/OQT/Beacon 优化
- [ ] 步骤 4 A-MPDU 对照
- [ ] 步骤 5 最终回归与部署建议
