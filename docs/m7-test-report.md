# M7 稳定性、性能与清理测试报告

测试时间：2026-12-22
目标板：Orange Pi Zero Plus（Allwinner H5），OpenWrt 25.12.7 / Linux `6.12.122`
主机：通过有线网口 `enp176s0` 连接开发板 LAN `192.168.1.1`（SSH 可达）
无线测试网卡：主机内置 `wlp0s20f3` 与外置 USB `wlxa047d762edf1`（mt7601u）；测试结束后外置 USB 已恢复连接 `CHULAI-2.4G`，内置网卡恢复为未连接状态。

驱动构建：`make clean && make -j4` 交叉编译成功，无编译 warning/error；M7 代码差异通过内核 `scripts/checkpatch.pl`（0 errors / 0 warnings）。

## 1. 反复加载/卸载

- 连续执行 15 次 `insmod /tmp/rtl8189ftv.ko` + `rmmod rtl8189ftv`，15/15 成功；随后再执行 5 次带 1 秒间隔的循环，5/5 成功。
- 每次卸载后 `lsmod` 均无 `rtl8189ftv`；无残留接口，SDIO IRQ 在卸载后无新增中断线。
- `dmesg` 无 `WARNING:`、`BUG:`、`Oops`、`Call trace`、`use-after-free` 或 `refcount` 告警。
- 内存统计：连续 15 次后 `MemFree=239424 kB`、`MemAvailable=293328 kB`；随后 5 次循环期间 `MemFree` 稳定在 243716–245900 kB，`Slab` 33696→33732 kB；kmalloc 4k/2k/1k/512 与 skbuff 系列缓存的 `objects_partial` 在循环前后完全一致。
- SDIO MMC 中断计数随每次固件下载/初始化正常增长，卸载后不保留额外 IRQ 注册。

## 2. 连续扫描

- 断开 STA 后创建 managed 接口，连续执行 15 次完整 `iw dev wlan0 scan`。
- 结果：15/15 成功，扫描到的 BSS 数从 26 增长并在后续稳定为 43；无扫描错误。
- 扫描期间内存稳定（`MemFree=257204 kB`、`Slab=34488 kB`），`dmesg` 无 WARN/BUG/oops。

## 3. STA 连接与重连

- 主机内置 `wlp0s20f3` 创建 WPA2-CCMP AP（SSID `rtl8189-hostap-m7`，信道 13，HT20）；开发板作为 STA 关联。
- 60 秒 TCP 压测（`iperf3`）：
  - 主机→板卡：接收端 7.09 Mbps，发送端 7.29 Mbps，发送端重传 31 次。
  - 板卡→主机：接收端 6.56 Mbps，发送端 6.61 Mbps，发送端重传 201 次。
  - 两次压测期间连接保持 `authorized`，无 WARN/BUG/oops，内存稳定。
- 断开/重连循环（每次重启 `wpa_supplicant` 并 ping 对端）：
  - 3 秒间隔的 10 次快速循环：9 次成功，第 10 次出现一次认证/关联响应超时（`authentication/association timed out`，随后立即重试成功）。
  - 4 秒间隔的 5 次慢速循环：5/5 成功，ping 0% 丢包。
  - 驱动侧未产生 WARN/BUG/oops；快速重连失败表现为空口/对端 AP 时序窗口内的重试超时，而非驱动卡死或资源泄漏。

## 4. AP 模式多客户端与长稳压测

- 开发板以 WPA2-CCMP AP 启动（SSID `rtl8189-m7`，信道 13，HT20，`wpa_group_rekey=30`），两个主机无线网卡同时作为客户端关联，分别使用独立子网地址 `192.168.51.2`（`wlp0s20f3`）与 `192.168.52.2`（`wlxa047d762edf1`）；板端 AP 地址为 `192.168.51.1` / `192.168.52.1`。
- 两客户端均 `authorized: yes`、`associated: yes`，双向 ping 通过；GTK rekey 两客户端均保持正常。
- 并发 `iperf3` TCP：
  - 主机→板卡 20 秒：客户端 1 接收 1.64 Mbps，客户端 2 接收 3.18 Mbps。
  - 主机→板卡 60 秒长稳：客户端 1 接收 1.81 Mbps，客户端 2 接收 3.68 Mbps；两客户端始终在线。
  - 板卡→主机 20 秒：客户端 1 接收 3.93 Mbps，客户端 2 接收 3.51 Mbps。
- 长稳前后内存：`MemFree` 261224→261564 kB，`MemAvailable` 315292→315632 kB，`Slab` 34340→34356 kB，无增长趋势；`dmesg` 无 WARN/BUG/oops。
- 观察到的问题与边界：
  - 主机外置 USB `mt7601u` 客户端在 TCP 压测中重传明显偏高（60 秒约 3552 次发送端重传），内置 `wlp0s20f3` 客户端重传较低；并发总吞吐受 2.4 GHz 共享空口、两网卡同机干扰和外置 USB 驱动影响。
  - 高频数据突发下日志出现少量 `RX error/overflow HISR=0x40000021`（60 秒长稳期间 2 次），伴随 station `rx drop misc` 增长；未导致卡死、断连或内核异常。后续优化方向为 RX 聚合/NAPI 或更高优先级 RX 处理。
  - 当前信道 13 存在较强同频网络干扰；M5 在更好无线环境下单流曾测得 10–12 Mbps，本次 M7 受环境影响单流约 7 Mbps、双客户端共享约 5–7 Mbps。

## 5. 最终构建验证

- 使用最终提交代码重新 `make clean && make`，无编译 warning/error；上传并加载最终 `.ko` 后：
  - STA WPA2 关联成功、ping 0% 丢包；主机 AP `station dump` 显示 RSSI（已启用 `SIGNAL_DBM`）。
  - AP WPA2 启动成功，主机内置网卡客户端关联、`authorized: yes`、ping 0% 丢包，AP 侧 station dump 显示信号强度。
- 测试结束清理：板端 `rmmod` 卸载成功，`/etc/config/wireless` 恢复原始配置（`radio0` 无 `disabled`，`default_radio0.disabled=1`），m7 防火墙临时规则通过 `/etc/init.d/firewall reload` 清除，`/tmp` 测试文件清理；主机删除测试 NetworkManager profile，外置 USB 已恢复连接 `CHULAI-2.4G`（可用网络），内置网卡恢复为未连接状态，原 `autoconnect` 设置恢复。

## 6. M7 清理改动

- `rtl8189ftv_ops.c`：注册 `ieee80211_hw_set(hw, SIGNAL_DBM)`，使 RX 上报的 dBm 信号值正确传递给 mac80211/station dump。
- `rtl8189ftv_tx.c`：
  - `rtl8189ftv_tx_set_interface()` 仅在寄存器初始化成功后提交 `rtl->vif` 及关联状态，避免失败路径留下悬空状态。
  - Beacon work 使用 `RTL8189FTV_BCN_VALID` / `RTL8189FTV_SW_BCN_SEL` 语义常量代替裸 `BIT()` 偏移。

## 7. 后续优化评估

| 方向 | 状态 / 结论 |
| --- | --- |
| AMPDU/AMSDU | **已实现（M8）**：启用 mac80211 AMPDU/AMSDU，完成 TX 聚合描述符、按 station/TID 的 BA 会话、RX BAR 过滤与非线性 skb A-MSDU 发送；STA/AP 实测 BA 会话 active、吞吐提升，详见 [m8-test-report.md](./m8-test-report.md) |
| 硬件 TX report | **已实现（M8）**：初始化 TX report 寄存器并解析 C2H `CCX_TX_RPT`，对未聚合的 `REQ_TX_STATUS` 单播帧按报告 ID 延迟完成并回传真实 ACK/失败；聚合帧以 `TX_STAT_AMPDU` 完成；实测管理/状态帧报告全部匹配、无超时，详见 [m8-test-report.md](./m8-test-report.md) |
| 省电模式 | 未启用；mac80211 AP 通过 `.set_tim` 更新 TIM，但客户端主机开启 Wi-Fi 省电时广播/ARP 首个包可能延迟数十至数百毫秒；后续评估完整 PS 缓冲与 NULL 帧处理 |
| 多客户端 | 已验证 2 客户端关联、并发流量、GTK rekey 与 60 秒长稳；驱动 MACID/CAM 支持最多 15 个客户端；更多客户端与长稳留待后续按需压测 |
| LED / 电源管理 | 未实现；板级无独立 WiFi reset/power GPIO，后续可评估 LED 触发与 suspend/resume |
