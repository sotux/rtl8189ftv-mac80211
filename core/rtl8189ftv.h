/* SPDX-License-Identifier: GPL-2.0 */
#ifndef _RTL8189FTV_H
#define _RTL8189FTV_H

#include <linux/bitmap.h>
#include <linux/bits.h>
#include <linux/device.h>
#include <linux/if_ether.h>
#include <linux/mmc/sdio_func.h>
#include <linux/mutex.h>
#include <linux/spinlock.h>
#include <linux/skbuff.h>
#include <linux/types.h>
#include <linux/workqueue.h>

#define RTL8189FTV_DRV_NAME		"rtl8189ftv"

#define RTL8189FTV_SDIO_VENDOR_ID	0x024c
#define RTL8189FTV_SDIO_DEVICE_ID	0xf179

#define RTL8189FTV_REG_SYS_ISO_CTRL		0x0000
#define RTL8189FTV_REG_SYS_FUNC_EN		0x0002
#define RTL8189FTV_REG_SYS_CLKR			0x0008
#define RTL8189FTV_REG_AFE_XTAL_CTRL		0x0024
#define RTL8189FTV_REG_EFUSE_CTRL		0x0030
#define RTL8189FTV_REG_EFUSE_TEST		0x0034
#define RTL8189FTV_REG_EFUSE_ACCESS		0x00cf
#define RTL8189FTV_REG_RSV_CTRL			0x001c
#define RTL8189FTV_REG_MCUFWDL			0x0080
#define RTL8189FTV_REG_PWR_STATE		0x00a0
#define RTL8189FTV_REG_PWR_CTRL			0x00a3
#define RTL8189FTV_REG_SYS_CFG			0x00f0
#define RTL8189FTV_REG_CR			0x0100
#define RTL8189FTV_REG_HMETFR			0x01cc

#define RTL8189FTV_SYS_FUNC_EN_CPU		BIT(2)
#define RTL8189FTV_SYS_FUNC_ELDR		BIT(12)
#define RTL8189FTV_SYS_CLKR_LOADER_EN		BIT(5)
#define RTL8189FTV_SYS_CLKR_ANA8M		BIT(1)
#define RTL8189FTV_EFUSE_ACCESS_UNLOCK		0x69
#define RTL8189FTV_RSV_CTRL_IO_EN		BIT(0)

#define RTL8189FTV_MCUFWDL_EN			BIT(0)
#define RTL8189FTV_MCUFWDL_RDY			BIT(1)
#define RTL8189FTV_MCUFWDL_CHKSUM_RPT		BIT(2)
#define RTL8189FTV_MCUFWDL_WINTINI_RDY		BIT(6)
#define RTL8189FTV_MCUFWDL_RAM_DL_SEL		BIT(7)
#define RTL8189FTV_MCUFWDL_PAGE_MASK		GENMASK(2, 0)
#define RTL8189FTV_MCUFWDL_RESET_CPU		BIT(3)

#define RTL8189FTV_CR_INIT_MASK			(BIT(0) | BIT(1) | BIT(2) | \
						 BIT(3) | BIT(4) | BIT(5) | \
						 BIT(9) | BIT(10))

#define RTL8189FTV_CHIP_VER_RTL_MASK		GENMASK(15, 12)
#define RTL8189FTV_CHIP_VER_RTL_SHIFT		12
#define RTL8189FTV_EXT_VENDOR_ID		(BIT(19) | BIT(18))
#define RTL8189FTV_EXT_VENDOR_ID_SHIFT		18
#define RTL8189FTV_RTL_ID			BIT(23)

#define RTL8189FTV_FW_SIZE			0x8000
#define RTL8189FTV_FW_START_ADDRESS		0x1000
#define RTL8189FTV_FW_PAGE_SIZE			4096
#define RTL8189FTV_FW_NAME			"rtlwifi/rtl8189ftv_fw.bin"
#define RTL8189FTV_FW_FALLBACK_NAME		"rtlwifi/rtl8188fufw.bin"
#define RTL8189FTV_RX_DMA_SIZE		0x4000
#define RTL8189FTV_EFUSE_MAP_LEN		512
#define RTL8189FTV_EFUSE_MAC_ADDR_OFFSET	0x11a
#define RTL8189FTV_EFUSE_TX_POWER_OFFSET	0x10
#define RTL8189FTV_EFUSE_CHANNEL_PLAN_OFFSET	0xb8
#define RTL8189FTV_EFUSE_XTAL_K_OFFSET		0xb9

struct ieee80211_hw;
struct ieee80211_vif;

#define RTL8189FTV_DEBUG_RX		BIT(0)
#define RTL8189FTV_DEBUG_IRQ		BIT(1)
#define RTL8189FTV_DEBUG_TX		BIT(2)
#define RTL8189FTV_DEBUG_TXREPORT	BIT(3)
#define RTL8189FTV_DEBUG_SURVEY		BIT(4)
#define RTL8189FTV_CAM_ENTRIES		16
#define RTL8189FTV_STA_SLOTS		16
#define RTL8189FTV_SURVEY_CHANNELS	15
#define RTL8189FTV_TX_REPORT_SLOTS	256
#define RTL8189FTV_TX_REPORT_TIMEOUT_MS	200

extern unsigned int rtl8189ftv_debug;

struct rtl8189ftv_sta {
	u8 macid;
	u8 rate_id;
	unsigned long tid_tx_operational;
	bool non_ht_counted;
};

struct rtl8189ftv_survey_entry {
	u64 time_ns;
	u64 busy_ns;
	s8 noise;
	bool busy_valid;
	bool noise_valid;
};

struct rtl8189ftv_tx_report_slot {
	struct sk_buff *skb;
	u16 id;
	u16 ampdu_len;
	unsigned long deadline;
	bool req_status;
};

struct rtl8189ftv_dev {
	struct sdio_func *func;
	struct device *dev;
	struct ieee80211_hw *hw;
	u32 sys_cfg;
	u8 chip_cut;
	u8 chip_vendor;
	bool mac_power_on;
	bool iqk_done;
	bool hw_registered;
	bool irq_claimed;
	bool rx_enabled;
	u32 rcr;
	u32 rx_fifo_seq;
	u8 *rx_buf;
	struct workqueue_struct *wq;
	struct work_struct rx_work;
	unsigned long rx_packets;
	unsigned long rx_c2h;
	unsigned long rx_dropped;
	unsigned long rx_crc_err;
	unsigned long rx_icv_err;
	unsigned long rx_invalid;
	unsigned long rx_bad_len;
	unsigned long rx_bad_rate;
	unsigned long rx_errors;
	struct sk_buff_head tx_pending;
	struct delayed_work tx_work;
	struct delayed_work beacon_work;
	struct mutex h2c_mutex;
	u8 *tx_buf;
	size_t tx_buf_len;
	bool tx_enabled;
	unsigned long tx_flags;
	u32 tx_free_pg[3];
	u32 tx_pub_pg;
	u8 tx_oqt_free;
	u8 h2c_next_mbox;
	struct ieee80211_vif *vif;
	bool ht_associated;
	u16 macid_map;
	u8 rate_id;
	DECLARE_BITMAP(cam_map, RTL8189FTV_CAM_ENTRIES);
	struct mutex cam_mutex;
	u8 bmc_key_idx;
	u8 bssid[ETH_ALEN];
	u16 sta_addr_valid;
	u8 non_ht_sta_count;
	u8 sta_addr[RTL8189FTV_STA_SLOTS][ETH_ALEN];
	u8 slot_time;
	u8 edca_aifsn[4];
	u32 rts_threshold;
	unsigned long tx_packets;
	unsigned long tx_batches;
	unsigned long tx_ampdu_frames;
	unsigned long tx_credit_waits;
	unsigned long tx_credit_retries;
	unsigned long tx_bytes;
	unsigned long tx_dropped;
	unsigned long tx_errors;
	atomic_t tx_report_seq;
	u64 tx_sample_ns;
	struct rtl8189ftv_tx_report_slot tx_report_slots[RTL8189FTV_TX_REPORT_SLOTS];
	spinlock_t tx_report_lock; /* protects tx_report_slots */
	struct delayed_work tx_report_work;
	unsigned long tx_report_frames;
	unsigned long tx_report_events;
	unsigned long tx_report_failures;
	unsigned long tx_report_timeouts;
	unsigned long tx_report_unmatched;
	unsigned long tx_report_no_slot;
	u8 mac_addr[ETH_ALEN];
	u8 efuse_map[RTL8189FTV_EFUSE_MAP_LEN];
	u8 cck_tx_power_index[6];
	u8 ht40_1s_tx_power_index[5];
	s8 ofdm_tx_power_diff;
	s8 ht20_tx_power_diff;
	u8 crystal_cap;
	u8 channel_plan;
	u8 current_channel;
	struct rtl8189ftv_survey_entry survey[RTL8189FTV_SURVEY_CHANNELS];
	u64 survey_channel_start_ns;
	u8 survey_channel;
	u8 survey_clm_channel;
	u16 survey_clm_period;
	bool survey_clm_active;
	bool survey_enabled;
};

#endif /* _RTL8189FTV_H */
