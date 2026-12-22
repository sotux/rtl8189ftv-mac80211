# RTL8189FTV 固件对比测试报告

测试时间：2026-12-22
开发板：Orange Pi Zero Plus（RTL8189FS/RTL8188F SDIO），OpenWrt 25.12.7 / Linux `6.12.122`
驱动：`rtl8189ftv-mac80211`（提交 `5055bb7`）
测试主机：内置 `wlp0s20f3`（iwlwifi，2.4 GHz 信道 13、HT20、WPA2-CCMP）；外置 `wlxa047d762edf1` 保持连接 `CHULAI-2.4G` 作为主机联网通道。

## 1. 对比固件

| 固件 | 来源 | 文件 / payload | 头版本 / 日期 | 下载 / 启动 |
| --- | --- | --- | --- | --- |
| OpenWrt 上游 `linux-firmware` | `linux-firmware-20261019/rtlwifi/rtl8188fufw.bin` | 21020 / 20988 字节，MD5 `62e540665cf25e682864c1ef67b893ba`，SHA256 `e6189d6d...e1f` | `ver=0x0004 subver=0`（header 4.0），08/22 17:36 | 100–120 ms，`MCUFWDL=0x070505c6` |
| Realtek 厂商源码数组 | `rtl8189ES_linux/hal/rtl8188f/hal8188f_fw.c` 的 `array_mp_8188f_fw_nic` | 20306 / 20274 字节，MD5 `246ccc8625863aaca5a0e404d10b4d32`，SHA256 `cc17cb81...e662` | `ver=0x000e subver=0`，06/07 17:18 | 100–110 ms，`MCUFWDL=0x070405c6` |
| 开源 `open-rtl8188-fw` 1.0.0 Station 5.1 | <https://github.com/matu6968/open-rtl8188-fw> 提交 `0b49aa9`，SDCC 4.5.0 从源码构建，`make check-hashes` 与发布 golden hash 一致 | 23270 / 23238 字节 | `ver=0x0005 subver=0x0001`（header 5.1），00/00 | 120 ms，`MCUFWDL=0x070505c6` |

说明：开源固件项目为 GPLv2，README 中 Station 5.1 镜像供 Linux `rtl8xxxu`（以及具备相同固件下载/启动流程的驱动）使用；5.2/5.3 的省电与 Wake-on-WLAN 镜像需配合打过补丁的 Realtek 厂商驱动。本次使用 5.1 Station 镜像。

## 2. 功能验证

每个固件均通过替换 `/lib/firmware/rtlwifi/rtl8188fufw.bin` 后重新 `rmmod`/`insmod` 验证：

- 固件头识别、校验、下载、MCU `WINTINI_RDY` 均成功，无 `firmware download failed` / 超时。
- 2.4 GHz 扫描成功（单次扫描分别发现 24 / 29 / 31 个 BSS；数量随扫描时机变化，仅作功能确认）。
- STA 模式：与主机内置 WPA2-CCMP AP 关联成功，`ping` 0% 丢包，硬件加密工作。
- AP 模式：`hostapd` 启动 WPA2-CCMP AP（`fwtest-ap`，信道 13、HT20），主机客户端关联并 `authorized: yes`，`ping` 0% 丢包。
- 三种固件多次重新加载、STA/AP 切换及测试期间 `dmesg` 均无 WARN/BUG/oops。

## 3. 吞吐对比（iperf3，TCP/UDP，接收端 Mbps）

### STA 模式（主机内置网卡作 AP，板卡作 STA）

| 指标 | OpenWrt 上游 | Realtek 厂商 | open-rtl8188-fw 5.1 |
| --- | --- | --- | --- |
| TCP 主机→板卡（两轮 / 平均） | 8.79 / 7.92（8.36） | 8.78 / 7.69（8.24） | 8.38 / 8.33（8.36） |
| TCP 板卡→主机（两轮 / 平均） | 8.86 / 7.89（8.38） | 7.91 / 8.95（8.43） | 7.60 / 8.29（7.95） |
| UDP 主机→板卡（5 s） | 10.8 | 9.02 | 8.67 |
| UDP 板卡→主机（5 s） | 10.9 | 10.7 | 9.16 |

### AP 模式（板卡 `hostapd` AP，主机内置网卡作客户端）

| 指标 | OpenWrt 上游 | Realtek 厂商 | open-rtl8188-fw 5.1 |
| --- | --- | --- | --- |
| TCP 主机→板卡（两轮 / 平均） | 1.84 / 2.86（2.35） | 1.76 / 2.26（2.01） | 2.60 / 2.06（2.33） |
| TCP 板卡→主机（两轮 / 平均） | 2.51 / 5.65（4.08） | 4.70 / 4.61（4.66） | 3.43 / 5.44（4.44） |
| UDP 主机→板卡（5 s） | 1.80 | 1.29 | 3.00 |
| UDP 板卡→主机（5 s） | 9.81 | 10.5 | 11.2 |

测试说明：

- 2.4 GHz 信道 13 环境干扰明显，单次吞吐波动约 ±1 Mbps；AP 模式主机→板卡吞吐受主机 iwlwifi 客户端行为与驱动未启用 AMPDU/AMSDU 限制，三种固件都约为 1–3 Mbps，差异不足以归因于固件。
- STA 模式三种固件 TCP 平均约 8 Mbps；UDP 单次结果上游略高，但属于同环境单次采样，整体差异在无线噪声范围内。
- 开源固件 5.1 在本板 Orange Pi Zero Plus（RTL8189FS SDIO）上同时通过 STA 与 AP（WPA2-CCMP）验证；其项目公开的 SDIO 硬件认证主要针对 Dreame R9542 的 Station + 厂商驱动，本次额外确认了与 `rtl8189ftv-mac80211` 的兼容性。

## 4. 结论与建议

- **性能/功能**：三者均稳定可用，吞吐差异不显著；OpenWrt 上游在 STA TCP/UDP 上略优或持平，Realtek 厂商固件未体现优势。
- **默认选择**：继续使用 OpenWrt 上游 `linux-firmware` 的 `rtl8188fufw.bin`（v4.0）最稳妥：体积最小、OpenWrt 自带、已通过 M0–M7 全部功能与稳定性测试，且不再维护额外固件构建链。
- **开源替代**：如果项目目标是使用完全开源固件或后续调试/定制 8051 固件，`open-rtl8188-fw` 5.1 是可用的开源方案（GPLv2、SDCC 可复现构建、本驱动 STA/AP 均可），但当前吞吐未超过上游，且省电/WoWLAN 需要其 5.2/5.3 镜像与补丁版厂商驱动。
- **厂商固件**：与上游同属 Realtek 闭源镜像，性能没有明显提升；不建议仅因性能切换到该镜像。

测试结束后已恢复板端 OpenWrt 上游固件（MD5 `62e540665cf25e682864c1ef67b893ba`），卸载驱动并恢复无线配置/防火墙；主机测试 profile 已删除，外置 USB 恢复连接 `CHULAI-2.4G`，内置网卡恢复未连接状态。
