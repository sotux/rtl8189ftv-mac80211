// SPDX-License-Identifier: GPL-2.0
#include <linux/delay.h>
#include <linux/etherdevice.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/skbuff.h>
#include <net/mac80211.h>

#include "rtl8189ftv.h"
#include "rtl8189ftv_sdio.h"
#include "rtl8189ftv_tx.h"

#define RTL8189FTV_TX_DESC_SIZE		40
#define RTL8189FTV_TX_PAGE_SIZE		128
#define RTL8189FTV_TX_BUF_SIZE		20480
#define RTL8189FTV_TX_AGG_MAX_LEN	15360
#define RTL8189FTV_TX_MAX_AGG		16
#define RTL8189FTV_TX_STOP_THRESHOLD	64
#define RTL8189FTV_TX_WAKE_THRESHOLD	32
#define RTL8189FTV_TX_WAIT_RETRIES	2000
#define RTL8189FTV_TX_QUEUES_STOPPED	0
#define RTL8189FTV_TX_REPORT_SAMPLE_MS		25


#define RTL8189FTV_SDIO_TX_HIQ_DEVICE_ID	4
#define RTL8189FTV_SDIO_TX_MIQ_DEVICE_ID	5
#define RTL8189FTV_SDIO_TX_LOQ_DEVICE_ID	6

#define RTL8189FTV_SDIO_REG_FREE_TXPG		0x20
#define RTL8189FTV_SDIO_REG_AC_OQT_FREEPG	0x2a

#define RTL8189FTV_REG_HMTFR			0x01cc
#define RTL8189FTV_REG_HMBOX_0			0x01d0
#define RTL8189FTV_REG_HMBOX_EXT0		0x01f0
#define RTL8189FTV_REG_MSR			0x0102
#define RTL8189FTV_REG_FWHW_TXQ_CTRL		0x0420
#define RTL8189FTV_REG_WMAC_TRXPTCL_CTL		0x0668
#define RTL8189FTV_REG_RD_CTRL			0x0524
#define RTL8189FTV_REG_RXTSF_OFFSET_CCK		0x055e
#define RTL8189FTV_REG_RXTSF_OFFSET_OFDM		0x055f
#define RTL8189FTV_REG_RESPONSE_RATE_SET	0x0440
#define RTL8189FTV_REG_INIRTS_RATE_SEL		0x0480
#define RTL8189FTV_REG_EDCA_VO_PARAM		0x0500
#define RTL8189FTV_REG_EDCA_VI_PARAM		0x0504
#define RTL8189FTV_REG_EDCA_BE_PARAM		0x0508
#define RTL8189FTV_REG_EDCA_BK_PARAM		0x050c
#define RTL8189FTV_REG_SLOT			0x051b
#define RTL8189FTV_REG_TBTT_PROHIBIT		0x0540
#define RTL8189FTV_REG_ACM_HW_CTRL		0x05c0
#define RTL8189FTV_REG_MACID			0x0610
#define RTL8189FTV_REG_BSSID			0x0618
#define RTL8189FTV_REG_BCN_PSR_RPT		0x06a8
#define RTL8189FTV_REG_BEACON_CTRL		0x0550
#define RTL8189FTV_REG_BCN_INTERVAL		0x0554
#define RTL8189FTV_REG_ATIMWND			0x055a
#define RTL8189FTV_REG_TSFTR_SYN_OFFSET		0x0518
#define RTL8189FTV_REG_DUAL_TSF_RST		0x0553
#define RTL8189FTV_REG_CCK_CHECK		0x0454
#define RTL8189FTV_REG_DWBCN1_CTRL		0x0228
#define RTL8189FTV_REG_TDECTRL			0x0208
#define RTL8189FTV_REG_AMPDU_MAX_LENGTH		0x0458
#define RTL8189FTV_REG_AMPDU_MIN_SPACE		0x045c

#define RTL8189FTV_QUEUE_BE			0x0
#define RTL8189FTV_QUEUE_BK			0x2
#define RTL8189FTV_QUEUE_VI			0x5
#define RTL8189FTV_QUEUE_VO			0x7
#define RTL8189FTV_QUEUE_BEACON		0x10
#define RTL8189FTV_QUEUE_MGNT			0x12

#define RTL8189FTV_H2C_MEDIA_STATUS_RPT		0x01
#define RTL8189FTV_H2C_MACID_CFG		0x40
#define RTL8189FTV_H2C_MACID_CFG_DISPT		BIT(6)
#define RTL8189FTV_H2C_MACID_CFG_DISRA		BIT(7)
#define RTL8189FTV_H2C_ROLE_STA			1
#define RTL8189FTV_H2C_ROLE_AP			2

#define RTL8189FTV_TX_DESC_FLAG_BMC		BIT(0)
#define RTL8189FTV_TX_DESC_FLAG_LAST_SEG	BIT(2)
#define RTL8189FTV_TX_DESC_FLAG_FIRST_SEG	BIT(3)

#define RTL8189FTV_TX_DESC_AGG_ENABLE		BIT(12)
#define RTL8189FTV_TX_DESC_AGG_BREAK		BIT(16)
#define RTL8189FTV_TX_DESC_AMPDU_DENSITY_SHIFT	20
#define RTL8189FTV_TX_DESC_MAX_AGG_NUM_SHIFT	17
#define RTL8189FTV_TX_DESC_MAX_AGG_NUM		0x1f

#define RTL8189FTV_TX_DESC_USE_DRIVER_RATE	BIT(8)
#define RTL8189FTV_TX_DESC_CTS_SELF_ENABLE	BIT(11)
#define RTL8189FTV_TX_DESC_RTS_CTS_ENABLE	BIT(12)
#define RTL8189FTV_TX_DESC_HW_RTS_ENABLE	BIT(13)

#define RTL8189FTV_TX_DESC_RATE_FB_LIMIT_MASK	GENMASK(12, 8)
#define RTL8189FTV_TX_DESC_RETRY_LIMIT_ENABLE	BIT(17)
#define RTL8189FTV_TX_DESC_RETRY_LIMIT_SHIFT	18
#define RTL8189FTV_TX_DESC_RTS_RATE_SHIFT	24
#define RTL8189FTV_TX_DESC_RTS_RATE_FB_MASK	GENMASK(16, 13)
#define RTL8189FTV_TX_DESC_RTS_SC_SHIFT		13
#define RTL8189FTV_TX_DESC_DATA_SHORT		BIT(4)
#define RTL8189FTV_TX_DESC_HW_SEQ_ENABLE	BIT(15)
#define RTL8189FTV_TX_DESC_EN_DESC_ID		BIT(21)
#define RTL8189FTV_TX_DESC_SEC_TYPE_SHIFT	22
#define RTL8189FTV_TX_DESC_SEC_TYPE_RC4		1
#define RTL8189FTV_TX_DESC_SEC_TYPE_AES		3
#define RTL8189FTV_TX_DESC_SEQ_SHIFT		12
#define RTL8189FTV_TX_DESC_SPE_RPT		BIT(19)
#define RTL8189FTV_TX_DESC_RATE_ID_SHIFT	16
#define RTL8189FTV_TX_DESC_RATE_ID_MASK		GENMASK(20, 16)
#define RTL8189FTV_C2H_CCX_TX_RPT		0x03

#define RTL8189FTV_TX_RATE_1M			0
#define RTL8189FTV_TX_RATE_24M			8
#define RTL8189FTV_TX_RATE_MCS0			12
#define RTL8189FTV_TX_RATE_MCS7			19

#define RTL8189FTV_RESPONSE_RATE_BITMAP_ALL	0x000fffff
#define RTL8189FTV_ACK_SHORT_PREAMBLE		BIT(1)

#define RTL8189FTV_BCN_CTRL_MBSSID		BIT(1)
#define RTL8189FTV_BCN_CTRL_TX_RPT		BIT(2)
#define RTL8189FTV_BCN_CTRL_ENABLE		BIT(3)
#define RTL8189FTV_BCN_CTRL_DIS_TSF_UPDATE	BIT(4)
#define RTL8189FTV_CCK_CHECK_BCN_PORT_SEL	BIT(5)
#define RTL8189FTV_BCN_VALID			BIT(16)
#define RTL8189FTV_SW_BCN_SEL			BIT(20)

#define RTL8189FTV_MSR_LINKTYPE_MASK		0x3
#define RTL8189FTV_MSR_LINKTYPE_NONE		0x0
#define RTL8189FTV_MSR_LINKTYPE_STATION		0x2
#define RTL8189FTV_MSR_LINKTYPE_AP		0x3

#define RTL8189FTV_ACM_HW_CTRL_BK		BIT(0)
#define RTL8189FTV_ACM_HW_CTRL_BE		BIT(1)
#define RTL8189FTV_ACM_HW_CTRL_VI		BIT(2)
#define RTL8189FTV_ACM_HW_CTRL_VO		BIT(3)

struct rtl8189ftv_tx_desc {
	__le16 pkt_size;
	u8 offset;
	u8 flags;
	__le32 dword1;
	__le32 dword2;
	__le32 dword3;
	__le32 dword4;
	__le32 dword5;
	__le32 dword6;
	__le16 csum;
	u8 sdio_txseq;
	u8 agg_num;
	__le32 dword8;
	__le32 dword9;
} __packed;

static void rtl8189ftv_tx_fill_csum(struct rtl8189ftv_tx_desc *desc)
{
	const __le16 *words = (const __le16 *)desc;
	u16 csum = 0;
	int i;

	desc->csum = 0;
	for (i = 0; i < 16; i++)
		csum ^= le16_to_cpu(words[i]);
	desc->csum = cpu_to_le16(csum);
}

static void rtl8189ftv_tx_map_qsel(u8 qsel, u8 *device_id, u8 *pg_idx)
{
	switch (qsel) {
	case RTL8189FTV_QUEUE_BE:
	case RTL8189FTV_QUEUE_BK:
		*device_id = RTL8189FTV_SDIO_TX_LOQ_DEVICE_ID;
		*pg_idx = 2;
		break;
	case RTL8189FTV_QUEUE_VI:
		*device_id = RTL8189FTV_SDIO_TX_MIQ_DEVICE_ID;
		*pg_idx = 1;
		break;
	case RTL8189FTV_QUEUE_VO:
	case RTL8189FTV_QUEUE_BEACON:
	case RTL8189FTV_QUEUE_MGNT:
	default:
		*device_id = RTL8189FTV_SDIO_TX_HIQ_DEVICE_ID;
		*pg_idx = 0;
		break;
	}
}

static u8 rtl8189ftv_tx_macid(struct ieee80211_tx_control *control)
{
	struct rtl8189ftv_sta *sta;

	if (!control || !control->sta)
		return 0;

	sta = (struct rtl8189ftv_sta *)control->sta->drv_priv;
	return sta->macid;
}

static bool rtl8189ftv_tx_is_ht40(struct rtl8189ftv_dev *rtl)
{
	return rtl->hw->conf.chandef.width == NL80211_CHAN_WIDTH_40;
}

static u8 rtl8189ftv_tx_subchannel(struct rtl8189ftv_dev *rtl)
{
	if (!rtl8189ftv_tx_is_ht40(rtl) || !rtl->hw->conf.chandef.chan)
		return 0;
	return rtl->hw->conf.chandef.center_freq1 >
	       rtl->hw->conf.chandef.chan->center_freq ? 2 : 1;
}

static bool rtl8189ftv_tx_is_special_data(struct sk_buff *skb,
					  struct ieee80211_hdr *hdr)
{
	u8 llc[8];
	u16 proto;
	int hdrlen;

	if (!ieee80211_is_data(hdr->frame_control))
		return false;

	hdrlen = ieee80211_hdrlen(hdr->frame_control);
	if (skb_copy_bits(skb, hdrlen, llc, sizeof(llc)))
		return false;
	if (llc[0] != 0xaa || llc[1] != 0xaa || llc[2] != 0x03)
		return false;

	proto = ((u16)llc[6] << 8) | llc[7];
	return proto == 0x888e || proto == 0x0806;
}

static int rtl8189ftv_tx_prepare(struct rtl8189ftv_dev *rtl,
				 struct sk_buff *skb,
				 struct ieee80211_tx_control *control)
{
	struct ieee80211_tx_info *tx_info = IEEE80211_SKB_CB(skb);
	struct ieee80211_vif *vif = tx_info->control.vif;
	struct ieee80211_sta *sta = control ? control->sta : NULL;
	struct ieee80211_hdr *hdr = (struct ieee80211_hdr *)skb->data;
	struct rtl8189ftv_tx_desc *desc;
	u32 dword1, dword2 = 0, dword3 = 0, dword4 = 0, dword5 = 0;
	u32 dword8 = 0, dword9, dword6 = 0;
	u16 pkt_len = skb->len;
	u16 seq;
	u8 flags = RTL8189FTV_TX_DESC_FLAG_FIRST_SEG |
		   RTL8189FTV_TX_DESC_FLAG_LAST_SEG;
	u8 qsel, macid, rate_id, subchannel = 0;
	bool is_bmc, is_mgmt, special;
	bool is_ht = false, need_report = false;

	if (!pkt_len || pkt_len + RTL8189FTV_TX_DESC_SIZE > rtl->tx_buf_len)
		return -EMSGSIZE;

	if (skb_headroom(skb) < RTL8189FTV_TX_DESC_SIZE)
		return -ENOMEM;

	if (ieee80211_is_beacon(hdr->frame_control)) {
		qsel = RTL8189FTV_QUEUE_BEACON;
	} else if (ieee80211_is_mgmt(hdr->frame_control)) {
		qsel = RTL8189FTV_QUEUE_MGNT;
	} else {
		switch (skb_get_queue_mapping(skb)) {
		case IEEE80211_AC_VO:
			qsel = RTL8189FTV_QUEUE_VO;
			break;
		case IEEE80211_AC_VI:
			qsel = RTL8189FTV_QUEUE_VI;
			break;
		case IEEE80211_AC_BK:
			qsel = RTL8189FTV_QUEUE_BK;
			break;
		case IEEE80211_AC_BE:
		default:
			qsel = RTL8189FTV_QUEUE_BE;
			break;
		}
	}

	macid = rtl8189ftv_tx_macid(control);
	if (control && control->sta)
		rate_id = ((struct rtl8189ftv_sta *)
			   control->sta->drv_priv)->rate_id;
	else
		rate_id = rtl->rate_id;
	dword1 = (macid & 0x7f) | ((u32)qsel << 8) |
		 (((u32)rate_id << RTL8189FTV_TX_DESC_RATE_ID_SHIFT) &
		  RTL8189FTV_TX_DESC_RATE_ID_MASK);

	is_bmc = is_multicast_ether_addr(ieee80211_get_DA(hdr));
	is_mgmt = ieee80211_is_mgmt(hdr->frame_control);
	special = rtl8189ftv_tx_is_special_data(skb, hdr);

	if (is_bmc)
		flags |= RTL8189FTV_TX_DESC_FLAG_BMC;

	if (tx_info->control.hw_key) {
		u32 sec_type = 0;

		switch (tx_info->control.hw_key->cipher) {
		case WLAN_CIPHER_SUITE_WEP40:
		case WLAN_CIPHER_SUITE_WEP104:
		case WLAN_CIPHER_SUITE_TKIP:
			sec_type = RTL8189FTV_TX_DESC_SEC_TYPE_RC4;
			break;
		case WLAN_CIPHER_SUITE_CCMP:
			sec_type = RTL8189FTV_TX_DESC_SEC_TYPE_AES;
			break;
		default:
			break;
		}
		dword1 |= sec_type << RTL8189FTV_TX_DESC_SEC_TYPE_SHIFT;

		if (is_bmc && vif && vif->type == NL80211_IFTYPE_AP) {
			dword1 &= ~0x7f;
			macid = tx_info->control.hw_key->hw_key_idx & 0x7f;
			dword1 |= macid | RTL8189FTV_TX_DESC_EN_DESC_ID;
		}
	}

	/*
	 * Frames explicitly requesting status (management/auth/assoc) are
	 * reported individually. Unicast data is sampled at TX batching time
	 * so that a whole A-MPDU batch can still be aggregated.
	 */
	if (sta && !is_bmc && !(tx_info->flags & IEEE80211_TX_CTL_NO_ACK) &&
	    !ieee80211_is_beacon(hdr->frame_control))
		need_report = tx_info->flags & IEEE80211_TX_CTL_REQ_TX_STATUS;

	dword2 |= RTL8189FTV_TX_DESC_AGG_BREAK;
	if (sta && !special && ieee80211_is_data_qos(hdr->frame_control) &&
	    !is_bmc && sta->deflink.ht_cap.ht_supported) {
		struct rtl8189ftv_sta *sta_info =
			(struct rtl8189ftv_sta *)sta->drv_priv;
		u8 *qc = ieee80211_get_qos_ctl(hdr);
		u8 tid = qc[0] & IEEE80211_QOS_CTL_TID_MASK;
		u8 density = sta->deflink.ht_cap.ampdu_density & 0x7;

		if ((tx_info->flags & IEEE80211_TX_CTL_AMPDU) &&
		    test_bit(tid, &sta_info->tid_tx_operational)) {
			rtl->tx_ampdu_frames++;
			dword2 &= ~RTL8189FTV_TX_DESC_AGG_BREAK;
			dword2 |= RTL8189FTV_TX_DESC_AGG_ENABLE |
				  ((u32)density <<
				   RTL8189FTV_TX_DESC_AMPDU_DENSITY_SHIFT);
			dword3 |= RTL8189FTV_TX_DESC_MAX_AGG_NUM <<
				  RTL8189FTV_TX_DESC_MAX_AGG_NUM_SHIFT;
		}
	}

	if (need_report) {
		u32 id = atomic_inc_return(&rtl->tx_report_seq) & 0xff;

		if (!id)
			id = 1;
		dword2 |= RTL8189FTV_TX_DESC_SPE_RPT;
		dword6 |= id;
		rtl->tx_report_frames++;
	}

	if (!is_mgmt)
		dword4 |= RTL8189FTV_TX_DESC_RATE_FB_LIMIT_MASK;

	if (is_mgmt) {
		dword4 |= RTL8189FTV_TX_DESC_RETRY_LIMIT_ENABLE;
		dword4 |= 6U << RTL8189FTV_TX_DESC_RETRY_LIMIT_SHIFT;
	}

	/*
	 * Management/beacon and multicast frames are sent at 1M. Unicast data
	 * uses the rate selected by mac80211's rate control.
	 */
	subchannel = rtl8189ftv_tx_subchannel(rtl);
	if (is_mgmt || is_bmc || special) {
		dword3 |= RTL8189FTV_TX_DESC_USE_DRIVER_RATE;
		dword4 |= RTL8189FTV_TX_RATE_1M;
	} else {
		struct ieee80211_tx_rate *txrate =
			&tx_info->control.rates[0];
		u32 hw_rate = RTL8189FTV_TX_RATE_1M;

		dword3 |= RTL8189FTV_TX_DESC_USE_DRIVER_RATE;
		if (txrate->idx >= 0) {
			if ((txrate->flags & IEEE80211_TX_RC_MCS) &&
			    sta && sta->deflink.ht_cap.ht_supported) {
				is_ht = true;
				hw_rate = RTL8189FTV_TX_RATE_MCS0 +
					  txrate->idx;
				if (hw_rate > RTL8189FTV_TX_RATE_MCS7)
					hw_rate = RTL8189FTV_TX_RATE_MCS7;
				if ((txrate->flags &
				     IEEE80211_TX_RC_40_MHZ_WIDTH) &&
				    rtl8189ftv_tx_is_ht40(rtl) &&
				    (sta->deflink.ht_cap.cap &
				     IEEE80211_HT_CAP_SUP_WIDTH_20_40))
					dword5 |= BIT(5);
				else
					dword5 |= subchannel;
				if (txrate->flags & IEEE80211_TX_RC_SHORT_GI)
					dword5 |= RTL8189FTV_TX_DESC_DATA_SHORT;
			} else if (txrate->idx <= 11) {
				hw_rate = txrate->idx;
				if (tx_info->control.short_preamble &&
				    hw_rate <= 3)
					dword5 |= RTL8189FTV_TX_DESC_DATA_SHORT;
			}
		}
		dword4 |= hw_rate & 0x7f;
	}

	if (tx_info->control.use_rts ||
	    (rtl->rts_threshold != (u32)-1 && pkt_len > rtl->rts_threshold)) {
		dword3 |= RTL8189FTV_TX_DESC_RTS_CTS_ENABLE |
			  RTL8189FTV_TX_DESC_HW_RTS_ENABLE;
		dword4 |= RTL8189FTV_TX_RATE_24M <<
			  RTL8189FTV_TX_DESC_RTS_RATE_SHIFT;
		dword4 |= RTL8189FTV_TX_DESC_RTS_RATE_FB_MASK;
		if (is_ht)
			dword5 |= (u32)subchannel <<
				  RTL8189FTV_TX_DESC_RTS_SC_SHIFT;
	} else if ((tx_info->control.use_cts_prot ||
		    (vif && vif->bss_conf.use_cts_prot)) &&
		   (!is_ht || READ_ONCE(rtl->non_ht_sta_count))) {
		dword3 |= RTL8189FTV_TX_DESC_CTS_SELF_ENABLE;
		dword4 |= RTL8189FTV_TX_RATE_24M <<
			  RTL8189FTV_TX_DESC_RTS_RATE_SHIFT;
		dword4 |= RTL8189FTV_TX_DESC_RTS_RATE_FB_MASK;
		if (is_ht)
			dword5 |= (u32)subchannel <<
				  RTL8189FTV_TX_DESC_RTS_SC_SHIFT;
	}

	if (tx_info->flags & IEEE80211_TX_CTL_ASSIGN_SEQ)
		dword8 |= RTL8189FTV_TX_DESC_HW_SEQ_ENABLE;

	seq = IEEE80211_SEQ_TO_SN(le16_to_cpu(hdr->seq_ctrl));
	dword9 = (u32)seq << RTL8189FTV_TX_DESC_SEQ_SHIFT;

	desc = skb_push(skb, RTL8189FTV_TX_DESC_SIZE);
	memset(desc, 0, RTL8189FTV_TX_DESC_SIZE);
	desc->pkt_size = cpu_to_le16(pkt_len);
	desc->offset = RTL8189FTV_TX_DESC_SIZE;
	desc->flags = flags;
	desc->dword1 = cpu_to_le32(dword1);
	desc->dword2 = cpu_to_le32(dword2);
	desc->dword3 = cpu_to_le32(dword3);
	desc->dword4 = cpu_to_le32(dword4);
	desc->dword5 = cpu_to_le32(dword5);
	desc->dword6 = cpu_to_le32(dword6);
	desc->agg_num = 1;
	desc->dword8 = cpu_to_le32(dword8);
	desc->dword9 = cpu_to_le32(dword9);
	rtl8189ftv_tx_fill_csum(desc);

	if (rtl8189ftv_debug & RTL8189FTV_DEBUG_TX)
		dev_info(rtl->dev,
			 "tx desc q=%u macid=%u len=%u bmc=%u rate=0x%02x agg=%u rpt=%u id=%u\n",
			 qsel, macid, pkt_len,
			 !!(flags & RTL8189FTV_TX_DESC_FLAG_BMC),
			 dword4 & 0x7f,
			 !!(dword2 & RTL8189FTV_TX_DESC_AGG_ENABLE),
			 !!(dword2 & RTL8189FTV_TX_DESC_SPE_RPT), dword6);

	return 0;
}

static void rtl8189ftv_tx_complete_ex(struct rtl8189ftv_dev *rtl,
				      struct sk_buff *skb, bool ack,
				      u16 ampdu_len)
{
	struct ieee80211_tx_info *info = IEEE80211_SKB_CB(skb);
	bool no_ack = info->flags & IEEE80211_TX_CTL_NO_ACK;
	u32 dword4 = 0, dword5 = 0;
	int i;

	if (skb->len >= RTL8189FTV_TX_DESC_SIZE) {
		struct rtl8189ftv_tx_desc *desc =
			(struct rtl8189ftv_tx_desc *)skb->data;

		dword4 = le32_to_cpu(desc->dword4);
		dword5 = le32_to_cpu(desc->dword5);
		skb_pull(skb, RTL8189FTV_TX_DESC_SIZE);
	}

	ieee80211_tx_info_clear_status(info);
	for (i = 0; i < IEEE80211_TX_MAX_RATES; i++) {
		info->status.rates[i].idx = -1;
		info->status.rates[i].count = 0;
	}
	{
		u8 hw_rate = dword4 & 0x7f;
		struct ieee80211_tx_rate *rate = &info->status.rates[0];

		if (hw_rate >= RTL8189FTV_TX_RATE_MCS0 &&
		    hw_rate <= RTL8189FTV_TX_RATE_MCS7) {
			rate->idx = hw_rate - RTL8189FTV_TX_RATE_MCS0;
			rate->flags |= IEEE80211_TX_RC_MCS;
			if (dword5 & BIT(5))
				rate->flags |= IEEE80211_TX_RC_40_MHZ_WIDTH;
			if (dword5 & RTL8189FTV_TX_DESC_DATA_SHORT)
				rate->flags |= IEEE80211_TX_RC_SHORT_GI;
		} else if (hw_rate <= 11) {
			rate->idx = hw_rate;
			if ((dword5 & RTL8189FTV_TX_DESC_DATA_SHORT) &&
			    hw_rate <= 3)
				rate->flags |=
					IEEE80211_TX_RC_USE_SHORT_PREAMBLE;
		} else {
			rate->idx = 0;
		}
		rate->count = 1;
	}
	if (ack && !no_ack)
		info->flags |= IEEE80211_TX_STAT_ACK;
	else
		info->flags &= ~IEEE80211_TX_STAT_ACK;
	info->flags &= ~IEEE80211_TX_STAT_AMPDU_NO_BACK;
	if (ampdu_len > 1) {
		info->flags |= IEEE80211_TX_STAT_AMPDU;
		info->status.ampdu_len = ampdu_len;
		info->status.ampdu_ack_len =
			(ack && !no_ack) ? ampdu_len : 0;
	} else if (info->flags & IEEE80211_TX_CTL_AMPDU) {
		info->flags |= IEEE80211_TX_STAT_AMPDU;
		info->status.ampdu_len = 1;
		info->status.ampdu_ack_len = (ack && !no_ack) ? 1 : 0;
	} else {
		info->flags &= ~IEEE80211_TX_STAT_AMPDU;
	}

	ieee80211_tx_status_irqsafe(rtl->hw, skb);
}

static void rtl8189ftv_tx_complete(struct rtl8189ftv_dev *rtl,
				   struct sk_buff *skb, bool ack)
{
	rtl8189ftv_tx_complete_ex(rtl, skb, ack, 0);
}

static int rtl8189ftv_tx_refresh_pages(struct rtl8189ftv_dev *rtl)
{
	u8 raw[8];
	int ret;

	ret = rtl8189ftv_sdio_local_read(rtl, RTL8189FTV_SDIO_REG_FREE_TXPG,
					 raw, sizeof(raw));
	if (ret)
		return ret;

	rtl->tx_free_pg[0] = raw[0];
	rtl->tx_free_pg[1] = raw[2];
	rtl->tx_free_pg[2] = raw[4];
	rtl->tx_pub_pg = raw[6];

	if (rtl8189ftv_debug & RTL8189FTV_DEBUG_TX)
		dev_info(rtl->dev, "tx free pages: hi=%u mid=%u lo=%u pub=%u\n",
			 rtl->tx_free_pg[0], rtl->tx_free_pg[1],
			 rtl->tx_free_pg[2], rtl->tx_pub_pg);
	return 0;
}

static int rtl8189ftv_tx_refresh_oqt(struct rtl8189ftv_dev *rtl)
{
	u8 val = 0;
	int ret;

	ret = rtl8189ftv_sdio_local_read(rtl,
					 RTL8189FTV_SDIO_REG_AC_OQT_FREEPG,
					 &val, 1);
	if (ret)
		return ret;

	rtl->tx_oqt_free = val;
	if (rtl8189ftv_debug & RTL8189FTV_DEBUG_TX)
		dev_info(rtl->dev, "tx OQT free=%u\n", rtl->tx_oqt_free);
	return 0;
}

static void rtl8189ftv_tx_consume_pages(struct rtl8189ftv_dev *rtl,
					u8 pg_idx, u32 pages)
{
	u32 dedicated = rtl->tx_free_pg[pg_idx];

	if (pages <= dedicated) {
		rtl->tx_free_pg[pg_idx] -= pages;
	} else {
		u32 from_public = pages - dedicated;

		rtl->tx_free_pg[pg_idx] = 0;
		if (rtl->tx_pub_pg >= from_public)
			rtl->tx_pub_pg -= from_public;
		else
			rtl->tx_pub_pg = 0;
	}
}

static bool rtl8189ftv_tx_report_track(struct rtl8189ftv_dev *rtl,
				       struct sk_buff *skb, u16 id,
				       u16 ampdu_len)
{
	struct ieee80211_tx_info *info = IEEE80211_SKB_CB(skb);
	unsigned long flags;
	int i;

	spin_lock_irqsave(&rtl->tx_report_lock, flags);
	for (i = 0; i < RTL8189FTV_TX_REPORT_SLOTS; i++) {
		struct rtl8189ftv_tx_report_slot *slot;

		slot = &rtl->tx_report_slots[i];
		if (slot->skb)
			continue;
		slot->skb = skb;
		slot->id = id;
		slot->ampdu_len = ampdu_len;
		slot->req_status =
			!!(info->flags & IEEE80211_TX_CTL_REQ_TX_STATUS);
		slot->deadline = jiffies +
			msecs_to_jiffies(RTL8189FTV_TX_REPORT_TIMEOUT_MS);
		break;
	}
	spin_unlock_irqrestore(&rtl->tx_report_lock, flags);

	if (i == RTL8189FTV_TX_REPORT_SLOTS)
		return false;

	if (!delayed_work_pending(&rtl->tx_report_work))
		queue_delayed_work(rtl->wq, &rtl->tx_report_work,
				   msecs_to_jiffies(20));
	return true;
}

static bool rtl8189ftv_tx_report_cancel(struct rtl8189ftv_dev *rtl,
					struct sk_buff *skb)
{
	unsigned long flags;
	bool found = false;
	int i;

	spin_lock_irqsave(&rtl->tx_report_lock, flags);
	for (i = 0; i < RTL8189FTV_TX_REPORT_SLOTS; i++) {
		if (rtl->tx_report_slots[i].skb == skb) {
			rtl->tx_report_slots[i].skb = NULL;
			found = true;
			break;
		}
	}
	spin_unlock_irqrestore(&rtl->tx_report_lock, flags);
	return found;
}

static void rtl8189ftv_tx_report_work(struct work_struct *work)
{
	struct rtl8189ftv_dev *rtl = container_of(to_delayed_work(work),
						  struct rtl8189ftv_dev,
						  tx_report_work);
	struct sk_buff *expired[RTL8189FTV_TX_REPORT_SLOTS];
	unsigned long flags;
	int i, n = 0;
	bool pending = false;

	spin_lock_irqsave(&rtl->tx_report_lock, flags);
	for (i = 0; i < RTL8189FTV_TX_REPORT_SLOTS; i++) {
		struct rtl8189ftv_tx_report_slot *slot =
			&rtl->tx_report_slots[i];

		if (!slot->skb)
			continue;
		if (time_after_eq(jiffies, slot->deadline)) {
			expired[n++] = slot->skb;
			slot->skb = NULL;
			rtl->tx_report_timeouts++;
		} else {
			pending = true;
		}
	}
	spin_unlock_irqrestore(&rtl->tx_report_lock, flags);

	for (i = 0; i < n; i++) {
		struct ieee80211_tx_info *info =
			IEEE80211_SKB_CB(expired[i]);

		if (info->flags & IEEE80211_TX_CTL_REQ_TX_STATUS)
			rtl8189ftv_tx_complete(rtl, expired[i], false);
		else
			ieee80211_free_txskb(rtl->hw, expired[i]);
	}

	if (pending && READ_ONCE(rtl->tx_enabled))
		queue_delayed_work(rtl->wq, &rtl->tx_report_work,
				   msecs_to_jiffies(20));
}

static void
rtl8189ftv_tx_report_flush(struct rtl8189ftv_dev *rtl, bool complete)
{
	struct sk_buff *skbs[RTL8189FTV_TX_REPORT_SLOTS];
	unsigned long flags;
	int i, n = 0;

	spin_lock_irqsave(&rtl->tx_report_lock, flags);
	for (i = 0; i < RTL8189FTV_TX_REPORT_SLOTS; i++) {
		if (rtl->tx_report_slots[i].skb) {
			skbs[n++] = rtl->tx_report_slots[i].skb;
			rtl->tx_report_slots[i].skb = NULL;
		}
	}
	spin_unlock_irqrestore(&rtl->tx_report_lock, flags);

	for (i = 0; i < n; i++) {
		if (complete)
			rtl8189ftv_tx_complete(rtl, skbs[i], false);
		else
			ieee80211_free_txskb(rtl->hw, skbs[i]);
	}
}

struct rtl8189ftv_tx_batch {
	struct sk_buff *head;
	int count;
	u32 prefix_len[RTL8189FTV_TX_MAX_AGG + 1];
	u32 prefix_pages[RTL8189FTV_TX_MAX_AGG + 1];
	u8 qsel;
	u8 macid;
};

static bool rtl8189ftv_tx_batchable_qsel(u8 qsel)
{
	return qsel == RTL8189FTV_QUEUE_BE || qsel == RTL8189FTV_QUEUE_BK ||
	       qsel == RTL8189FTV_QUEUE_VI || qsel == RTL8189FTV_QUEUE_VO;
}

static int rtl8189ftv_tx_scan_batch(struct rtl8189ftv_dev *rtl,
				    struct rtl8189ftv_tx_batch *batch)
{
	struct sk_buff *first, *skb;
	struct rtl8189ftv_tx_desc *desc;
	u32 dword1, dword2, dword4, dword5, len = 0, pages = 0;
	u32 rate_key, first_rate_key;
	u8 qsel, macid, bmc;
	bool batchable, agg;

	memset(batch, 0, sizeof(*batch));

	spin_lock_bh(&rtl->tx_pending.lock);
	first = skb_peek(&rtl->tx_pending);
	if (!first) {
		spin_unlock_bh(&rtl->tx_pending.lock);
		return 0;
	}

	batch->head = first;
	desc = (struct rtl8189ftv_tx_desc *)first->data;
	dword1 = le32_to_cpu(desc->dword1);
	dword2 = le32_to_cpu(desc->dword2);
	dword4 = le32_to_cpu(desc->dword4);
	dword5 = le32_to_cpu(desc->dword5);
	qsel = (dword1 >> 8) & 0x1f;
	macid = dword1 & 0x7f;
	bmc = desc->flags & RTL8189FTV_TX_DESC_FLAG_BMC;
	first_rate_key = (dword4 & 0x7f) | (dword5 & 0x30);
	batch->qsel = qsel;
	batch->macid = macid;

	agg = dword2 & RTL8189FTV_TX_DESC_AGG_ENABLE;
	batchable = !(dword2 & RTL8189FTV_TX_DESC_SPE_RPT) &&
		    rtl8189ftv_tx_batchable_qsel(qsel) && agg;
	if (!batchable) {
		batch->count = 1;
		batch->prefix_len[1] = first->len;
		batch->prefix_pages[1] =
			DIV_ROUND_UP(first->len, RTL8189FTV_TX_PAGE_SIZE);
		spin_unlock_bh(&rtl->tx_pending.lock);
		return 1;
	}

	skb_queue_walk(&rtl->tx_pending, skb) {
		if (batch->count >= RTL8189FTV_TX_MAX_AGG)
			break;

		desc = (struct rtl8189ftv_tx_desc *)skb->data;
		dword1 = le32_to_cpu(desc->dword1);
		dword2 = le32_to_cpu(desc->dword2);
		dword4 = le32_to_cpu(desc->dword4);
		dword5 = le32_to_cpu(desc->dword5);
		rate_key = (dword4 & 0x7f) | (dword5 & 0x30);
		if (((dword1 >> 8) & 0x1f) != qsel ||
		    (dword1 & 0x7f) != macid ||
		    (desc->flags & RTL8189FTV_TX_DESC_FLAG_BMC) != bmc ||
		    rate_key != first_rate_key ||
		    (dword2 & RTL8189FTV_TX_DESC_SPE_RPT) ||
		    !(dword2 & RTL8189FTV_TX_DESC_AGG_ENABLE))
			break;

		if (batch->count) {
			u32 new_len = ALIGN(len, 8) + skb->len;

			if (new_len > RTL8189FTV_TX_AGG_MAX_LEN)
				break;
			len = new_len;
		} else {
			len = skb->len;
		}

		pages += DIV_ROUND_UP(skb->len, RTL8189FTV_TX_PAGE_SIZE);
		batch->count++;
		batch->prefix_len[batch->count] = len;
		batch->prefix_pages[batch->count] = pages;
	}
	spin_unlock_bh(&rtl->tx_pending.lock);

	return batch->count;
}

static u32 rtl8189ftv_tx_fifo_len(u32 len)
{
	u32 fifo_len = (len + 3) & ~3U;

	if (fifo_len > 512)
		return round_up(fifo_len, 512);
	return fifo_len;
}

static void rtl8189ftv_tx_drop_batch(struct rtl8189ftv_dev *rtl,
				     struct sk_buff_head *batch)
{
	struct sk_buff *skb;

	while ((skb = __skb_dequeue(batch))) {
		rtl->tx_dropped++;
		rtl8189ftv_tx_complete(rtl, skb, false);
	}
}

static void rtl8189ftv_tx_wait_bcn_valid(struct rtl8189ftv_dev *rtl)
{
	u8 val;
	int ret, i;

	for (i = 0; i < 300; i++) {
		usleep_range(10, 20);
		ret = rtl8189ftv_sdio_read8(rtl,
					    RTL8189FTV_REG_TDECTRL + 2, &val);
		if (ret || (val & (RTL8189FTV_BCN_VALID >> 16)))
			return;
	}
	if (READ_ONCE(rtl->tx_enabled))
		dev_warn_ratelimited(rtl->dev, "beacon valid timeout\n");
}

static void rtl8189ftv_tx_work(struct work_struct *work)
{
	struct rtl8189ftv_dev *rtl = container_of(to_delayed_work(work),
						  struct rtl8189ftv_dev,
						  tx_work);
	bool retry = false;
	unsigned int waits = 0;

	while (READ_ONCE(rtl->tx_enabled)) {
		struct rtl8189ftv_tx_batch b;
		struct sk_buff_head batch;
		struct sk_buff *skb;
		struct rtl8189ftv_tx_desc *desc;
		u32 avail_pages, dword2, dword6, offset, total_len;
		u32 total_pages, total_payload = 0, write_len;
		u16 report_id = 0, track_ampdu_len = 0;
		u8 device_id, pg_idx;
		bool copy_err = false, report_pending = false;
		bool report_tracked = false, probe = false;
		bool ampdu_batch = false;
		struct sk_buff *report_skb = NULL;
		int i, k, k_pages, k_send, ret;

		k = rtl8189ftv_tx_scan_batch(rtl, &b);
		if (!k)
			break;

		rtl8189ftv_tx_map_qsel(b.qsel, &device_id, &pg_idx);

		if (rtl8189ftv_tx_batchable_qsel(b.qsel)) {
			struct rtl8189ftv_tx_desc *first_desc =
				(struct rtl8189ftv_tx_desc *)b.head->data;
			u32 first_dword2 = le32_to_cpu(first_desc->dword2);
			u32 first_dword4 = le32_to_cpu(first_desc->dword4);
			u32 first_dword5 = le32_to_cpu(first_desc->dword5);
			u32 sample_ms = RTL8189FTV_TX_REPORT_SAMPLE_MS;
			bool top_rate;

			ampdu_batch = !!(first_dword2 &
					 RTL8189FTV_TX_DESC_AGG_ENABLE);
			top_rate = (first_dword4 & 0x7f) ==
					   RTL8189FTV_TX_RATE_MCS7 &&
				   (first_dword5 &
				    RTL8189FTV_TX_DESC_DATA_SHORT) &&
				   (!rtl8189ftv_tx_is_ht40(rtl) ||
				    (first_dword5 & BIT(5)));
			if (ampdu_batch && !top_rate)
				sample_ms = 2;
			if (!(first_desc->flags & RTL8189FTV_TX_DESC_FLAG_BMC) &&
			    !(first_dword2 & RTL8189FTV_TX_DESC_SPE_RPT) &&
			    (s64)(ktime_get_ns() - rtl->tx_sample_ns) >=
				    sample_ms * NSEC_PER_MSEC)
				probe = true;
		}

		if (rtl->tx_free_pg[pg_idx] + rtl->tx_pub_pg <
		    b.prefix_pages[k])
			rtl8189ftv_tx_refresh_pages(rtl);
		if (rtl->tx_oqt_free < k)
			rtl8189ftv_tx_refresh_oqt(rtl);

		avail_pages = rtl->tx_free_pg[pg_idx] + rtl->tx_pub_pg;
		k_pages = 0;
		for (i = k; i >= 1; i--) {
			if (b.prefix_pages[i] <= avail_pages) {
				k_pages = i;
				break;
			}
		}
		k_send = min_t(int, k_pages, (int)rtl->tx_oqt_free);
		if (k_send <= 0) {
			/* Page/OQT credits are returned by the MAC asynchronously. */
			rtl->tx_credit_waits++;
			if (waits++ < RTL8189FTV_TX_WAIT_RETRIES) {
				usleep_range(10, 20);
				continue;
			}
			rtl->tx_credit_retries++;
			retry = true;
			break;
		}
		waits = 0;

		skb_queue_head_init(&batch);
		spin_lock_bh(&rtl->tx_pending.lock);
		if (skb_peek(&rtl->tx_pending) != b.head) {
			spin_unlock_bh(&rtl->tx_pending.lock);
			continue;
		}
		for (i = 0; i < k_send; i++) {
			skb = __skb_dequeue(&rtl->tx_pending);
			if (!skb)
				break;
			__skb_queue_tail(&batch, skb);
		}
		spin_unlock_bh(&rtl->tx_pending.lock);

		if (skb_queue_len(&batch) != k_send) {
			rtl8189ftv_tx_drop_batch(rtl, &batch);
			continue;
		}

		total_len = b.prefix_len[k_send];
		total_pages = b.prefix_pages[k_send];
		write_len = rtl8189ftv_tx_fifo_len(total_len);
		if (total_len > rtl->tx_buf_len || write_len > rtl->tx_buf_len) {
			rtl8189ftv_tx_drop_batch(rtl, &batch);
			continue;
		}

		offset = 0;
		skb_queue_walk(&batch, skb) {
			u32 pad;

			if (offset + skb->len > rtl->tx_buf_len ||
			    skb->len < RTL8189FTV_TX_DESC_SIZE) {
				copy_err = true;
				break;
			}
			ret = skb_copy_bits(skb, 0, rtl->tx_buf + offset,
					    skb->len);
			if (ret) {
				copy_err = true;
				break;
			}
			pad = ALIGN(skb->len, 8) - skb->len;
			if (pad)
				memset(rtl->tx_buf + offset + skb->len, 0,
				       pad);
			offset = ALIGN(offset + skb->len, 8);
			total_payload += skb->len -
					 RTL8189FTV_TX_DESC_SIZE;
		}
		if (copy_err) {
			rtl8189ftv_tx_drop_batch(rtl, &batch);
			continue;
		}
		if (write_len > total_len)
			memset(rtl->tx_buf + total_len, 0,
			       write_len - total_len);

		desc = (struct rtl8189ftv_tx_desc *)rtl->tx_buf;
		desc->agg_num = k_send;
		rtl8189ftv_tx_fill_csum(desc);

		dword2 = le32_to_cpu(desc->dword2);
		dword6 = le32_to_cpu(desc->dword6);
		skb = skb_peek(&batch);
		if (k_send == 1 && (dword2 & RTL8189FTV_TX_DESC_SPE_RPT)) {
			report_id = dword6 & 0xff;
			report_pending = true;
			report_skb = skb;
		} else if (probe) {
			struct sk_buff *probe_skb = skb_peek_tail(&batch);
			u32 off = 0;
			u32 id = atomic_inc_return(&rtl->tx_report_seq) & 0xff;

			if (!id)
				id = 1;
			report_id = id;
			report_skb = probe_skb;
			track_ampdu_len = k_send;
			{
				u32 probe_off = ampdu_batch ? 0 :
					(k_send > 1 ?
					 ALIGN(b.prefix_len[k_send - 1], 8) : 0);

				if (ampdu_batch)
					off = 0;
				else
					off = probe_off;
				for (i = 0; i < (ampdu_batch ? k_send : 1); i++) {
					struct rtl8189ftv_tx_desc *probe_desc =
						(struct rtl8189ftv_tx_desc *)
						(rtl->tx_buf + off);
					u32 pd2 = le32_to_cpu(probe_desc->dword2);
					u32 pd6 = le32_to_cpu(probe_desc->dword6);

					pd2 |= RTL8189FTV_TX_DESC_SPE_RPT;
					probe_desc->dword2 = cpu_to_le32(pd2);
					probe_desc->dword6 =
						cpu_to_le32((pd6 & ~0xffU) | id);
					rtl8189ftv_tx_fill_csum(probe_desc);
					off = ALIGN(off + le16_to_cpu(probe_desc->pkt_size) +
						    RTL8189FTV_TX_DESC_SIZE, 8);
				}
			}
		}
		if (report_skb) {
			/*
			 * Detach before the SDIO write: the C2H handler may
			 * complete and free this skb while tx_work still runs,
			 * and it must not remain linked in the local batch.
			 */
			__skb_unlink(report_skb, &batch);
			if (rtl8189ftv_tx_report_track(rtl, report_skb,
						       report_id,
						       track_ampdu_len)) {
				report_tracked = true;
				if (!report_pending) {
					rtl->tx_sample_ns = ktime_get_ns();
					rtl->tx_report_frames++;
				}
			} else {
				rtl->tx_report_no_slot++;
				if (report_pending)
					rtl8189ftv_tx_complete(rtl, report_skb,
							       false);
				else
					ieee80211_free_txskb(rtl->hw,
							     report_skb);
				report_skb = NULL;
			}
		}
		ret = rtl8189ftv_sdio_write_tx_fifo(rtl, device_id,
						    rtl->tx_buf,
						    total_len);
		if (ret) {
			if (report_tracked) {
				if (rtl8189ftv_tx_report_cancel(rtl,
								report_skb))
					__skb_queue_head(&batch,
							 report_skb);
				report_tracked = false;
			} else if (report_skb) {
				__skb_queue_head(&batch, report_skb);
			}
			rtl->tx_errors++;
			rtl->tx_free_pg[0] = 0;
			rtl->tx_free_pg[1] = 0;
			rtl->tx_free_pg[2] = 0;
			rtl->tx_pub_pg = 0;
			rtl->tx_oqt_free = 0;
			rtl8189ftv_tx_drop_batch(rtl, &batch);
			continue;
		}

		rtl8189ftv_tx_consume_pages(rtl, pg_idx, total_pages);
		if (rtl->tx_oqt_free >= k_send)
			rtl->tx_oqt_free -= k_send;
		else
			rtl->tx_oqt_free = 0;

		rtl->tx_batches++;
		rtl->tx_packets += k_send;
		rtl->tx_bytes += total_payload;

		if (b.qsel == RTL8189FTV_QUEUE_BEACON)
			rtl8189ftv_tx_wait_bcn_valid(rtl);

		if (rtl8189ftv_debug & RTL8189FTV_DEBUG_TX)
			dev_info(rtl->dev,
				 "tx batch k=%d len=%u dev=%u pages=%u\n",
				 k_send, total_len, device_id, total_pages);

		while ((skb = __skb_dequeue(&batch))) {
			struct rtl8189ftv_tx_desc *skb_desc;

			if (!rtl8189ftv_tx_batchable_qsel(b.qsel)) {
				rtl8189ftv_tx_complete(rtl, skb, true);
				continue;
			}
			skb_desc = (struct rtl8189ftv_tx_desc *)skb->data;
			if (skb_desc->flags & RTL8189FTV_TX_DESC_FLAG_BMC) {
				rtl8189ftv_tx_complete(rtl, skb, true);
				continue;
			}
			/* Unsampled unicast data: release without rate status. */
			ieee80211_free_txskb(rtl->hw, skb);
		}

		if (skb_queue_len_lockless(&rtl->tx_pending) <=
		    RTL8189FTV_TX_WAKE_THRESHOLD &&
		    test_and_clear_bit(RTL8189FTV_TX_QUEUES_STOPPED,
				       &rtl->tx_flags))
			ieee80211_wake_queues(rtl->hw);
	}
	if (READ_ONCE(rtl->tx_enabled) && retry)
		mod_delayed_work(rtl->wq, &rtl->tx_work,
				 msecs_to_jiffies(2));
}

void rtl8189ftv_tx_handler(struct ieee80211_hw *hw,
			   struct ieee80211_tx_control *control,
			   struct sk_buff *skb)
{
	struct rtl8189ftv_dev *rtl = hw->priv;
	struct rtl8189ftv_tx_desc *desc;
	unsigned int qlen;
	int ret;

	ret = rtl8189ftv_tx_prepare(rtl, skb, control);
	if (ret) {
		rtl->tx_dropped++;
		if (rtl8189ftv_debug & RTL8189FTV_DEBUG_TX)
			dev_info(rtl->dev, "tx drop skb len=%u: %d\n",
				 skb->len, ret);
		ieee80211_free_txskb(hw, skb);
		return;
	}

	desc = (struct rtl8189ftv_tx_desc *)skb->data;
	if (((le32_to_cpu(desc->dword1) >> 8) & 0x1f) ==
	    RTL8189FTV_QUEUE_BEACON)
		skb_queue_head(&rtl->tx_pending, skb);
	else
		skb_queue_tail(&rtl->tx_pending, skb);
	qlen = skb_queue_len_lockless(&rtl->tx_pending);
	if (qlen >= RTL8189FTV_TX_STOP_THRESHOLD &&
	    !test_and_set_bit(RTL8189FTV_TX_QUEUES_STOPPED,
			      &rtl->tx_flags))
		ieee80211_stop_queues(hw);

	if (READ_ONCE(rtl->tx_enabled))
		mod_delayed_work(rtl->wq, &rtl->tx_work, 0);
}

static int rtl8189ftv_tx_set_linktype(struct rtl8189ftv_dev *rtl, u8 type)
{
	u8 val;
	int ret;

	ret = rtl8189ftv_sdio_read8(rtl, RTL8189FTV_REG_MSR, &val);
	if (ret)
		return ret;

	val &= ~RTL8189FTV_MSR_LINKTYPE_MASK;
	val |= type & RTL8189FTV_MSR_LINKTYPE_MASK;
	return rtl8189ftv_sdio_write8(rtl, RTL8189FTV_REG_MSR, val);
}

static int rtl8189ftv_tx_set_mac_addr(struct rtl8189ftv_dev *rtl,
				      const u8 *addr)
{
	int i;

	for (i = 0; i < ETH_ALEN; i++) {
		int ret = rtl8189ftv_sdio_write8(rtl, RTL8189FTV_REG_MACID + i,
						 addr[i]);

		if (ret)
			return ret;
	}
	return 0;
}

static int rtl8189ftv_tx_set_bssid(struct rtl8189ftv_dev *rtl, const u8 *bssid)
{
	int i;

	for (i = 0; i < ETH_ALEN; i++) {
		int ret = rtl8189ftv_sdio_write8(rtl, RTL8189FTV_REG_BSSID + i,
						 bssid[i]);

		if (ret)
			return ret;
	}
	ether_addr_copy(rtl->bssid, bssid);
	return 0;
}

static int rtl8189ftv_tx_h2c_cmd(struct rtl8189ftv_dev *rtl,
				 const u8 *cmd, size_t len)
{
	u8 buf[8] = {};
	u8 mbox = rtl->h2c_next_mbox & 3;
	__le32 tmp;
	u32 dword0, dword_ext = 0;
	u8 val = 0;
	int ret;
	int retry;

	if (len > sizeof(buf))
		return -EINVAL;

	memcpy(buf, cmd, len);

	mutex_lock(&rtl->h2c_mutex);

	for (retry = 0; retry < 100; retry++) {
		ret = rtl8189ftv_sdio_read8(rtl, RTL8189FTV_REG_HMTFR, &val);
		if (ret)
			goto out;
		if (!(val & BIT(mbox)))
			break;
		usleep_range(1000, 1500);
	}
	if (retry == 100) {
		dev_warn_ratelimited(rtl->dev, "H2C mailbox busy\n");
		ret = -EBUSY;
		goto out;
	}

	memcpy(&tmp, buf, sizeof(tmp));
	dword0 = le32_to_cpu(tmp);

	if (len > 4) {
		memcpy(&tmp, buf + 4, sizeof(tmp));
		dword_ext = le32_to_cpu(tmp);
		ret = rtl8189ftv_sdio_write32(rtl,
					      RTL8189FTV_REG_HMBOX_EXT0 +
					      mbox * 4, dword_ext);
		if (ret)
			goto out;
	}

	ret = rtl8189ftv_sdio_write32(rtl,
				      RTL8189FTV_REG_HMBOX_0 + mbox * 4,
				      dword0);
	if (ret)
		goto out;

	rtl->h2c_next_mbox = (mbox + 1) & 3;

	if (rtl8189ftv_debug & RTL8189FTV_DEBUG_TX)
		dev_info(rtl->dev,
			 "H2C mbox=%u bytes=%*ph ret=%d\n",
			 mbox, (int)len, buf, ret);

out:
	mutex_unlock(&rtl->h2c_mutex);
	return ret;
}

static int rtl8189ftv_tx_h2c_media_status(struct rtl8189ftv_dev *rtl,
					  u8 macid, u8 role, bool connect)
{
	u8 cmd[4] = {};

	cmd[0] = RTL8189FTV_H2C_MEDIA_STATUS_RPT;
	if (connect)
		cmd[1] = BIT(0) | ((role & 0xf) << 4);
	cmd[2] = macid;
	return rtl8189ftv_tx_h2c_cmd(rtl, cmd, sizeof(cmd));
}

static int rtl8189ftv_tx_h2c_rate_mask(struct rtl8189ftv_dev *rtl, u8 macid,
				       u8 rate_id, u32 ramask, bool sgi,
				       bool ht40)
{
	u8 cmd[8] = {};

	cmd[0] = RTL8189FTV_H2C_MACID_CFG;
	cmd[1] = macid;
	cmd[2] = (rate_id & 0x1f) | (sgi ? BIT(7) : 0);
	/* mac80211 software rate control; disable firmware RA/power training. */
	cmd[3] = RTL8189FTV_H2C_MACID_CFG_DISPT |
		 RTL8189FTV_H2C_MACID_CFG_DISRA |
		 (ht40 ? BIT(0) : 0);
	cmd[4] = ramask & 0xff;
	cmd[5] = (ramask >> 8) & 0xff;
	cmd[6] = (ramask >> 16) & 0xff;
	cmd[7] = (ramask >> 24) & 0xff;
	return rtl8189ftv_tx_h2c_cmd(rtl, cmd, sizeof(cmd));
}

static u32 rtl8189ftv_tx_ht_ramask(u32 ramask, bool ht, bool ht40)
{
	if (!ht || !(ramask & 0x000ff000))
		return ramask;
	if ((ramask & 0x00f) || (ramask & 0xff0))
		return ramask & (ht40 ? 0x000ff015 : 0x000ff005);
	return ramask & (ht40 ? 0x000ff030 : 0x000ff010);
}

static u8 rtl8189ftv_tx_rate_id(u32 ramask, bool ht, bool ht40)
{
	bool cck = ramask & 0x00f;
	bool ofdm = ramask & 0xff0;
	bool mcs = ramask & 0x000ff000;

	if (ht && mcs) {
		if (cck || ofdm)
			return ht40 ? 1 : 3; /* BGN 40M/20M 1SS */
		return 5; /* GN 1SS */
	}
	if (cck && ofdm)
		return 6; /* BG */
	if (ofdm)
		return 7; /* G */
	return 8; /* B 20M */
}

static int rtl8189ftv_tx_set_basic_rates(struct rtl8189ftv_dev *rtl, u32 rates)
{
	u32 val;
	u8 rate_idx = 0;
	int ret;

	rates &= RTL8189FTV_RESPONSE_RATE_BITMAP_ALL;

	ret = rtl8189ftv_sdio_read32(rtl,
				     RTL8189FTV_REG_RESPONSE_RATE_SET, &val);
	if (ret)
		return ret;

	val &= ~RTL8189FTV_RESPONSE_RATE_BITMAP_ALL;
	val |= rates;
	ret = rtl8189ftv_sdio_write32(rtl,
				      RTL8189FTV_REG_RESPONSE_RATE_SET, val);
	if (ret)
		return ret;

	if (rates)
		rate_idx = __fls(rates);
	return rtl8189ftv_sdio_write8(rtl, RTL8189FTV_REG_INIRTS_RATE_SEL,
				      rate_idx);
}

static u8 rtl8189ftv_tx_sifs(struct rtl8189ftv_dev *rtl)
{
	if (rtl->ht_associated ||
	    rtl->hw->conf.chandef.width == NL80211_CHAN_WIDTH_20 ||
	    rtl->hw->conf.chandef.width == NL80211_CHAN_WIDTH_40)
		return 16;
	return 10;
}

static int rtl8189ftv_tx_set_aifs(struct rtl8189ftv_dev *rtl, u8 slot_time)
{
	static const u16 regs[4] = {
		RTL8189FTV_REG_EDCA_VO_PARAM,
		RTL8189FTV_REG_EDCA_VI_PARAM,
		RTL8189FTV_REG_EDCA_BE_PARAM,
		RTL8189FTV_REG_EDCA_BK_PARAM,
	};
	u8 sifs = rtl8189ftv_tx_sifs(rtl);
	int i;

	for (i = 0; i < ARRAY_SIZE(regs); i++) {
		u32 val;
		u8 aifsn = rtl->edca_aifsn[i];
		int ret;

		if (!aifsn)
			continue;
		ret = rtl8189ftv_sdio_read32(rtl, regs[i], &val);
		if (ret)
			return ret;
		val &= ~0xffU;
		val |= (aifsn * slot_time + sifs) & 0xffU;
		ret = rtl8189ftv_sdio_write32(rtl, regs[i], val);
		if (ret)
			return ret;
	}
	return 0;
}

static int rtl8189ftv_tx_set_slot_time(struct rtl8189ftv_dev *rtl,
				       bool short_slot)
{
	u8 slot = short_slot ? 9 : 20;
	int ret;

	rtl->slot_time = slot;
	ret = rtl8189ftv_sdio_write8(rtl, RTL8189FTV_REG_SLOT, slot);
	if (ret)
		return ret;
	return rtl8189ftv_tx_set_aifs(rtl, slot);
}

static int rtl8189ftv_tx_set_ack_preamble(struct rtl8189ftv_dev *rtl,
					  bool short_preamble)
{
	u8 val;
	int ret;

	ret = rtl8189ftv_sdio_read8(rtl,
				    RTL8189FTV_REG_WMAC_TRXPTCL_CTL + 2, &val);
	if (ret)
		return ret;

	if (short_preamble)
		val |= RTL8189FTV_ACK_SHORT_PREAMBLE;
	else
		val &= ~RTL8189FTV_ACK_SHORT_PREAMBLE;

	return rtl8189ftv_sdio_write8(rtl,
				      RTL8189FTV_REG_WMAC_TRXPTCL_CTL + 2, val);
}

static int rtl8189ftv_tx_start_beacon(struct rtl8189ftv_dev *rtl)
{
	u8 val;
	int ret;

	ret = rtl8189ftv_sdio_read8(rtl,
				    RTL8189FTV_REG_FWHW_TXQ_CTRL + 2, &val);
	if (ret)
		return ret;
	val |= BIT(6);
	ret = rtl8189ftv_sdio_write8(rtl,
				     RTL8189FTV_REG_FWHW_TXQ_CTRL + 2, val);
	if (ret)
		return ret;

	ret = rtl8189ftv_sdio_write8(rtl,
				     RTL8189FTV_REG_TBTT_PROHIBIT + 1, 0x80);
	if (ret)
		return ret;

	ret = rtl8189ftv_sdio_read8(rtl,
				    RTL8189FTV_REG_TBTT_PROHIBIT + 2, &val);
	if (ret)
		return ret;
	val &= 0xf0;
	return rtl8189ftv_sdio_write8(rtl,
				      RTL8189FTV_REG_TBTT_PROHIBIT + 2, val);
}

static int rtl8189ftv_tx_stop_beacon(struct rtl8189ftv_dev *rtl)
{
	u8 val;
	int ret;

	ret = rtl8189ftv_sdio_read8(rtl,
				    RTL8189FTV_REG_FWHW_TXQ_CTRL + 2, &val);
	if (ret)
		return ret;
	val &= ~BIT(6);
	ret = rtl8189ftv_sdio_write8(rtl,
				     RTL8189FTV_REG_FWHW_TXQ_CTRL + 2, val);
	if (ret)
		return ret;

	ret = rtl8189ftv_sdio_write8(rtl,
				     RTL8189FTV_REG_TBTT_PROHIBIT + 1, 0x64);
	if (ret)
		return ret;

	ret = rtl8189ftv_sdio_read8(rtl,
				    RTL8189FTV_REG_TBTT_PROHIBIT + 2, &val);
	if (ret)
		return ret;
	val &= ~BIT(0);
	return rtl8189ftv_sdio_write8(rtl,
				      RTL8189FTV_REG_TBTT_PROHIBIT + 2, val);
}

static void rtl8189ftv_tx_beacon_work(struct work_struct *work)
{
	struct rtl8189ftv_dev *rtl = container_of(work,
						  struct rtl8189ftv_dev,
						  beacon_work.work);
	struct ieee80211_vif *vif = READ_ONCE(rtl->vif);
	struct sk_buff *skb;
	u8 val;
	int ret;

	if (!vif || vif->type != NL80211_IFTYPE_AP ||
	    !READ_ONCE(rtl->tx_enabled) || !vif->bss_conf.enable_beacon)
		return;

	skb = ieee80211_beacon_get(rtl->hw, vif, 0);
	if (!skb)
		return;

	ret = rtl8189ftv_sdio_read8(rtl, RTL8189FTV_REG_TDECTRL + 2, &val);
	if (!ret) {
		val |= RTL8189FTV_BCN_VALID >> 16;
		ret = rtl8189ftv_sdio_write8(rtl,
					     RTL8189FTV_REG_TDECTRL + 2, val);
	}
	if (ret)
		goto drop;

	ret = rtl8189ftv_sdio_read8(rtl,
				    RTL8189FTV_REG_DWBCN1_CTRL + 2, &val);
	if (!ret) {
		val &= ~(RTL8189FTV_SW_BCN_SEL >> 16);
		ret = rtl8189ftv_sdio_write8(rtl,
					     RTL8189FTV_REG_DWBCN1_CTRL + 2,
					     val);
	}
	if (ret)
		goto drop;

	if (!READ_ONCE(rtl->tx_enabled))
		goto drop;

	rtl8189ftv_tx_handler(rtl->hw, NULL, skb);
	return;

drop:
	dev_kfree_skb_any(skb);
}

static int rtl8189ftv_tx_init_ap_regs(struct rtl8189ftv_dev *rtl)
{
	u8 val;
	int ret;

	ret = rtl8189ftv_sdio_write8(rtl, RTL8189FTV_REG_BEACON_CTRL,
				     RTL8189FTV_BCN_CTRL_DIS_TSF_UPDATE |
				     RTL8189FTV_BCN_CTRL_MBSSID);
	if (ret)
		return ret;
	ret = rtl8189ftv_sdio_write16(rtl, RTL8189FTV_REG_ATIMWND, 0x0c);
	if (ret)
		return ret;
	ret = rtl8189ftv_sdio_write16(rtl, RTL8189FTV_REG_TSFTR_SYN_OFFSET,
				      0x7fff);
	if (ret)
		return ret;
	ret = rtl8189ftv_sdio_write8(rtl, RTL8189FTV_REG_DUAL_TSF_RST,
				     BIT(0));
	if (ret)
		return ret;
	ret = rtl8189ftv_sdio_write8(rtl, RTL8189FTV_REG_BEACON_CTRL,
				     RTL8189FTV_BCN_CTRL_DIS_TSF_UPDATE |
				     RTL8189FTV_BCN_CTRL_ENABLE |
				     RTL8189FTV_BCN_CTRL_MBSSID |
				     RTL8189FTV_BCN_CTRL_TX_RPT);
	if (ret)
		return ret;

	ret = rtl8189ftv_sdio_read8(rtl, RTL8189FTV_REG_CCK_CHECK, &val);
	if (ret)
		return ret;
	val &= ~RTL8189FTV_CCK_CHECK_BCN_PORT_SEL;
	ret = rtl8189ftv_sdio_write8(rtl, RTL8189FTV_REG_CCK_CHECK, val);
	if (ret)
		return ret;

	ret = rtl8189ftv_sdio_write8(rtl, RTL8189FTV_REG_RD_CTRL + 1, 0x6f);
	if (ret)
		return ret;
	ret = rtl8189ftv_sdio_write8(rtl, RTL8189FTV_REG_RXTSF_OFFSET_CCK,
				     0x50);
	if (ret)
		return ret;
	return rtl8189ftv_sdio_write8(rtl, RTL8189FTV_REG_RXTSF_OFFSET_OFDM,
				      0x50);
}

int rtl8189ftv_tx_set_interface(struct rtl8189ftv_dev *rtl,
				struct ieee80211_vif *vif)
{
	u8 linktype;
	int ret;

	if (vif->type == NL80211_IFTYPE_STATION)
		linktype = RTL8189FTV_MSR_LINKTYPE_STATION;
	else if (vif->type == NL80211_IFTYPE_AP)
		linktype = RTL8189FTV_MSR_LINKTYPE_AP;
	else
		return -EOPNOTSUPP;

	if (rtl->vif && rtl->vif != vif)
		return -EBUSY;

	ret = rtl8189ftv_tx_set_linktype(rtl, linktype);
	if (ret)
		return ret;

	ret = rtl8189ftv_tx_set_mac_addr(rtl, vif->addr);
	if (ret)
		return ret;

	if (vif->type == NL80211_IFTYPE_AP) {
		ret = rtl8189ftv_tx_init_ap_regs(rtl);
		if (ret)
			return ret;
	}

	ether_addr_copy(rtl->mac_addr, vif->addr);
	rtl->vif = vif;
	rtl->slot_time = 20;
	rtl->ht_associated = false;
	return 0;
}

void rtl8189ftv_tx_clear_interface(struct rtl8189ftv_dev *rtl,
				   struct ieee80211_vif *vif)
{
	if (rtl->vif != vif)
		return;

	if (vif->type == NL80211_IFTYPE_AP) {
		cancel_delayed_work_sync(&rtl->beacon_work);
		rtl8189ftv_tx_stop_beacon(rtl);
	}

	rtl8189ftv_tx_set_linktype(rtl, RTL8189FTV_MSR_LINKTYPE_NONE);
	rtl->vif = NULL;
	rtl->ht_associated = false;
	rtl->macid_map = 0;
	rtl->non_ht_sta_count = 0;
	WRITE_ONCE(rtl->sta_addr_valid, 0);
}

int rtl8189ftv_tx_bss_info(struct rtl8189ftv_dev *rtl,
			   struct ieee80211_vif *vif,
			   struct ieee80211_bss_conf *info, u64 changed)
{
	int ret;

	if (changed & BSS_CHANGED_BSSID) {
		const u8 *bssid = info->bssid;

		if (!bssid && vif->type == NL80211_IFTYPE_AP)
			bssid = vif->addr;
		if (!bssid)
			bssid = vif->cfg.ap_addr;

		if (bssid) {
			ret = rtl8189ftv_tx_set_bssid(rtl, bssid);
			if (ret)
				return ret;
		}
	}

	if (vif->type == NL80211_IFTYPE_AP) {
		if (changed & BSS_CHANGED_BEACON_INT) {
			ret = rtl8189ftv_sdio_write16(rtl,
						      RTL8189FTV_REG_BCN_INTERVAL,
						      info->beacon_int);
			if (ret)
				return ret;
		}

		if (changed & BSS_CHANGED_BEACON_ENABLED) {
			if (info->enable_beacon) {
				ret = rtl8189ftv_tx_start_beacon(rtl);
				if (ret)
					return ret;
				schedule_delayed_work(&rtl->beacon_work, 0);
			} else {
				cancel_delayed_work_sync(&rtl->beacon_work);
				ret = rtl8189ftv_tx_stop_beacon(rtl);
				if (ret)
					return ret;
			}
		}

		if ((changed & BSS_CHANGED_BEACON) && info->enable_beacon)
			schedule_delayed_work(&rtl->beacon_work, 0);
	}

	if (vif->type == NL80211_IFTYPE_STATION &&
	    (changed & BSS_CHANGED_ASSOC)) {
		if (vif->cfg.assoc) {
			struct ieee80211_sta *sta;
			u32 ramask = 0;
			bool ht = false;
			bool sgi = false;
			bool ht40 = false;
			bool sta_found = false;
			u8 rate_id = 0;

			if (is_valid_ether_addr(vif->cfg.ap_addr)) {
				ret = rtl8189ftv_tx_set_bssid(rtl,
							      vif->cfg.ap_addr);
				if (ret)
					return ret;
			}

			rcu_read_lock();
			sta = ieee80211_find_sta(vif, vif->cfg.ap_addr);
			if (sta) {
				sta_found = true;
				ramask = (sta->deflink.supp_rates[0] & 0xfff) |
					 ((u32)sta->deflink.ht_cap.mcs.rx_mask[0]
					  << 12);
				ht = sta->deflink.ht_cap.ht_supported;
				ht40 = ht &&
				       (sta->deflink.ht_cap.cap &
					IEEE80211_HT_CAP_SUP_WIDTH_20_40) &&
				       rtl8189ftv_tx_is_ht40(rtl);
				if (ht)
					sgi = sta->deflink.ht_cap.cap &
					      (ht40 ? IEEE80211_HT_CAP_SGI_40 :
						      IEEE80211_HT_CAP_SGI_20);
				if (ramask) {
					rate_id = rtl8189ftv_tx_rate_id(ramask, ht,
									ht40);
					ramask = rtl8189ftv_tx_ht_ramask(ramask, ht,
									 ht40);
					((struct rtl8189ftv_sta *)sta->drv_priv)->rate_id =
						rate_id;
				}
			}
			rcu_read_unlock();

			rtl->ht_associated = ht;
			if (rtl8189ftv_debug & RTL8189FTV_DEBUG_TX)
				dev_info(rtl->dev,
					 "assoc sta=%d bssid=%pM ramask=0x%08x ht=%d sgi=%d\n",
					 sta_found, vif->cfg.ap_addr, ramask, ht, sgi);
			if (ramask) {
				rtl->rate_id = rate_id;
				ret = rtl8189ftv_tx_h2c_rate_mask(rtl, 0,
								  rate_id,
								  ramask, sgi,
								  ht40);
				if (ret)
					dev_warn(rtl->dev,
						 "rate mask H2C failed: %d\n",
						 ret);
			}

			ret = rtl8189ftv_tx_h2c_media_status(rtl, 0,
							     RTL8189FTV_H2C_ROLE_AP,
							     true);
			if (ret)
				dev_warn(rtl->dev,
					 "media status H2C failed: %d\n", ret);

			ret = rtl8189ftv_sdio_write16(rtl,
						      RTL8189FTV_REG_BCN_PSR_RPT,
						      0xc000 | vif->cfg.aid);
			if (ret)
				return ret;
			rtl8189ftv_tx_stop_beacon(rtl);
			rtl8189ftv_tx_set_aifs(rtl, rtl->slot_time);
		} else {
			rtl->ht_associated = false;
			ret = rtl8189ftv_tx_h2c_media_status(rtl, 0,
							     RTL8189FTV_H2C_ROLE_AP,
							     false);
			if (ret)
				dev_warn(rtl->dev,
					 "media status H2C failed: %d\n", ret);
		}
	}

	if (changed & BSS_CHANGED_BASIC_RATES) {
		ret = rtl8189ftv_tx_set_basic_rates(rtl, info->basic_rates);
		if (ret)
			return ret;
	}

	if (changed & BSS_CHANGED_ERP_SLOT) {
		ret = rtl8189ftv_tx_set_slot_time(rtl, info->use_short_slot);
		if (ret)
			return ret;
	}

	if (changed & BSS_CHANGED_ERP_PREAMBLE) {
		ret = rtl8189ftv_tx_set_ack_preamble(rtl,
						     info->use_short_preamble);
		if (ret)
			return ret;
	}

	return 0;
}

int rtl8189ftv_tx_start_ap(struct rtl8189ftv_dev *rtl,
			   struct ieee80211_vif *vif,
			   struct ieee80211_bss_conf *info)
{
	const u8 *bssid = info->bssid;
	int ret;

	if (!bssid)
		bssid = vif->addr;

	ret = rtl8189ftv_tx_set_linktype(rtl, RTL8189FTV_MSR_LINKTYPE_AP);
	if (ret)
		return ret;
	ret = rtl8189ftv_tx_set_mac_addr(rtl, vif->addr);
	if (ret)
		return ret;
	ret = rtl8189ftv_tx_set_bssid(rtl, bssid);
	if (ret)
		return ret;
	ret = rtl8189ftv_sdio_write16(rtl, RTL8189FTV_REG_BCN_INTERVAL,
				      info->beacon_int);
	if (ret)
		return ret;

	rtl->slot_time = info->use_short_slot ? 9 : 20;
	rtl->ht_associated = false;

	ret = rtl8189ftv_tx_h2c_media_status(rtl, 0, 0, true);
	if (ret)
		dev_warn(rtl->dev, "AP media status H2C failed: %d\n", ret);

	return 0;
}

void rtl8189ftv_tx_stop_ap(struct rtl8189ftv_dev *rtl,
			   struct ieee80211_vif *vif)
{
	cancel_delayed_work_sync(&rtl->beacon_work);
	rtl8189ftv_tx_stop_beacon(rtl);
	rtl8189ftv_tx_h2c_media_status(rtl, 0, 0, false);
	rtl->ht_associated = false;
}

int rtl8189ftv_tx_set_tim(struct rtl8189ftv_dev *rtl)
{
	if (READ_ONCE(rtl->vif) &&
	    rtl->vif->type == NL80211_IFTYPE_AP)
		schedule_delayed_work(&rtl->beacon_work, 0);
	return 0;
}

int rtl8189ftv_tx_conf_tx(struct rtl8189ftv_dev *rtl, u16 queue,
			  const struct ieee80211_tx_queue_params *params)
{
	u32 reg;
	u32 val;
	u8 acm;
	u8 acm_bit;
	int ret;

	switch (queue) {
	case IEEE80211_AC_VO:
		reg = RTL8189FTV_REG_EDCA_VO_PARAM;
		acm_bit = RTL8189FTV_ACM_HW_CTRL_VO;
		break;
	case IEEE80211_AC_VI:
		reg = RTL8189FTV_REG_EDCA_VI_PARAM;
		acm_bit = RTL8189FTV_ACM_HW_CTRL_VI;
		break;
	case IEEE80211_AC_BE:
		reg = RTL8189FTV_REG_EDCA_BE_PARAM;
		acm_bit = RTL8189FTV_ACM_HW_CTRL_BE;
		break;
	case IEEE80211_AC_BK:
		reg = RTL8189FTV_REG_EDCA_BK_PARAM;
		acm_bit = RTL8189FTV_ACM_HW_CTRL_BK;
		break;
	default:
		return -EINVAL;
	}

	rtl->edca_aifsn[queue] = params->aifs;
	val = (u32)((params->aifs * (rtl->slot_time ? rtl->slot_time : 20) +
		     rtl8189ftv_tx_sifs(rtl)) & 0xffU) |
	      ((u32)fls(params->cw_min) << 8) |
	      ((u32)fls(params->cw_max) << 12) |
	      ((u32)params->txop << 16);
	ret = rtl8189ftv_sdio_write32(rtl, reg, val);
	if (ret)
		return ret;

	ret = rtl8189ftv_sdio_read8(rtl, RTL8189FTV_REG_ACM_HW_CTRL, &acm);
	if (ret)
		return ret;
	if (params->acm)
		acm |= acm_bit;
	else
		acm &= ~acm_bit;
	return rtl8189ftv_sdio_write8(rtl, RTL8189FTV_REG_ACM_HW_CTRL, acm);
}

static u8 rtl8189ftv_tx_alloc_macid(struct rtl8189ftv_dev *rtl)
{
	int i;

	for (i = 1; i < 16; i++) {
		if (!(rtl->macid_map & BIT(i))) {
			rtl->macid_map |= BIT(i);
			return i;
		}
	}
	return 0;
}

static void rtl8189ftv_tx_set_sta_addr(struct rtl8189ftv_dev *rtl, u8 macid,
					const u8 *addr)
{
	if (macid >= RTL8189FTV_STA_SLOTS)
		return;

	ether_addr_copy(rtl->sta_addr[macid], addr);
	WRITE_ONCE(rtl->sta_addr_valid,
		   READ_ONCE(rtl->sta_addr_valid) | BIT(macid));
}

static void rtl8189ftv_tx_clear_sta_addr(struct rtl8189ftv_dev *rtl,
					 u8 macid)
{
	if (macid >= RTL8189FTV_STA_SLOTS)
		return;

	WRITE_ONCE(rtl->sta_addr_valid,
		   READ_ONCE(rtl->sta_addr_valid) & ~BIT(macid));
}

int rtl8189ftv_tx_sta_add(struct rtl8189ftv_dev *rtl,
			  struct ieee80211_vif *vif,
			  struct ieee80211_sta *sta)
{
	struct rtl8189ftv_sta *sta_info =
		(struct rtl8189ftv_sta *)sta->drv_priv;

	sta_info->tid_tx_operational = 0;
	sta_info->non_ht_counted = false;
	if (vif->type == NL80211_IFTYPE_STATION) {
		sta_info->macid = 0;
		sta_info->rate_id = rtl->rate_id;
		rtl8189ftv_tx_set_sta_addr(rtl, 0, sta->addr);
		return 0;
	}

	sta_info->macid = rtl8189ftv_tx_alloc_macid(rtl);
	if (!sta_info->macid)
		return -ENOSPC;
	rtl8189ftv_tx_set_sta_addr(rtl, sta_info->macid, sta->addr);
	return 0;
}

int rtl8189ftv_tx_sta_config(struct rtl8189ftv_dev *rtl,
			     struct ieee80211_vif *vif,
			     struct ieee80211_sta *sta, u16 state)
{
	struct rtl8189ftv_sta *sta_info =
		(struct rtl8189ftv_sta *)sta->drv_priv;
	struct ieee80211_sta_ht_cap *ht_cap = &sta->deflink.ht_cap;
	u32 ramask;
	bool ht40, sgi = false;
	u8 rate_id;
	int ret;

	if (vif->type != NL80211_IFTYPE_AP || !sta_info->macid)
		return 0;
	if (state != IEEE80211_STA_ASSOC && state != IEEE80211_STA_AUTHORIZED)
		return 0;

	if (!ht_cap->ht_supported && !sta_info->non_ht_counted) {
		sta_info->non_ht_counted = true;
		rtl->non_ht_sta_count++;
	}

	ramask = sta->deflink.supp_rates[0] & 0xfff;
	ht40 = ht_cap->ht_supported &&
	       (ht_cap->cap & IEEE80211_HT_CAP_SUP_WIDTH_20_40) &&
	       rtl8189ftv_tx_is_ht40(rtl);
	if (ht_cap->ht_supported) {
		ramask |= (u32)ht_cap->mcs.rx_mask[0] << 12;
		sgi = ht_cap->cap & (ht40 ? IEEE80211_HT_CAP_SGI_40 :
					    IEEE80211_HT_CAP_SGI_20);
	}
	rate_id = rtl8189ftv_tx_rate_id(ramask, ht_cap->ht_supported, ht40);
	ramask = rtl8189ftv_tx_ht_ramask(ramask, ht_cap->ht_supported, ht40);
	sta_info->rate_id = rate_id;

	ret = rtl8189ftv_tx_h2c_media_status(rtl, sta_info->macid,
					     RTL8189FTV_H2C_ROLE_STA, true);
	if (ret)
		dev_warn(rtl->dev, "STA media status H2C failed: %d\n", ret);
	ret = rtl8189ftv_tx_h2c_rate_mask(rtl, sta_info->macid, rate_id,
					  ramask, sgi, ht40);
	if (ret)
		dev_warn(rtl->dev, "MACID rate mask H2C failed: %d\n", ret);
	return 0;
}

int rtl8189ftv_tx_sta_remove(struct rtl8189ftv_dev *rtl,
			     struct ieee80211_vif *vif,
			     struct ieee80211_sta *sta)
{
	struct rtl8189ftv_sta *sta_info =
		(struct rtl8189ftv_sta *)sta->drv_priv;

	if (sta_info->non_ht_counted) {
		sta_info->non_ht_counted = false;
		if (rtl->non_ht_sta_count)
			rtl->non_ht_sta_count--;
	}
	rtl8189ftv_tx_clear_sta_addr(rtl, sta_info->macid);
	if (sta_info->macid) {
		rtl8189ftv_tx_h2c_media_status(rtl, sta_info->macid, 0, false);
		rtl->macid_map &= ~BIT(sta_info->macid);
	}
	sta_info->macid = 0;
	sta_info->rate_id = 0;
	sta_info->tid_tx_operational = 0;
	return 0;
}

int rtl8189ftv_tx_ampdu_action(struct rtl8189ftv_dev *rtl,
			       struct ieee80211_vif *vif,
			       struct ieee80211_ampdu_params *params)
{
	struct ieee80211_sta *sta = params->sta;
	struct rtl8189ftv_sta *sta_info;
	u8 tid = params->tid;
	int ret;

	if (!sta || tid >= IEEE80211_NUM_TIDS)
		return -EINVAL;

	sta_info = (struct rtl8189ftv_sta *)sta->drv_priv;

	switch (params->action) {
	case IEEE80211_AMPDU_TX_START: {
		u8 factor = sta->deflink.ht_cap.ampdu_factor;
		u8 density = sta->deflink.ht_cap.ampdu_density & 0x7;
		u32 max_len = factor < 2 ? ((0x2000U << factor) - 1) :
					  0x7fffU;
		u8 val8;

		if (!sta->deflink.ht_cap.ht_supported)
			return -EINVAL;

		ret = rtl8189ftv_sdio_write32(rtl,
					      RTL8189FTV_REG_AMPDU_MAX_LENGTH,
					      max_len);
		if (ret)
			return ret;
		ret = rtl8189ftv_sdio_read8(rtl,
					    RTL8189FTV_REG_AMPDU_MIN_SPACE,
					    &val8);
		if (ret)
			return ret;
		val8 = (val8 & ~0x7) | density;
		ret = rtl8189ftv_sdio_write8(rtl,
					     RTL8189FTV_REG_AMPDU_MIN_SPACE,
					     val8);
		if (ret)
			return ret;
		if (rtl8189ftv_debug & RTL8189FTV_DEBUG_TX)
			dev_info(rtl->dev,
				 "ampdu start sta=%pM tid=%u factor=%u density=%u max_len=0x%x\n",
				 sta->addr, tid, factor, density, max_len);
		return IEEE80211_AMPDU_TX_START_IMMEDIATE;
	}
	case IEEE80211_AMPDU_TX_OPERATIONAL:
		set_bit(tid, &sta_info->tid_tx_operational);
		return 0;
	case IEEE80211_AMPDU_TX_STOP_CONT:
		clear_bit(tid, &sta_info->tid_tx_operational);
		ieee80211_stop_tx_ba_cb_irqsafe(vif, sta->addr, tid);
		return 0;
	case IEEE80211_AMPDU_TX_STOP_FLUSH:
	case IEEE80211_AMPDU_TX_STOP_FLUSH_CONT:
		clear_bit(tid, &sta_info->tid_tx_operational);
		return 0;
	case IEEE80211_AMPDU_RX_START:
	case IEEE80211_AMPDU_RX_STOP:
	default:
		return 0;
	}
}

int rtl8189ftv_tx_init(struct rtl8189ftv_dev *rtl)
{
	rtl->tx_buf = kmalloc(RTL8189FTV_TX_BUF_SIZE, GFP_KERNEL);
	if (!rtl->tx_buf)
		return -ENOMEM;
	rtl->tx_buf_len = RTL8189FTV_TX_BUF_SIZE;

	skb_queue_head_init(&rtl->tx_pending);
	INIT_DELAYED_WORK(&rtl->tx_work, rtl8189ftv_tx_work);
	INIT_DELAYED_WORK(&rtl->beacon_work, rtl8189ftv_tx_beacon_work);
	INIT_DELAYED_WORK(&rtl->tx_report_work, rtl8189ftv_tx_report_work);
	mutex_init(&rtl->h2c_mutex);
	spin_lock_init(&rtl->tx_report_lock);
	atomic_set(&rtl->tx_report_seq, 0);
	rtl->tx_sample_ns = 0;
	memset(rtl->tx_report_slots, 0, sizeof(rtl->tx_report_slots));

	rtl->tx_enabled = false;
	rtl->tx_flags = 0;
	rtl->h2c_next_mbox = 0;
	rtl->tx_oqt_free = 0;
	rtl->tx_pub_pg = 0;
	memset(rtl->tx_free_pg, 0, sizeof(rtl->tx_free_pg));
	rtl->slot_time = 20;
	rtl->rts_threshold = (u32)-1;
	rtl->macid_map = 0;
	rtl->non_ht_sta_count = 0;
	rtl->sta_addr_valid = 0;
	memset(rtl->sta_addr, 0, sizeof(rtl->sta_addr));
	rtl->ht_associated = false;
	memset(rtl->bssid, 0, sizeof(rtl->bssid));
	rtl->vif = NULL;
	rtl->tx_packets = 0;
	rtl->tx_bytes = 0;
	rtl->tx_dropped = 0;
	rtl->tx_errors = 0;
	rtl->tx_batches = 0;
	rtl->tx_ampdu_frames = 0;
	rtl->tx_credit_waits = 0;
	rtl->tx_credit_retries = 0;
	rtl->tx_report_frames = 0;
	rtl->tx_report_events = 0;
	rtl->rate_id = 3;
	rtl->tx_report_failures = 0;
	rtl->tx_report_timeouts = 0;
	rtl->tx_report_unmatched = 0;
	rtl->tx_report_no_slot = 0;
	return 0;
}

void rtl8189ftv_tx_cleanup(struct rtl8189ftv_dev *rtl)
{
	struct sk_buff *skb;

	WRITE_ONCE(rtl->tx_enabled, false);
	cancel_delayed_work_sync(&rtl->beacon_work);
	cancel_delayed_work_sync(&rtl->tx_work);
	cancel_delayed_work_sync(&rtl->tx_report_work);
	rtl8189ftv_tx_report_flush(rtl, false);

	while ((skb = skb_dequeue(&rtl->tx_pending)))
		ieee80211_free_txskb(rtl->hw, skb);

	kfree(rtl->tx_buf);
	rtl->tx_buf = NULL;
	rtl->tx_buf_len = 0;
	mutex_destroy(&rtl->h2c_mutex);
}

void rtl8189ftv_tx_start(struct rtl8189ftv_dev *rtl)
{
	int ret;

	ret = rtl8189ftv_tx_refresh_pages(rtl);
	if (ret)
		dev_warn(rtl->dev, "failed to read TX free pages: %d\n", ret);
	ret = rtl8189ftv_tx_refresh_oqt(rtl);
	if (ret)
		dev_warn(rtl->dev, "failed to read TX OQT free: %d\n", ret);

	WRITE_ONCE(rtl->tx_enabled, true);
	if (!skb_queue_empty(&rtl->tx_pending))
		mod_delayed_work(rtl->wq, &rtl->tx_work, 0);
}

void rtl8189ftv_tx_report_c2h(struct rtl8189ftv_dev *rtl, const u8 *data,
			      u16 len)
{
	struct sk_buff *skb = NULL;
	const u8 *payload;
	u16 plen, report_id = 0, ampdu_len = 0;
	bool fail = false;
	unsigned long flags;
	int i;

	if (len < 2)
		return;

	payload = data + 2;
	plen = len - 2;

	if (data[0] != RTL8189FTV_C2H_CCX_TX_RPT || plen < 8) {
		if (rtl8189ftv_debug & RTL8189FTV_DEBUG_TXREPORT)
			print_hex_dump(KERN_INFO, "rtl8189ftv c2h: ",
				       DUMP_PREFIX_NONE, 16, 1, data,
				       min_t(u16, len, 64), false);
		return;
	}

	/*
	 * C2H_CCX_TX_RPT payload: byte0 flags (bit6 life/bit7 retry
	 * over), byte6 echoes the low 8 bits of SW_DEFINE (vendor
	 * CCX_FwC2HTxRpt_8188f only reads payload[6]).
	 */
	report_id = payload[6];
	fail = payload[0] & (BIT(6) | BIT(7));

	spin_lock_irqsave(&rtl->tx_report_lock, flags);
	for (i = 0; i < RTL8189FTV_TX_REPORT_SLOTS; i++) {
		if (rtl->tx_report_slots[i].skb &&
		    rtl->tx_report_slots[i].id == report_id) {
			skb = rtl->tx_report_slots[i].skb;
			ampdu_len = rtl->tx_report_slots[i].ampdu_len;
			rtl->tx_report_slots[i].skb = NULL;
			break;
		}
	}
	/*
	 * Firmware does not always echo the latest SW_DEFINE value (vendor's
	 * CCX handler ignores seq_no and assumes a single outstanding packet).
	 * Fall back to the oldest pending request so management frames still
	 * get their ACK status when the echoed byte lags or is reused.
	 */
	if (!skb) {
		int oldest = -1;

		for (i = 0; i < RTL8189FTV_TX_REPORT_SLOTS; i++) {
			if (!rtl->tx_report_slots[i].skb)
				continue;
			if (oldest < 0 ||
			    time_before(rtl->tx_report_slots[i].deadline,
					rtl->tx_report_slots[oldest].deadline))
				oldest = i;
		}
		if (oldest >= 0) {
			skb = rtl->tx_report_slots[oldest].skb;
			ampdu_len = rtl->tx_report_slots[oldest].ampdu_len;
			rtl->tx_report_slots[oldest].skb = NULL;
		}
	}
	if (skb) {
		rtl->tx_report_events++;
		if (fail)
			rtl->tx_report_failures++;
	} else {
		rtl->tx_report_unmatched++;
	}
	spin_unlock_irqrestore(&rtl->tx_report_lock, flags);

	if (rtl8189ftv_debug & RTL8189FTV_DEBUG_TXREPORT)
		dev_info(rtl->dev,
			 "tx report id=0x%03x fail=%u matched=%u\n",
			 report_id, fail, !!skb);

	if (skb)
		rtl8189ftv_tx_complete_ex(rtl, skb, !fail, ampdu_len);
}

void rtl8189ftv_tx_stop(struct rtl8189ftv_dev *rtl)
{
	struct sk_buff *skb;

	dev_info(rtl->dev,
		 "tx stop: pkts=%lu bytes=%lu batches=%lu ampdu=%lu waits=%lu retries=%lu drop=%lu err=%lu\n",
		 rtl->tx_packets, rtl->tx_bytes, rtl->tx_batches,
		 rtl->tx_ampdu_frames, rtl->tx_credit_waits,
		 rtl->tx_credit_retries, rtl->tx_dropped, rtl->tx_errors);
	if (rtl8189ftv_debug & RTL8189FTV_DEBUG_TXREPORT)
		dev_info(rtl->dev,
			 "tx report: frames=%lu events=%lu fail=%lu timeouts=%lu unmatched=%lu no_slot=%lu\n",
			 rtl->tx_report_frames, rtl->tx_report_events,
			 rtl->tx_report_failures, rtl->tx_report_timeouts,
			 rtl->tx_report_unmatched, rtl->tx_report_no_slot);

	WRITE_ONCE(rtl->tx_enabled, false);
	cancel_delayed_work_sync(&rtl->beacon_work);
	cancel_delayed_work_sync(&rtl->tx_work);
	cancel_delayed_work_sync(&rtl->tx_report_work);
	rtl8189ftv_tx_report_flush(rtl, true);

	while ((skb = skb_dequeue(&rtl->tx_pending)))
		rtl8189ftv_tx_complete(rtl, skb, false);

	if (test_and_clear_bit(RTL8189FTV_TX_QUEUES_STOPPED, &rtl->tx_flags))
		ieee80211_wake_queues(rtl->hw);
}
