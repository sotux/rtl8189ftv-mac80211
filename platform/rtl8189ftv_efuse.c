// SPDX-License-Identifier: GPL-2.0
#include <linux/bitops.h>
#include <linux/delay.h>
#include <linux/errno.h>
#include <linux/etherdevice.h>
#include <linux/kernel.h>
#include <linux/module.h>

#include "rtl8189ftv.h"
#include "rtl8189ftv_sdio.h"
#include "rtl8189ftv_efuse.h"

#define RTL8189FTV_EFUSE_REAL_CONTENT_LEN	256
#define RTL8189FTV_EFUSE_MAX_SECTION		64
#define RTL8189FTV_EFUSE_MAX_WORD_UNIT		4
#define RTL8189FTV_EFUSE_PGPKT_DATA_SIZE	8
#define RTL8189FTV_EFUSE_TEST_SEL_MASK		0x300
#define RTL8189FTV_EFUSE_TEST_BIT11		BIT(11)
#define RTL8189FTV_EFUSE_POLL_LIMIT		1000

#define RTL8189FTV_TX_POWER_INDEX_MAX		0x3f
#define RTL8189FTV_TX_POWER_INDEX_DEFAULT_CCK	0x22
#define RTL8189FTV_TX_POWER_INDEX_DEFAULT_HT40	0x27
#define RTL8189FTV_TX_POWER_DIFF_DEFAULT_OFDM	4
#define RTL8189FTV_TX_POWER_DIFF_DEFAULT_HT20	2
#define RTL8189FTV_XTAL_K_DEFAULT		0x20

static int rtl8189ftv_efuse_read_byte(struct rtl8189ftv_dev *rtl, u16 offset,
				      u8 *data)
{
	u16 val16;
	u8 val8;
	u32 val32;
	int ret;
	int i;

	if (rtl->chip_vendor == 1) {
		ret = rtl8189ftv_sdio_read16(rtl, RTL8189FTV_REG_EFUSE_TEST,
					     &val16);
		if (ret)
			return ret;

		ret = rtl8189ftv_sdio_write16(rtl, RTL8189FTV_REG_EFUSE_TEST,
					      val16 & ~RTL8189FTV_EFUSE_TEST_BIT11);
		if (ret)
			return ret;
	}

	ret = rtl8189ftv_sdio_write8(rtl, RTL8189FTV_REG_EFUSE_CTRL + 1,
				     offset & 0xff);
	if (ret)
		return ret;

	ret = rtl8189ftv_sdio_read8(rtl, RTL8189FTV_REG_EFUSE_CTRL + 2,
				    &val8);
	if (ret)
		return ret;

	ret = rtl8189ftv_sdio_write8(rtl, RTL8189FTV_REG_EFUSE_CTRL + 2,
				     ((offset >> 8) & 0x03) | (val8 & 0xfc));
	if (ret)
		return ret;

	ret = rtl8189ftv_sdio_read8(rtl, RTL8189FTV_REG_EFUSE_CTRL + 3,
				    &val8);
	if (ret)
		return ret;

	ret = rtl8189ftv_sdio_write8(rtl, RTL8189FTV_REG_EFUSE_CTRL + 3,
				     val8 & 0x7f);
	if (ret)
		return ret;

	for (i = 0; i < RTL8189FTV_EFUSE_POLL_LIMIT; i++) {
		ret = rtl8189ftv_sdio_read8(rtl,
					    RTL8189FTV_REG_EFUSE_CTRL + 3,
					    &val8);
		if (ret)
			return ret;
		if (val8 & 0x80)
			break;
		usleep_range(100, 200);
	}

	if (i == RTL8189FTV_EFUSE_POLL_LIMIT) {
		dev_err(rtl->dev, "efuse read timeout at offset 0x%x\n",
			offset);
		return -ETIMEDOUT;
	}

	udelay(50);
	ret = rtl8189ftv_sdio_read32(rtl, RTL8189FTV_REG_EFUSE_CTRL, &val32);
	if (ret)
		return ret;

	*data = val32 & 0xff;
	return 0;
}

static int rtl8189ftv_efuse_enable(struct rtl8189ftv_dev *rtl)
{
	u16 val16;
	u32 val32;
	int ret;

	ret = rtl8189ftv_sdio_write8(rtl, RTL8189FTV_REG_EFUSE_ACCESS,
				     RTL8189FTV_EFUSE_ACCESS_UNLOCK);
	if (ret)
		return ret;

	ret = rtl8189ftv_sdio_read16(rtl, RTL8189FTV_REG_SYS_FUNC_EN,
				     &val16);
	if (ret)
		return ret;
	if (!(val16 & RTL8189FTV_SYS_FUNC_ELDR)) {
		ret = rtl8189ftv_sdio_write16(rtl, RTL8189FTV_REG_SYS_FUNC_EN,
					      val16 | RTL8189FTV_SYS_FUNC_ELDR);
		if (ret)
			return ret;
	}

	ret = rtl8189ftv_sdio_read16(rtl, RTL8189FTV_REG_SYS_CLKR, &val16);
	if (ret)
		return ret;
	if (!(val16 & RTL8189FTV_SYS_CLKR_LOADER_EN) ||
	    !(val16 & RTL8189FTV_SYS_CLKR_ANA8M)) {
		ret = rtl8189ftv_sdio_write16(rtl, RTL8189FTV_REG_SYS_CLKR,
					      val16 |
					      RTL8189FTV_SYS_CLKR_LOADER_EN |
					      RTL8189FTV_SYS_CLKR_ANA8M);
		if (ret)
			return ret;
	}

	ret = rtl8189ftv_sdio_read32(rtl, RTL8189FTV_REG_EFUSE_TEST,
				     &val32);
	if (ret)
		return ret;
	val32 &= ~RTL8189FTV_EFUSE_TEST_SEL_MASK;
	return rtl8189ftv_sdio_write32(rtl, RTL8189FTV_REG_EFUSE_TEST, val32);
}

static int rtl8189ftv_efuse_read_map(struct rtl8189ftv_dev *rtl)
{
	u8 header, extheader, data;
	u16 efuse_addr = 0;
	u8 offset, word_mask;
	int ret;
	int i;

	memset(rtl->efuse_map, 0xff, sizeof(rtl->efuse_map));

	while (efuse_addr < RTL8189FTV_EFUSE_REAL_CONTENT_LEN) {
		u16 map_addr;
		u8 skipped;

		ret = rtl8189ftv_efuse_read_byte(rtl, efuse_addr++, &header);
		if (ret)
			return ret;
		if (header == 0xff)
			break;

		if ((header & 0x1f) == 0x0f) {
			if (efuse_addr >= RTL8189FTV_EFUSE_REAL_CONTENT_LEN)
				break;

			ret = rtl8189ftv_efuse_read_byte(rtl, efuse_addr++,
							 &extheader);
			if (ret)
				return ret;
			if ((extheader & 0x0f) == 0x0f)
				continue;

			offset = ((header & 0xe0) >> 5) |
				 ((extheader & 0xf0) >> 1);
			word_mask = extheader & 0x0f;
		} else {
			offset = (header >> 4) & 0x0f;
			word_mask = header & 0x0f;
		}

		if (offset < RTL8189FTV_EFUSE_MAX_SECTION) {
			map_addr = offset * RTL8189FTV_EFUSE_PGPKT_DATA_SIZE;
			for (i = 0; i < RTL8189FTV_EFUSE_MAX_WORD_UNIT; i++) {
				if (word_mask & BIT(i)) {
					map_addr += 2;
					continue;
				}

				if (efuse_addr + 2 >
				    RTL8189FTV_EFUSE_REAL_CONTENT_LEN)
					goto out;

				ret = rtl8189ftv_efuse_read_byte(rtl,
								 efuse_addr++,
								 &data);
				if (ret)
					return ret;
				rtl->efuse_map[map_addr++] = data;

				ret = rtl8189ftv_efuse_read_byte(rtl,
								 efuse_addr++,
								 &data);
				if (ret)
					return ret;
				rtl->efuse_map[map_addr++] = data;
			}
		} else {
			skipped = (4 - hweight8(word_mask & 0x0f)) * 2;
			if (efuse_addr + skipped >
			    RTL8189FTV_EFUSE_REAL_CONTENT_LEN)
				break;
			efuse_addr += skipped;
		}
	}

out:
	dev_info(rtl->dev, "efuse read: %u bytes consumed\n", efuse_addr);
	return 0;
}

static s8 rtl8189ftv_sign_extend4(u8 val)
{
	val &= 0x0f;
	return (val & 0x08) ? (s8)(val | 0xf0) : (s8)val;
}

static void rtl8189ftv_efuse_select_mac(struct rtl8189ftv_dev *rtl)
{
	const u8 *efuse_mac = &rtl->efuse_map[RTL8189FTV_EFUSE_MAC_ADDR_OFFSET];
	u8 dt_mac[ETH_ALEN];

	if (is_valid_ether_addr(efuse_mac)) {
		ether_addr_copy(rtl->mac_addr, efuse_mac);
		return;
	}

	if (!device_get_mac_address(rtl->dev, (char *)dt_mac) &&
	    is_valid_ether_addr(dt_mac)) {
		dev_info(rtl->dev,
			 "invalid eFuse MAC %pM, using device tree MAC %pM\n",
			 efuse_mac, dt_mac);
		ether_addr_copy(rtl->mac_addr, dt_mac);
		return;
	}

	dev_warn(rtl->dev,
		 "invalid eFuse MAC %pM and no valid device tree MAC, using random address\n",
		 efuse_mac);
	eth_random_addr(rtl->mac_addr);
}

static void rtl8189ftv_efuse_parse(struct rtl8189ftv_dev *rtl)
{
	const u8 *map = rtl->efuse_map;
	u16 rtl_id = (u16)map[0] | ((u16)map[1] << 8);
	const u8 *txpwr = &map[RTL8189FTV_EFUSE_TX_POWER_OFFSET];
	u8 xtal;
	int i;

	if (rtl_id != 0x8129)
		dev_warn(rtl->dev, "unexpected efuse rtl_id 0x%04x\n", rtl_id);

	rtl8189ftv_efuse_select_mac(rtl);

	/* Match the vendor PG default when the 2.4G power segment is invalid. */
	for (i = 0; i < 11; i++) {
		if (txpwr[i] > RTL8189FTV_TX_POWER_INDEX_MAX)
			break;
	}
	if (i < 11) {
		for (i = 0; i < ARRAY_SIZE(rtl->cck_tx_power_index); i++)
			rtl->cck_tx_power_index[i] =
				RTL8189FTV_TX_POWER_INDEX_DEFAULT_CCK;
		for (i = 0; i < ARRAY_SIZE(rtl->ht40_1s_tx_power_index); i++)
			rtl->ht40_1s_tx_power_index[i] =
				RTL8189FTV_TX_POWER_INDEX_DEFAULT_HT40;
		rtl->ofdm_tx_power_diff =
			RTL8189FTV_TX_POWER_DIFF_DEFAULT_OFDM;
		rtl->ht20_tx_power_diff =
			RTL8189FTV_TX_POWER_DIFF_DEFAULT_HT20;
	} else {
		memcpy(rtl->cck_tx_power_index, txpwr,
		       sizeof(rtl->cck_tx_power_index));
		memcpy(rtl->ht40_1s_tx_power_index, txpwr + 6,
		       sizeof(rtl->ht40_1s_tx_power_index));
		rtl->ofdm_tx_power_diff =
			rtl8189ftv_sign_extend4(txpwr[11]);
		rtl->ht20_tx_power_diff =
			rtl8189ftv_sign_extend4(txpwr[11] >> 4);
	}

	rtl->channel_plan = map[RTL8189FTV_EFUSE_CHANNEL_PLAN_OFFSET];
	xtal = map[RTL8189FTV_EFUSE_XTAL_K_OFFSET];
	rtl->crystal_cap = xtal == 0xff ? RTL8189FTV_XTAL_K_DEFAULT :
					  (xtal & 0x3f);

	dev_info(rtl->dev,
		 "efuse: MAC %pM channel_plan=0x%02x crystal_cap=0x%02x txpwr_cck[0]=0x%02x txpwr_ht40[0]=0x%02x ofdm_diff=%d ht20_diff=%d\n",
		 rtl->mac_addr, rtl->channel_plan, rtl->crystal_cap,
		 rtl->cck_tx_power_index[0], rtl->ht40_1s_tx_power_index[0],
		 rtl->ofdm_tx_power_diff, rtl->ht20_tx_power_diff);
}

int rtl8189ftv_efuse_read(struct rtl8189ftv_dev *rtl)
{
	int ret;

	ret = rtl8189ftv_efuse_enable(rtl);
	if (ret) {
		dev_err(rtl->dev, "efuse enable failed: %d\n", ret);
		return ret;
	}

	ret = rtl8189ftv_efuse_read_map(rtl);
	if (ret) {
		dev_err(rtl->dev, "efuse read failed: %d\n", ret);
		goto out;
	}

	rtl8189ftv_efuse_parse(rtl);

out:
	{
		int unlock_ret = rtl8189ftv_sdio_write8(rtl,
						     RTL8189FTV_REG_EFUSE_ACCESS, 0);

		if (!ret)
			ret = unlock_ret;
	}
	return ret;
}
