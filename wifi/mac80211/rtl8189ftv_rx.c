// SPDX-License-Identifier: GPL-2.0
#include <linux/etherdevice.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/skbuff.h>
#include <linux/slab.h>
#include <linux/mmc/sdio_func.h>
#include <net/mac80211.h>

#include "rtl8189ftv.h"
#include "rtl8189ftv_sdio.h"
#include "rtl8189ftv_rx.h"

#define RTL8189FTV_RX_MAX_FRAME_LEN	(IEEE80211_MAX_MPDU_LEN_HT_7935 + 64)
#include "rtl8189ftv_tx.h"

#define RTL8189FTV_REG_TRXDMA_CTRL		0x010c
#define RTL8189FTV_REG_RXDMA_AGG_PG_TH		0x0280
#define RTL8189FTV_REG_RXDMA_MODE_CTRL		0x0290
#define RTL8189FTV_REG_RCR			0x0608
#define RTL8189FTV_REG_MAR			0x0620
#define RTL8189FTV_REG_RXFLTMAP0		0x06a0
#define RTL8189FTV_REG_RXFLTMAP1		0x06a2
#define RTL8189FTV_REG_RXFLTMAP2		0x06a4
#define RTL8189FTV_REG_C2HEVT_CLEAR		0x01af

#define RTL8189FTV_SDIO_REG_HIMR		0x0014
#define RTL8189FTV_SDIO_REG_HISR		0x0018
#define RTL8189FTV_SDIO_REG_RX0_REQ_LEN		0x001c

#define RTL8189FTV_RCR_ACCEPT_AP		BIT(0)
#define RTL8189FTV_RCR_ACCEPT_PHYS_MATCH	BIT(1)
#define RTL8189FTV_RCR_ACCEPT_MCAST		BIT(2)
#define RTL8189FTV_RCR_ACCEPT_BCAST		BIT(3)
#define RTL8189FTV_RCR_ACCEPT_ADDR3		BIT(4)
#define RTL8189FTV_RCR_ACCEPT_PM		BIT(5)
#define RTL8189FTV_RCR_CHECK_BSSID_MATCH	BIT(6)
#define RTL8189FTV_RCR_CHECK_BSSID_BEACON	BIT(7)
#define RTL8189FTV_RCR_ACCEPT_CRC32		BIT(8)
#define RTL8189FTV_RCR_ACCEPT_DATA_FRAME	BIT(11)
#define RTL8189FTV_RCR_ACCEPT_CTRL_FRAME	BIT(12)
#define RTL8189FTV_RCR_ACCEPT_MGMT_FRAME	BIT(13)
#define RTL8189FTV_RCR_HTC_LOC_CTRL		BIT(14)
#define RTL8189FTV_RCR_APPEND_PHYSTAT		BIT(28)
#define RTL8189FTV_RCR_APPEND_ICV		BIT(29)
#define RTL8189FTV_RCR_APPEND_MIC		BIT(30)

#define RTL8189FTV_RXDMA_AGG_EN			BIT(2)
#define RTL8189FTV_RXDMA_AGG_MODE_EN		BIT(1)

#define RTL8189FTV_SDIO_HIMR_RX_REQUEST		BIT(0)
#define RTL8189FTV_SDIO_HISR_RX_REQUEST		BIT(0)
#define RTL8189FTV_SDIO_HISR_RXERR		BIT(3)
#define RTL8189FTV_SDIO_HISR_RXFOVW		BIT(5)
#define RTL8189FTV_SDIO_HISR_CLEAR_MASK		(BIT(2) | BIT(3) | BIT(4) | \
						 BIT(5) | BIT(6) | BIT(7) | \
						 BIT(17) | BIT(18) | BIT(19) | \
						 BIT(20) | BIT(21) | BIT(22) | \
						 BIT(23) | BIT(24))

#define RTL8189FTV_RX_DESC_SIZE			24
#define RTL8189FTV_RXFLTMAP1_BAR		BIT(8)

struct rtl8189ftv_rx_desc {
	u16 pkt_len;
	bool crc_err;
	bool icv_err;
	u8 drvinfo_sz;
	u8 security;
	bool qos;
	u8 shift;
	bool phy_stats;
	bool swdec;
	bool rpt_sel;
	u8 rxmcs;
	u8 bw;
	bool splcp;
	bool amsdu;
	bool mdata;
	bool mfrag;
	u16 seq;
	u8 frag;
	u32 tsfl;
};

static u32 rtl8189ftv_rx_le32(const void *data)
{
	const u8 *p = data;

	return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) |
	       ((u32)p[3] << 24);
}

static u16 rtl8189ftv_rx_le16(const void *data)
{
	const u8 *p = data;

	return (u16)p[0] | ((u16)p[1] << 8);
}

static void rtl8189ftv_rx_store_le32(void *data, u32 val)
{
	u8 *p = data;

	p[0] = val & 0xff;
	p[1] = (val >> 8) & 0xff;
	p[2] = (val >> 16) & 0xff;
	p[3] = (val >> 24) & 0xff;
}

static int rtl8189ftv_rx_read_hisr(struct rtl8189ftv_dev *rtl, u32 *hisr)
{
	u8 raw[4];
	int ret;

	ret = rtl8189ftv_sdio_local_read(rtl, RTL8189FTV_SDIO_REG_HISR,
					 raw, sizeof(raw));
	if (ret)
		return ret;

	*hisr = rtl8189ftv_rx_le32(raw);
	return 0;
}

static int rtl8189ftv_rx_clear_hisr(struct rtl8189ftv_dev *rtl, u32 bits)
{
	u8 raw[4];

	rtl8189ftv_rx_store_le32(raw, bits);
	return rtl8189ftv_sdio_local_write(rtl, RTL8189FTV_SDIO_REG_HISR,
					   raw, sizeof(raw));
}

static bool rtl8189ftv_rx_cck_rssi(u8 cck_agc_rpt, s8 *rssi)
{
	u8 lna_idx = (cck_agc_rpt >> 5) & 0x7;
	u8 vga_idx = cck_agc_rpt & 0x1f;
	int rx_pwr;

	switch (lna_idx) {
	case 7:
		rx_pwr = vga_idx <= 27 ? -100 + 2 * (27 - vga_idx) : -100;
		break;
	case 5:
		rx_pwr = -74 + 2 * (21 - vga_idx);
		break;
	case 3:
		rx_pwr = -60 + 2 * (20 - vga_idx);
		break;
	case 1:
		rx_pwr = -44 + 2 * (19 - vga_idx);
		break;
	default:
		return false;
	}

	*rssi = clamp_t(int, rx_pwr, -128, 127);
	return true;
}

static void rtl8189ftv_rx_parse_desc(const u8 *p,
				     struct rtl8189ftv_rx_desc *desc)
{
	u32 dw0 = rtl8189ftv_rx_le32(p);
	u32 dw1 = rtl8189ftv_rx_le32(p + 4);
	u32 dw2 = rtl8189ftv_rx_le32(p + 8);
	u32 dw3 = rtl8189ftv_rx_le32(p + 12);
	u32 dw4 = rtl8189ftv_rx_le32(p + 16);
	u32 dw5 = rtl8189ftv_rx_le32(p + 20);

	desc->pkt_len = dw0 & 0x3fff;
	desc->rpt_sel = (dw2 >> 28) & 1;
	if (desc->rpt_sel) {
		/* C2H descriptors only carry the payload length. */
		desc->drvinfo_sz = 0;
		desc->shift = 0;
		return;
	}
	desc->crc_err = (dw0 >> 14) & 1;
	desc->icv_err = (dw0 >> 15) & 1;
	desc->drvinfo_sz = ((dw0 >> 16) & 0xf) * 8;
	desc->security = (dw0 >> 20) & 0x7;
	desc->qos = (dw0 >> 23) & 1;
	desc->shift = (dw0 >> 24) & 0x3;
	desc->phy_stats = (dw0 >> 26) & 1;
	desc->swdec = (dw0 >> 27) & 1;
	desc->amsdu = (dw1 >> 13) & 1;
	desc->mdata = (dw1 >> 26) & 1;
	desc->mfrag = (dw1 >> 27) & 1;
	desc->seq = dw2 & 0xfff;
	desc->frag = (dw2 >> 12) & 0xf;
	desc->rxmcs = dw3 & 0x7f;
	desc->splcp = dw4 & 1;
	desc->bw = (dw4 >> 4) & 0x3;
	desc->tsfl = dw5;
}

static int rtl8189ftv_rx_rate_to_status(struct rtl8189ftv_rx_desc *desc,
					struct ieee80211_rx_status *status)
{
	if (desc->rxmcs >= 12 && desc->rxmcs <= 19) {
		status->encoding = RX_ENC_HT;
		status->rate_idx = desc->rxmcs - 12;
	} else if (desc->rxmcs <= 11) {
		status->encoding = RX_ENC_LEGACY;
		status->rate_idx = desc->rxmcs;
	} else {
		return -EINVAL;
	}

	status->bw = desc->bw == 1 ? RATE_INFO_BW_40 : RATE_INFO_BW_20;
	return 0;
}

static void rtl8189ftv_rx_submit_frame(struct rtl8189ftv_dev *rtl,
				       const u8 *drv_info,
				       struct rtl8189ftv_rx_desc *desc,
				       const u8 *payload, u16 pkt_len)
{
	struct ieee80211_rx_status *status;
	struct ieee80211_channel *chan;
	struct sk_buff *skb;

	if (pkt_len < 14 || pkt_len > RTL8189FTV_RX_MAX_FRAME_LEN) {
		rtl->rx_dropped++;
		rtl->rx_bad_len++;
		return;
	}

	skb = dev_alloc_skb(pkt_len);
	if (!skb) {
		rtl->rx_dropped++;
		return;
	}

	skb_put_data(skb, payload, pkt_len);
	status = IEEE80211_SKB_RXCB(skb);
	memset(status, 0, sizeof(*status));

	if (rtl8189ftv_rx_rate_to_status(desc, status)) {
		dev_kfree_skb_any(skb);
		rtl->rx_dropped++;
		rtl->rx_bad_rate++;
		return;
	}

	if (desc->splcp) {
		if (status->encoding == RX_ENC_HT)
			status->enc_flags |= RX_ENC_FLAG_SHORT_GI;
		else if (status->encoding == RX_ENC_LEGACY &&
			 status->rate_idx <= 3)
			status->enc_flags |= RX_ENC_FLAG_SHORTPRE;
	}

	/*
	 * Only the first MPDU of an A-MPDU carries PHY status; later subframes
	 * have phy_stats cleared and must not overwrite the station signal.
	 */
	if (desc->phy_stats && desc->drvinfo_sz >= 28) {
		s8 rssi;
		bool valid;

		if (drv_info[27] & BIT(1))
			status->enc_flags |= RX_ENC_FLAG_SHORT_GI;

		if (desc->rxmcs < 4) {
			valid = rtl8189ftv_rx_cck_rssi(drv_info[5], &rssi);
		} else {
			rssi = (drv_info[4] >> 1) - 110;
			valid = true;
		}
		if (valid)
			status->signal = rssi;
		else
			status->flag |= RX_FLAG_NO_SIGNAL_VAL;
	} else {
		status->flag |= RX_FLAG_NO_SIGNAL_VAL;
	}

	status->mactime = desc->tsfl;
	status->flag |= RX_FLAG_MACTIME_START;

	if (!desc->swdec && desc->security)
		status->flag |= RX_FLAG_DECRYPTED;

	chan = rtl->hw->conf.chandef.chan;
	if (chan) {
		status->freq = chan->center_freq;
		status->band = chan->band;
	} else {
		unsigned int ch = rtl->current_channel ? rtl->current_channel : 1;

		status->band = NL80211_BAND_2GHZ;
		status->freq = 2412 + 5 * (ch - 1);
	}

	rtl->rx_packets++;
	if (rtl8189ftv_debug & RTL8189FTV_DEBUG_RX)
		dev_info(rtl->dev,
			 "rx frame len=%u rate=0x%02x bw=%u signal=%d%s\n",
			 pkt_len, desc->rxmcs, desc->bw, status->signal,
			 (status->flag & RX_FLAG_NO_SIGNAL_VAL) ?
			 " (no phy status)" : "");

	ieee80211_rx_irqsafe(rtl->hw, skb);
}

static void rtl8189ftv_rx_process_buffer(struct rtl8189ftv_dev *rtl,
					 u32 total_len)
{
	u32 offset = 0;

	while (offset + RTL8189FTV_RX_DESC_SIZE <= total_len) {
		const u8 *pkt = rtl->rx_buf + offset;
		struct rtl8189ftv_rx_desc desc = {};
		u32 pkt_offset;

		rtl8189ftv_rx_parse_desc(pkt, &desc);

		pkt_offset = RTL8189FTV_RX_DESC_SIZE + desc.drvinfo_sz +
			     desc.shift + desc.pkt_len;
		if (!desc.pkt_len || pkt_offset > total_len - offset) {
			if (rtl8189ftv_debug & RTL8189FTV_DEBUG_RX)
				dev_info(rtl->dev,
					 "rx invalid packet: len=%u desc_offset=%u of %u\n",
					 desc.pkt_len, pkt_offset,
					 total_len - offset);
			rtl->rx_dropped++;
			rtl->rx_invalid++;
			break;
		}

		if (desc.rpt_sel) {
			const u8 *c2h = pkt + RTL8189FTV_RX_DESC_SIZE +
					desc.drvinfo_sz + desc.shift;

			rtl->rx_c2h++;
			if (rtl8189ftv_debug & RTL8189FTV_DEBUG_RX)
				dev_info(rtl->dev,
					 "rx C2H packet len=%u\n",
					 desc.pkt_len);
			rtl8189ftv_tx_report_c2h(rtl, c2h, desc.pkt_len);
			goto next;
		}

		if (desc.crc_err || desc.icv_err) {
			rtl->rx_dropped++;
			if (desc.crc_err)
				rtl->rx_crc_err++;
			if (desc.icv_err)
				rtl->rx_icv_err++;
			if (rtl8189ftv_debug & RTL8189FTV_DEBUG_RX)
				dev_info(rtl->dev,
					 "rx drop len=%u crc_err=%d icv_err=%d\n",
					 desc.pkt_len, desc.crc_err,
					 desc.icv_err);
			goto next;
		}

		rtl8189ftv_rx_submit_frame(rtl, pkt + RTL8189FTV_RX_DESC_SIZE,
					   &desc,
					   pkt + RTL8189FTV_RX_DESC_SIZE +
					   desc.drvinfo_sz + desc.shift,
					   desc.pkt_len);

next:
		offset += round_up(pkt_offset, 8);
	}
}

static int rtl8189ftv_rx_read_request_len(struct rtl8189ftv_dev *rtl,
					  u16 *len)
{
	u8 raw[4];
	int ret;

	/* One 32-bit CMD53 instead of two/three CMD52 byte reads. */
	ret = rtl8189ftv_sdio_local_read(rtl,
					 RTL8189FTV_SDIO_REG_RX0_REQ_LEN,
					 raw, sizeof(raw));
	if (ret)
		return ret;

	*len = rtl8189ftv_rx_le16(raw);
	return 0;
}

static int rtl8189ftv_rx_set_himr(struct rtl8189ftv_dev *rtl, u32 himr)
{
	u8 raw[4];

	rtl8189ftv_rx_store_le32(raw, himr);
	return rtl8189ftv_sdio_local_write(rtl,
					   RTL8189FTV_SDIO_REG_HIMR,
					   raw, sizeof(raw));
}

static void rtl8189ftv_rx_work(struct work_struct *work)
{
	struct rtl8189ftv_dev *rtl = container_of(work,
						  struct rtl8189ftv_dev,
						  rx_work);
	int ret;
	int i;

	for (i = 0; i < 256; i++) {
		u16 req_len;

		if (!READ_ONCE(rtl->rx_enabled))
			break;

		ret = rtl8189ftv_rx_read_request_len(rtl, &req_len);
		if (ret)
			break;

		if (!req_len)
			break;

		if (req_len > RTL8189FTV_RX_DMA_SIZE - 0x200) {
			dev_warn_ratelimited(rtl->dev,
					     "RX request length too large: %u\n",
					     req_len);
			rtl->rx_errors++;
			break;
		}

		ret = rtl8189ftv_sdio_read_rx_fifo(rtl, rtl->rx_fifo_seq++,
						   rtl->rx_buf, req_len);
		if (ret) {
			rtl->rx_errors++;
			break;
		}

		if (rtl8189ftv_debug & RTL8189FTV_DEBUG_RX)
			dev_info(rtl->dev,
				 "rx fifo: req_len=%u\n", req_len);

		rtl8189ftv_rx_process_buffer(rtl, req_len);
	}

	if (i == 256) {
		dev_warn_ratelimited(rtl->dev, "RX drain budget exhausted\n");
		if (READ_ONCE(rtl->rx_enabled))
			queue_work(rtl->wq, &rtl->rx_work);
	}

	if (READ_ONCE(rtl->rx_enabled)) {
		ret = rtl8189ftv_rx_set_himr(rtl,
					     RTL8189FTV_SDIO_HIMR_RX_REQUEST);
		if (ret)
			dev_err_ratelimited(rtl->dev,
					    "failed to unmask SDIO RX interrupt: %d\n",
					    ret);
	}
}

static void rtl8189ftv_rx_irq(struct sdio_func *func)
{
	struct rtl8189ftv_dev *rtl = sdio_get_drvdata(func);
	/* HISR followed by RX0_REQ_LEN, both in the local register space. */
	u8 raw[8];
	u32 hisr;
	int ret;

	if (!rtl || !READ_ONCE(rtl->rx_enabled))
		return;

	/* The SDIO core calls this handler with the host already claimed. */
	ret = sdio_memcpy_fromio(rtl->func, raw, RTL8189FTV_SDIO_REG_HISR,
				 sizeof(raw));
	if (ret)
		return;

	hisr = rtl8189ftv_rx_le32(raw);
	if (hisr & RTL8189FTV_SDIO_HISR_CLEAR_MASK) {
		u32 clear = hisr & RTL8189FTV_SDIO_HISR_CLEAR_MASK;
		u8 clear_raw[4];

		rtl8189ftv_rx_store_le32(clear_raw, clear);
		ret = sdio_memcpy_toio(rtl->func, RTL8189FTV_SDIO_REG_HISR,
				       clear_raw, sizeof(clear_raw));
		if (ret)
			return;
		if (hisr & (RTL8189FTV_SDIO_HISR_RXERR |
			    RTL8189FTV_SDIO_HISR_RXFOVW))
			rtl->rx_errors++;
	}

	if (rtl8189ftv_debug & RTL8189FTV_DEBUG_IRQ)
		dev_info(rtl->dev, "sdio irq: HISR=0x%08x len=%u\n",
			 hisr, rtl8189ftv_rx_le16(raw + 4));

	if (!(hisr & RTL8189FTV_SDIO_HISR_RX_REQUEST) &&
	    !rtl8189ftv_rx_le16(raw + 4))
		return;

	/*
	 * Mask RX_REQUEST while the FIFO is drained by rx_work. Otherwise
	 * the card keeps DAT1 asserted and ksdioirqd spins on the interrupt.
	 */
	sdio_writeb(rtl->func, 0, RTL8189FTV_SDIO_REG_HIMR, &ret);
	if (ret)
		return;

	queue_work(rtl->wq, &rtl->rx_work);
}

static int rtl8189ftv_rx_hw_init(struct rtl8189ftv_dev *rtl)
{
	u8 val8;
	u32 val32;
	int ret;

	ret = rtl8189ftv_rx_set_himr(rtl, 0);
	if (ret)
		return ret;

	ret = rtl8189ftv_rx_read_hisr(rtl, &val32);
	if (ret)
		return ret;
	val32 &= RTL8189FTV_SDIO_HISR_CLEAR_MASK;
	if (val32) {
		ret = rtl8189ftv_rx_clear_hisr(rtl, val32);
		if (ret)
			return ret;
	}

	rtl->rcr = RTL8189FTV_RCR_ACCEPT_PHYS_MATCH |
		   RTL8189FTV_RCR_ACCEPT_MCAST |
		   RTL8189FTV_RCR_ACCEPT_BCAST |
		   RTL8189FTV_RCR_ACCEPT_ADDR3 |
		   RTL8189FTV_RCR_ACCEPT_PM |
		   RTL8189FTV_RCR_ACCEPT_MGMT_FRAME |
		   RTL8189FTV_RCR_ACCEPT_DATA_FRAME |
		   RTL8189FTV_RCR_HTC_LOC_CTRL |
		   RTL8189FTV_RCR_APPEND_PHYSTAT |
		   RTL8189FTV_RCR_APPEND_ICV |
		   RTL8189FTV_RCR_APPEND_MIC;
	ret = rtl8189ftv_sdio_write32(rtl, RTL8189FTV_REG_RCR, rtl->rcr);
	if (ret)
		return ret;

	ret = rtl8189ftv_sdio_write32(rtl, RTL8189FTV_REG_MAR, 0xffffffff);
	if (ret)
		return ret;
	ret = rtl8189ftv_sdio_write32(rtl, RTL8189FTV_REG_MAR + 4,
				      0xffffffff);
	if (ret)
		return ret;

	ret = rtl8189ftv_sdio_write16(rtl, RTL8189FTV_REG_RXFLTMAP0,
				      0xffff);
	if (ret)
		return ret;
	ret = rtl8189ftv_sdio_write16(rtl, RTL8189FTV_REG_RXFLTMAP1,
				      0x0400 | RTL8189FTV_RXFLTMAP1_BAR);
	if (ret)
		return ret;
	ret = rtl8189ftv_sdio_write16(rtl, RTL8189FTV_REG_RXFLTMAP2,
				      0xffff);
	if (ret)
		return ret;

	ret = rtl8189ftv_sdio_read8(rtl, RTL8189FTV_REG_TRXDMA_CTRL, &val8);
	if (ret)
		return ret;
	ret = rtl8189ftv_sdio_write8(rtl, RTL8189FTV_REG_TRXDMA_CTRL,
				     val8 | RTL8189FTV_RXDMA_AGG_EN);
	if (ret)
		return ret;

	ret = rtl8189ftv_sdio_write16(rtl, RTL8189FTV_REG_RXDMA_AGG_PG_TH,
				      (0x01 << 8) | 0x0f);
	if (ret)
		return ret;

	ret = rtl8189ftv_sdio_read8(rtl, RTL8189FTV_REG_RXDMA_MODE_CTRL,
				    &val8);
	if (ret)
		return ret;
	val8 = (val8 & ~0x3e) | RTL8189FTV_RXDMA_AGG_MODE_EN | (3 << 2);
	ret = rtl8189ftv_sdio_write8(rtl, RTL8189FTV_REG_RXDMA_MODE_CTRL,
				     val8);
	if (ret)
		return ret;

	ret = rtl8189ftv_sdio_write8(rtl, RTL8189FTV_REG_C2HEVT_CLEAR, 0);
	if (ret)
		return ret;

	dev_info(rtl->dev, "RX initialized: RCR=0x%08x\n", rtl->rcr);
	return 0;
}

int rtl8189ftv_rx_init(struct rtl8189ftv_dev *rtl)
{
	int ret;

	rtl->rx_buf = kmalloc(RTL8189FTV_RX_DMA_SIZE, GFP_KERNEL);
	if (!rtl->rx_buf)
		return -ENOMEM;

	INIT_WORK(&rtl->rx_work, rtl8189ftv_rx_work);
	rtl->rx_fifo_seq = 0;
	WRITE_ONCE(rtl->rx_enabled, false);
	rtl->irq_claimed = false;

	ret = rtl8189ftv_rx_hw_init(rtl);
	if (ret)
		goto err_free;

	ret = rtl8189ftv_sdio_claim_irq(rtl, rtl8189ftv_rx_irq);
	if (ret) {
		dev_err(rtl->dev, "sdio_claim_irq failed: %d\n", ret);
		goto err_free;
	}
	rtl->irq_claimed = true;

	return 0;

err_free:
	kfree(rtl->rx_buf);
	rtl->rx_buf = NULL;
	return ret;
}

void rtl8189ftv_rx_cleanup(struct rtl8189ftv_dev *rtl)
{
	WRITE_ONCE(rtl->rx_enabled, false);
	rtl8189ftv_rx_set_himr(rtl, 0);

	if (rtl->irq_claimed) {
		rtl8189ftv_sdio_release_irq(rtl);
		rtl->irq_claimed = false;
	}

	cancel_work_sync(&rtl->rx_work);
	rtl8189ftv_rx_set_himr(rtl, 0);

	kfree(rtl->rx_buf);
	rtl->rx_buf = NULL;
}

void rtl8189ftv_rx_start(struct rtl8189ftv_dev *rtl)
{
	u32 hisr;
	int ret;

	WRITE_ONCE(rtl->rx_enabled, true);

	ret = rtl8189ftv_rx_read_hisr(rtl, &hisr);
	if (!ret && (hisr & RTL8189FTV_SDIO_HISR_CLEAR_MASK))
		rtl8189ftv_rx_clear_hisr(rtl,
					 hisr & RTL8189FTV_SDIO_HISR_CLEAR_MASK);

	ret = rtl8189ftv_rx_set_himr(rtl, RTL8189FTV_SDIO_HIMR_RX_REQUEST);
	if (ret)
		dev_err(rtl->dev, "failed to enable SDIO RX interrupt: %d\n",
			ret);

	if (rtl8189ftv_debug & RTL8189FTV_DEBUG_IRQ) {
		u8 raw4[4];
		u16 req_len = 0;

		ret = rtl8189ftv_sdio_local_read(rtl,
						 RTL8189FTV_SDIO_REG_HIMR,
						 raw4, sizeof(raw4));
		if (!ret)
			dev_info(rtl->dev, "rx start: HIMR=0x%08x\n",
				 rtl8189ftv_rx_le32(raw4));
		ret = rtl8189ftv_rx_read_hisr(rtl, &hisr);
		if (!ret)
			dev_info(rtl->dev, "rx start: HISR=0x%08x\n", hisr);
		if (!rtl8189ftv_rx_read_request_len(rtl, &req_len))
			dev_info(rtl->dev, "rx start: RX0_REQ_LEN=%u\n", req_len);
	}
}

void rtl8189ftv_rx_stop(struct rtl8189ftv_dev *rtl)
{
	u32 hisr;
	u16 req_len = 0;
	int ret;

	WRITE_ONCE(rtl->rx_enabled, false);
	rtl8189ftv_rx_set_himr(rtl, 0);
	cancel_work_sync(&rtl->rx_work);
	rtl8189ftv_rx_set_himr(rtl, 0);
	dev_info(rtl->dev,
		 "rx stop: pkts=%lu drop=%lu err=%lu c2h=%lu crc=%lu icv=%lu invalid=%lu bad_len=%lu bad_rate=%lu\n",
		 rtl->rx_packets, rtl->rx_dropped, rtl->rx_errors,
		 rtl->rx_c2h, rtl->rx_crc_err, rtl->rx_icv_err,
		 rtl->rx_invalid, rtl->rx_bad_len, rtl->rx_bad_rate);

	if (rtl8189ftv_debug & RTL8189FTV_DEBUG_IRQ) {
		ret = rtl8189ftv_rx_read_hisr(rtl, &hisr);
		if (!ret)
			dev_info(rtl->dev, "rx stop: HISR=0x%08x\n", hisr);
		if (!rtl8189ftv_rx_read_request_len(rtl, &req_len))
			dev_info(rtl->dev, "rx stop: RX0_REQ_LEN=%u\n", req_len);
	}
}

void rtl8189ftv_rx_config_filters(struct rtl8189ftv_dev *rtl, u32 flags)
{
	struct ieee80211_vif *vif = READ_ONCE(rtl->vif);
	bool ap = vif && vif->type == NL80211_IFTYPE_AP;
	u32 rcr = rtl->rcr;

	if (flags & FIF_FCSFAIL)
		rcr |= RTL8189FTV_RCR_ACCEPT_CRC32;
	else
		rcr &= ~RTL8189FTV_RCR_ACCEPT_CRC32;

	if (ap || (flags & FIF_BCN_PRBRESP_PROMISC))
		rcr &= ~(RTL8189FTV_RCR_CHECK_BSSID_MATCH |
			 RTL8189FTV_RCR_CHECK_BSSID_BEACON);
	else
		rcr |= RTL8189FTV_RCR_CHECK_BSSID_MATCH |
		       RTL8189FTV_RCR_CHECK_BSSID_BEACON;

	if (flags & FIF_CONTROL)
		rcr |= RTL8189FTV_RCR_ACCEPT_CTRL_FRAME;
	else
		rcr &= ~RTL8189FTV_RCR_ACCEPT_CTRL_FRAME;

	if (flags & FIF_OTHER_BSS)
		rcr |= RTL8189FTV_RCR_ACCEPT_AP;
	else
		rcr &= ~RTL8189FTV_RCR_ACCEPT_AP;

	if (ap || (flags & FIF_PSPOLL))
		rcr |= RTL8189FTV_RCR_ACCEPT_PM;
	else
		rcr &= ~RTL8189FTV_RCR_ACCEPT_PM;

	if (rtl8189ftv_sdio_write32(rtl, RTL8189FTV_REG_RCR, rcr))
		return;
	rtl->rcr = rcr;
}
