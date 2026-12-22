// SPDX-License-Identifier: GPL-2.0
#include <linux/delay.h>
#include <linux/errno.h>
#include <linux/kernel.h>
#include <linux/module.h>

#include "rtl8189ftv.h"
#include "rtl8189ftv_sdio.h"
#include "rtl8189ftv_mac.h"

struct rtl8189ftv_reg8val {
	u16 reg;
	u8 val;
};

/*
 * MAC initialization table derived from Linux rtl8xxxu
 * (drivers/net/wireless/realtek/rtl8xxxu/8188f.c), GPL-2.0-only.
 */
static const struct rtl8189ftv_reg8val rtl8189ftv_mac_init_table[] = {
	{0x024, 0xDF}, {0x025, 0x07}, {0x02B, 0x1C}, {0x283, 0x20},
	{0x421, 0x0F}, {0x428, 0x0A}, {0x429, 0x10}, {0x430, 0x00},
	{0x431, 0x00}, {0x432, 0x00}, {0x433, 0x01}, {0x434, 0x04},
	{0x435, 0x05}, {0x436, 0x07}, {0x437, 0x08}, {0x43C, 0x04},
	{0x43D, 0x05}, {0x43E, 0x07}, {0x43F, 0x08}, {0x440, 0x5D},
	{0x441, 0x01}, {0x442, 0x00}, {0x444, 0x10}, {0x445, 0x00},
	{0x446, 0x00}, {0x447, 0x00}, {0x448, 0x00}, {0x449, 0xF0},
	{0x44A, 0x0F}, {0x44B, 0x3E}, {0x44C, 0x10}, {0x44D, 0x00},
	{0x44E, 0x00}, {0x44F, 0x00}, {0x450, 0x00}, {0x451, 0xF0},
	{0x452, 0x0F}, {0x453, 0x00}, {0x456, 0x5E}, {0x460, 0x44},
	{0x461, 0x44}, {0x4BC, 0xC0}, {0x4C8, 0xFF}, {0x4C9, 0x08},
	{0x4CC, 0xFF}, {0x4CD, 0xFF}, {0x4CE, 0x01}, {0x500, 0x26},
	{0x501, 0xA2}, {0x502, 0x2F}, {0x503, 0x00}, {0x504, 0x28},
	{0x505, 0xA3}, {0x506, 0x5E}, {0x507, 0x00}, {0x508, 0x2B},
	{0x509, 0xA4}, {0x50A, 0x5E}, {0x50B, 0x00}, {0x50C, 0x4F},
	{0x50D, 0xA4}, {0x50E, 0x00}, {0x50F, 0x00}, {0x512, 0x1C},
	{0x514, 0x0A}, {0x516, 0x0A}, {0x525, 0x4F}, {0x550, 0x10},
	{0x551, 0x10}, {0x559, 0x02}, {0x55C, 0x28}, {0x55D, 0xFF},
	{0x605, 0x30}, {0x608, 0x0E}, {0x609, 0x2A}, {0x620, 0xFF},
	{0x621, 0xFF}, {0x622, 0xFF}, {0x623, 0xFF}, {0x624, 0xFF},
	{0x625, 0xFF}, {0x626, 0xFF}, {0x627, 0xFF}, {0x638, 0x28},
	{0x63C, 0x0A}, {0x63D, 0x0A}, {0x63E, 0x0E}, {0x63F, 0x0E},
	{0x640, 0x40}, {0x642, 0x40}, {0x643, 0x00}, {0x652, 0xC8},
	{0x66E, 0x05}, {0x700, 0x21}, {0x701, 0x43}, {0x702, 0x65},
	{0x703, 0x87}, {0x708, 0x21}, {0x709, 0x43}, {0x70A, 0x65},
	{0x70B, 0x87},
	{0xffff, 0xff},
};

int rtl8189ftv_mac_init(struct rtl8189ftv_dev *rtl)
{
	int ret;
	int i;

	for (i = 0; rtl8189ftv_mac_init_table[i].reg != 0xffff; i++) {
		ret = rtl8189ftv_sdio_write8(rtl,
					     rtl8189ftv_mac_init_table[i].reg,
					     rtl8189ftv_mac_init_table[i].val);
		if (ret)
			return ret;
	}

	dev_info(rtl->dev, "MAC initialized (%d registers)\n", i);
	return 0;
}

#define RTL8189FTV_REG_RQPN			0x0200
#define RTL8189FTV_REG_TRXDMA_CTRL		0x010c
#define RTL8189FTV_REG_RQPN_NPQ			0x0214
#define RTL8189FTV_REG_AUTO_LLT			0x0224
#define RTL8189FTV_REG_TRXFF_BNDY		0x0114
#define RTL8189FTV_REG_TXPKTBUF_BCNQ_BDNY	0x0424
#define RTL8189FTV_REG_TXPKTBUF_MGQ_BDNY	0x0425
#define RTL8189FTV_REG_TXPKTBUF_WMAC_LBK_BF_HD	0x045d
#define RTL8189FTV_REG_TDECTRL			0x0208
#define RTL8189FTV_REG_PBP			0x0104
#define RTL8189FTV_REG_RX_DRVINFO_SZ		0x060f
#define RTL8189FTV_REG_CR			0x0100
#define RTL8189FTV_REG_MSR			0x0102
#define RTL8189FTV_CR_MACTXEN			BIT(6)
#define RTL8189FTV_CR_MACRXEN			BIT(7)

#define RTL8189FTV_TX_TOTAL_PAGES		0xf7
#define RTL8189FTV_TX_PAGE_NUM_HPQ		0x0c
#define RTL8189FTV_TX_PAGE_NUM_LPQ		0x02
#define RTL8189FTV_TX_PAGE_NUM_NPQ		0x02
#define RTL8189FTV_TX_PAGE_BOUNDARY		0xf8
#define RTL8189FTV_RX_DMA_BOUNDARY		0x3f7f

#define RTL8189FTV_QUEUE_LOW			1
#define RTL8189FTV_QUEUE_NORMAL			2
#define RTL8189FTV_QUEUE_HIGH			3

int rtl8189ftv_mac_init_queues(struct rtl8189ftv_dev *rtl)
{
	u32 val32;
	u16 val16;
	u8 page_num_pubq;
	u8 val8;
	int ret;
	int i;

	/* Reserved page allocation for the three SDIO TX queues. */
	page_num_pubq = RTL8189FTV_TX_TOTAL_PAGES -
			RTL8189FTV_TX_PAGE_NUM_HPQ -
			RTL8189FTV_TX_PAGE_NUM_LPQ -
			RTL8189FTV_TX_PAGE_NUM_NPQ;

	ret = rtl8189ftv_sdio_write8(rtl, RTL8189FTV_REG_RQPN_NPQ,
				     RTL8189FTV_TX_PAGE_NUM_NPQ);
	if (ret)
		return ret;

	val32 = RTL8189FTV_TX_PAGE_NUM_HPQ |
		(RTL8189FTV_TX_PAGE_NUM_LPQ << 8) |
		(page_num_pubq << 16) | BIT(31);
	ret = rtl8189ftv_sdio_write32(rtl, RTL8189FTV_REG_RQPN, val32);
	if (ret)
		return ret;

	ret = rtl8189ftv_sdio_write8(rtl,
				     RTL8189FTV_REG_TXPKTBUF_BCNQ_BDNY,
				     RTL8189FTV_TX_PAGE_BOUNDARY);
	if (ret)
		return ret;
	ret = rtl8189ftv_sdio_write8(rtl,
				     RTL8189FTV_REG_TXPKTBUF_MGQ_BDNY,
				     RTL8189FTV_TX_PAGE_BOUNDARY);
	if (ret)
		return ret;
	ret = rtl8189ftv_sdio_write8(rtl,
				     RTL8189FTV_REG_TXPKTBUF_WMAC_LBK_BF_HD,
				     RTL8189FTV_TX_PAGE_BOUNDARY);
	if (ret)
		return ret;
	ret = rtl8189ftv_sdio_write8(rtl, RTL8189FTV_REG_TRXFF_BNDY,
				     RTL8189FTV_TX_PAGE_BOUNDARY);
	if (ret)
		return ret;
	ret = rtl8189ftv_sdio_write8(rtl, RTL8189FTV_REG_TDECTRL + 1,
				     RTL8189FTV_TX_PAGE_BOUNDARY);
	if (ret)
		return ret;

	ret = rtl8189ftv_sdio_read32(rtl, RTL8189FTV_REG_AUTO_LLT, &val32);
	if (ret)
		return ret;
	val32 |= BIT(16);
	ret = rtl8189ftv_sdio_write32(rtl, RTL8189FTV_REG_AUTO_LLT, val32);
	if (ret)
		return ret;

	for (i = 0; i < 500; i++) {
		ret = rtl8189ftv_sdio_read32(rtl, RTL8189FTV_REG_AUTO_LLT,
					     &val32);
		if (ret)
			return ret;
		if (!(val32 & BIT(16)))
			break;
		usleep_range(2, 4);
	}
	if (i == 500) {
		dev_warn(rtl->dev, "LLT table init timed out\n");
		return -EBUSY;
	}

	ret = rtl8189ftv_sdio_read16(rtl, RTL8189FTV_REG_TRXDMA_CTRL,
				     &val16);
	if (ret)
		return ret;
	val16 &= 0x7;
	val16 |= (RTL8189FTV_QUEUE_LOW << 8) |
		 (RTL8189FTV_QUEUE_LOW << 10) |
		 (RTL8189FTV_QUEUE_NORMAL << 6) |
		 (RTL8189FTV_QUEUE_HIGH << 4) |
		 (RTL8189FTV_QUEUE_HIGH << 12) |
		 (RTL8189FTV_QUEUE_HIGH << 14);
	ret = rtl8189ftv_sdio_write16(rtl, RTL8189FTV_REG_TRXDMA_CTRL,
				      val16);
	if (ret)
		return ret;

	ret = rtl8189ftv_sdio_write16(rtl, RTL8189FTV_REG_TRXFF_BNDY + 2,
				      RTL8189FTV_RX_DMA_BOUNDARY);
	if (ret)
		return ret;

	ret = rtl8189ftv_sdio_write8(rtl, RTL8189FTV_REG_PBP, 0x11);
	if (ret)
		return ret;

	ret = rtl8189ftv_sdio_write8(rtl, RTL8189FTV_REG_RX_DRVINFO_SZ, 4);
	if (ret)
		return ret;

	ret = rtl8189ftv_sdio_read8(rtl, RTL8189FTV_REG_CR, &val8);
	if (ret)
		return ret;
	ret = rtl8189ftv_sdio_write8(rtl, RTL8189FTV_REG_CR,
				     val8 | RTL8189FTV_CR_MACTXEN |
				     RTL8189FTV_CR_MACRXEN);
	if (ret)
		return ret;

	ret = rtl8189ftv_sdio_read8(rtl, RTL8189FTV_REG_MSR, &val8);
	if (ret)
		return ret;
	ret = rtl8189ftv_sdio_write8(rtl, RTL8189FTV_REG_MSR,
				     (val8 & ~0x3) | 0x2);
	if (ret)
		return ret;

	dev_info(rtl->dev,
		 "queues initialized: hq=%u lq=%u nq=%u pubq=%u LLT ok, MAC RX/TX enabled\n",
		 RTL8189FTV_TX_PAGE_NUM_HPQ,
		 RTL8189FTV_TX_PAGE_NUM_LPQ,
		 RTL8189FTV_TX_PAGE_NUM_NPQ, page_num_pubq);
	return 0;
}

#define RTL8189FTV_REG_GPIO_MUXCFG		0x0040
#define RTL8189FTV_REG_FWHW_TXQ_CTRL		0x0420
#define RTL8189FTV_REG_HWSEQ_CTRL		0x0423
#define RTL8189FTV_REG_RESPONSE_RATE_SET	0x0440
#define RTL8189FTV_REG_RETRY_LIMIT		0x042a
#define RTL8189FTV_REG_RARFRC			0x0438
#define RTL8189FTV_REG_DARFRC			0x0430
#define RTL8189FTV_REG_FAST_EDCA_CTRL		0x0460
#define RTL8189FTV_REG_BAR_MODE_CTRL		0x04cc
#define RTL8189FTV_REG_CAM_CMD			0x0670
#define RTL8189FTV_REG_PKT_VO_VI_LIFE_TIME	0x04c0
#define RTL8189FTV_REG_PKT_BE_BK_LIFE_TIME	0x04c2
#define RTL8189FTV_REG_EDCA_BE_PARAM		0x0508
#define RTL8189FTV_REG_EDCA_BK_PARAM		0x050c
#define RTL8189FTV_REG_EDCA_VI_PARAM		0x0504
#define RTL8189FTV_REG_EDCA_VO_PARAM		0x0500
#define RTL8189FTV_REG_BEACON_TCFG		0x0510
#define RTL8189FTV_REG_SIFS_CCK			0x0514
#define RTL8189FTV_REG_SIFS_OFDM		0x0516
#define RTL8189FTV_REG_SLOT			0x051b
#define RTL8189FTV_REG_TBTT_PROHIBIT		0x0540
#define RTL8189FTV_REG_BEACON_DMA_TIME		0x0559
#define RTL8189FTV_REG_BEACON_CTRL		0x0550
#define RTL8189FTV_REG_MAC_SPEC_SIFS		0x063a
#define RTL8189FTV_REG_SPEC_SIFS		0x0428
#define RTL8189FTV_REG_ACKTO			0x0640
#define RTL8189FTV_REG_NAV_UPPER		0x0652
#define RTL8189FTV_REG_HMTFR			0x01cc
#define RTL8189FTV_REG_AMPDU_MAX_TIME		0x0456
#define RTL8189FTV_REG_AMPDU_MAX_LENGTH		0x0458
#define RTL8189FTV_REG_AMPDU_MIN_SPACE		0x045c
#define RTL8189FTV_REG_AMPDU_BURST_MODE		0x04bc
#define RTL8189FTV_REG_TX_RPT_CTRL		0x04ec
#define RTL8189FTV_REG_TX_RPT_TIME		0x04f0
#define RTL8189FTV_REG_HT_SINGLE_AMPDU		0x04c7
#define RTL8189FTV_REG_MAX_AGGR_NUM		0x04ca
#define RTL8189FTV_REG_ARFR0			0x0444
#define RTL8189FTV_REG_ARFR1			0x044c
#define RTL8189FTV_REG_PIFS			0x0512
#define RTL8189FTV_REG_RX_PKT_LIMIT		0x060c
#define RTL8189FTV_REG_USTIME_TSF		0x055c
#define RTL8189FTV_REG_USTIME_EDCA		0x0638
#define RTL8189FTV_SDIO_REG_TX_CTRL		0x0000

#define RTL8189FTV_RESPONSE_RATE_BITMAP_ALL	0xfffff
#define RTL8189FTV_RESPONSE_RATE_RRSR_CCK_1M	0x000ffff1
#define RTL8189FTV_FWHW_TXQ_CTRL_AMPDU_RETRY	BIT(7)
#define RTL8189FTV_FWHW_TXQ_CTRL_MGMT_ACK	BIT(12)
#define RTL8189FTV_BEACON_DISABLE_TSF_UPDATE	BIT(4)
#define RTL8189FTV_CAM_CMD_POLLING		BIT(31)
#define RTL8189FTV_CAM_CMD_INVALIDATE		BIT(30)
#define RTL8189FTV_NAV_UPPER_UNIT		128
#define RTL8189FTV_GPIO_MUXCFG_IO_SEL_ENBT	BIT(5)
#define RTL8189FTV_TX_RPT_CTRL_TIMER_ENABLE	BIT(1)

int rtl8189ftv_mac_init_tx(struct rtl8189ftv_dev *rtl)
{
	u8 tx_ctrl[4];
	u32 val32;
	u8 val8;
	int ret;

	ret = rtl8189ftv_sdio_write8(rtl, RTL8189FTV_REG_HMTFR, 0x0f);
	if (ret)
		return ret;

	ret = rtl8189ftv_sdio_local_read(rtl, RTL8189FTV_SDIO_REG_TX_CTRL,
					 tx_ctrl, sizeof(tx_ctrl));
	if (ret)
		return ret;
	val32 = tx_ctrl[0] | (tx_ctrl[1] << 8) | (tx_ctrl[2] << 16) |
		(tx_ctrl[3] << 24);
	val32 &= 0x0000fff8;
	tx_ctrl[0] = val32 & 0xff;
	tx_ctrl[1] = (val32 >> 8) & 0xff;
	tx_ctrl[2] = (val32 >> 16) & 0xff;
	tx_ctrl[3] = (val32 >> 24) & 0xff;
	ret = rtl8189ftv_sdio_local_write(rtl, RTL8189FTV_SDIO_REG_TX_CTRL,
					  tx_ctrl, sizeof(tx_ctrl));
	if (ret)
		return ret;

	ret = rtl8189ftv_sdio_read32(rtl, RTL8189FTV_REG_RESPONSE_RATE_SET,
				     &val32);
	if (ret)
		return ret;
	val32 &= ~RTL8189FTV_RESPONSE_RATE_BITMAP_ALL;
	val32 |= RTL8189FTV_RESPONSE_RATE_RRSR_CCK_1M;
	ret = rtl8189ftv_sdio_write32(rtl, RTL8189FTV_REG_RESPONSE_RATE_SET,
				      val32);
	if (ret)
		return ret;

	ret = rtl8189ftv_sdio_write16(rtl, RTL8189FTV_REG_SPEC_SIFS, 0x100a);
	if (ret)
		return ret;
	ret = rtl8189ftv_sdio_write16(rtl, RTL8189FTV_REG_MAC_SPEC_SIFS,
				      0x100a);
	if (ret)
		return ret;
	ret = rtl8189ftv_sdio_write16(rtl, RTL8189FTV_REG_SIFS_CCK, 0x100a);
	if (ret)
		return ret;
	ret = rtl8189ftv_sdio_write16(rtl, RTL8189FTV_REG_SIFS_OFDM, 0x100a);
	if (ret)
		return ret;
	ret = rtl8189ftv_sdio_write16(rtl, RTL8189FTV_REG_RETRY_LIMIT,
				      0x0707);
	if (ret)
		return ret;

	ret = rtl8189ftv_sdio_write32(rtl, RTL8189FTV_REG_EDCA_BE_PARAM,
				      0x005ea42b);
	if (ret)
		return ret;
	ret = rtl8189ftv_sdio_write32(rtl, RTL8189FTV_REG_EDCA_BK_PARAM,
				      0x0000a44f);
	if (ret)
		return ret;
	ret = rtl8189ftv_sdio_write32(rtl, RTL8189FTV_REG_EDCA_VI_PARAM,
				      0x005ea324);
	if (ret)
		return ret;
	ret = rtl8189ftv_sdio_write32(rtl, RTL8189FTV_REG_EDCA_VO_PARAM,
				      0x002fa226);
	if (ret)
		return ret;
	ret = rtl8189ftv_sdio_write8(rtl, RTL8189FTV_REG_USTIME_EDCA, 0x28);
	if (ret)
		return ret;
	ret = rtl8189ftv_sdio_write8(rtl, RTL8189FTV_REG_USTIME_TSF, 0x28);
	if (ret)
		return ret;

	ret = rtl8189ftv_sdio_write32(rtl, RTL8189FTV_REG_DARFRC, 0x00000000);
	if (ret)
		return ret;
	ret = rtl8189ftv_sdio_write32(rtl, RTL8189FTV_REG_DARFRC + 4,
				      0x10080404);
	if (ret)
		return ret;
	ret = rtl8189ftv_sdio_write32(rtl, RTL8189FTV_REG_RARFRC, 0x04030201);
	if (ret)
		return ret;
	ret = rtl8189ftv_sdio_write32(rtl, RTL8189FTV_REG_RARFRC + 4,
				      0x08070605);
	if (ret)
		return ret;

	ret = rtl8189ftv_sdio_read32(rtl, RTL8189FTV_REG_FWHW_TXQ_CTRL,
				     &val32);
	if (ret)
		return ret;
	val32 &= ~RTL8189FTV_FWHW_TXQ_CTRL_AMPDU_RETRY;
	val32 |= RTL8189FTV_FWHW_TXQ_CTRL_MGMT_ACK;
	ret = rtl8189ftv_sdio_write32(rtl, RTL8189FTV_REG_FWHW_TXQ_CTRL,
				      val32);
	if (ret)
		return ret;

	ret = rtl8189ftv_sdio_write8(rtl, RTL8189FTV_REG_ACKTO, 0x40);
	if (ret)
		return ret;

	ret = rtl8189ftv_sdio_write16(rtl, RTL8189FTV_REG_BEACON_CTRL,
				      RTL8189FTV_BEACON_DISABLE_TSF_UPDATE |
				      (RTL8189FTV_BEACON_DISABLE_TSF_UPDATE << 8));
	if (ret)
		return ret;
	ret = rtl8189ftv_sdio_write16(rtl, RTL8189FTV_REG_TBTT_PROHIBIT,
				      0x6404);
	if (ret)
		return ret;
	ret = rtl8189ftv_sdio_write8(rtl, RTL8189FTV_REG_BEACON_DMA_TIME, 2);
	if (ret)
		return ret;
	ret = rtl8189ftv_sdio_write16(rtl, RTL8189FTV_REG_BEACON_TCFG, 0x660f);
	if (ret)
		return ret;

	ret = rtl8189ftv_sdio_write16(rtl, RTL8189FTV_REG_PKT_VO_VI_LIFE_TIME,
				      0x0400);
	if (ret)
		return ret;
	ret = rtl8189ftv_sdio_write16(rtl, RTL8189FTV_REG_PKT_BE_BK_LIFE_TIME,
				      0x0400);
	if (ret)
		return ret;

	ret = rtl8189ftv_sdio_write8(rtl, RTL8189FTV_REG_HWSEQ_CTRL, 0xff);
	if (ret)
		return ret;
	ret = rtl8189ftv_sdio_write32(rtl, RTL8189FTV_REG_BAR_MODE_CTRL,
				      0x0201ffff);
	if (ret)
		return ret;

	ret = rtl8189ftv_sdio_read8(rtl, RTL8189FTV_REG_HT_SINGLE_AMPDU,
				    &val8);
	if (ret)
		return ret;
	ret = rtl8189ftv_sdio_write8(rtl, RTL8189FTV_REG_HT_SINGLE_AMPDU,
				     val8 | BIT(7));
	if (ret)
		return ret;
	ret = rtl8189ftv_sdio_write8(rtl, RTL8189FTV_REG_RX_PKT_LIMIT, 0x18);
	if (ret)
		return ret;
	ret = rtl8189ftv_sdio_write8(rtl, RTL8189FTV_REG_MAX_AGGR_NUM, 0x1f);
	if (ret)
		return ret;
	ret = rtl8189ftv_sdio_write8(rtl, RTL8189FTV_REG_AMPDU_MAX_TIME,
				     0x70);
	if (ret)
		return ret;
	ret = rtl8189ftv_sdio_write8(rtl, RTL8189FTV_REG_PIFS, 0x00);
	if (ret)
		return ret;
	ret = rtl8189ftv_sdio_write32(rtl, RTL8189FTV_REG_AMPDU_MAX_LENGTH,
				      0x00003fff);
	if (ret)
		return ret;
	ret = rtl8189ftv_sdio_read8(rtl, RTL8189FTV_REG_AMPDU_MIN_SPACE,
				    &val8);
	if (ret)
		return ret;
	val8 = (val8 & ~0x7) | 0x7;
	ret = rtl8189ftv_sdio_write8(rtl, RTL8189FTV_REG_AMPDU_MIN_SPACE,
				     val8);
	if (ret)
		return ret;
	ret = rtl8189ftv_sdio_write8(rtl, RTL8189FTV_REG_AMPDU_BURST_MODE,
				     0x5f);
	if (ret)
		return ret;
	ret = rtl8189ftv_sdio_read8(rtl, RTL8189FTV_REG_TX_RPT_CTRL, &val8);
	if (ret)
		return ret;
	val8 |= RTL8189FTV_TX_RPT_CTRL_TIMER_ENABLE;
	ret = rtl8189ftv_sdio_write8(rtl, RTL8189FTV_REG_TX_RPT_CTRL, val8);
	if (ret)
		return ret;
	ret = rtl8189ftv_sdio_write8(rtl, RTL8189FTV_REG_TX_RPT_CTRL + 1,
				     0x02);
	if (ret)
		return ret;
	ret = rtl8189ftv_sdio_write16(rtl, RTL8189FTV_REG_TX_RPT_TIME,
				      0xcdf0);
	if (ret)
		return ret;
	ret = rtl8189ftv_sdio_write32(rtl, RTL8189FTV_REG_ARFR0, 0x00000010);
	if (ret)
		return ret;
	ret = rtl8189ftv_sdio_write32(rtl, RTL8189FTV_REG_ARFR0 + 4,
				      0xfffff000);
	if (ret)
		return ret;
	ret = rtl8189ftv_sdio_write32(rtl, RTL8189FTV_REG_ARFR1, 0x00000010);
	if (ret)
		return ret;
	ret = rtl8189ftv_sdio_write32(rtl, RTL8189FTV_REG_ARFR1 + 4,
				      0x003ff000);
	if (ret)
		return ret;

	ret = rtl8189ftv_sdio_write32(rtl, RTL8189FTV_REG_CAM_CMD,
				      RTL8189FTV_CAM_CMD_POLLING |
				      RTL8189FTV_CAM_CMD_INVALIDATE);
	if (ret)
		return ret;

	val8 = (30000 + RTL8189FTV_NAV_UPPER_UNIT - 1) /
	       RTL8189FTV_NAV_UPPER_UNIT;
	ret = rtl8189ftv_sdio_write8(rtl, RTL8189FTV_REG_NAV_UPPER, val8);
	if (ret)
		return ret;

	ret = rtl8189ftv_sdio_write32(rtl, RTL8189FTV_REG_FAST_EDCA_CTRL,
				      0x03086666);
	if (ret)
		return ret;

	ret = rtl8189ftv_sdio_read8(rtl, RTL8189FTV_REG_GPIO_MUXCFG, &val8);
	if (ret)
		return ret;
	val8 &= ~RTL8189FTV_GPIO_MUXCFG_IO_SEL_ENBT;
	ret = rtl8189ftv_sdio_write8(rtl, RTL8189FTV_REG_GPIO_MUXCFG, val8);
	if (ret)
		return ret;

	ret = rtl8189ftv_sdio_write8(rtl, RTL8189FTV_REG_SLOT, 20);
	if (ret)
		return ret;

	dev_info(rtl->dev, "TX MAC/EDCA initialized\n");
	return 0;
}
