// SPDX-License-Identifier: GPL-2.0
#include <linux/delay.h>
#include <linux/errno.h>
#include <linux/kernel.h>
#include <linux/module.h>

#include "rtl8189ftv.h"
#include "rtl8189ftv_sdio.h"
#include "rtl8189ftv_pwrseq.h"

enum rtl8189ftv_pwrseq_cmd {
	RTL8189FTV_PWR_CMD_WRITE,
	RTL8189FTV_PWR_CMD_POLLING,
	RTL8189FTV_PWR_CMD_DELAY,
	RTL8189FTV_PWR_CMD_END,
};

enum rtl8189ftv_pwrseq_base {
	RTL8189FTV_PWR_BASE_MAC,
	RTL8189FTV_PWR_BASE_SDIO,
};

struct rtl8189ftv_pwrseq_entry {
	u16 offset;
	u8 base;
	u8 cmd;
	u8 mask;
	u8 value;
};

static const struct rtl8189ftv_pwrseq_entry rtl8189ftv_card_enable_flow[] = {
	{ 0x0086, RTL8189FTV_PWR_BASE_SDIO, RTL8189FTV_PWR_CMD_WRITE,
	  BIT(0), 0 },
	{ 0x0086, RTL8189FTV_PWR_BASE_SDIO, RTL8189FTV_PWR_CMD_POLLING,
	  BIT(1), BIT(1) },
	{ 0x0005, RTL8189FTV_PWR_BASE_MAC, RTL8189FTV_PWR_CMD_WRITE,
	  BIT(3) | BIT(4), 0 },

	{ 0x0005, RTL8189FTV_PWR_BASE_MAC, RTL8189FTV_PWR_CMD_WRITE,
	  BIT(2), 0 },
	{ 0x0006, RTL8189FTV_PWR_BASE_MAC, RTL8189FTV_PWR_CMD_POLLING,
	  BIT(1), BIT(1) },
	{ 0x0005, RTL8189FTV_PWR_BASE_MAC, RTL8189FTV_PWR_CMD_WRITE,
	  BIT(7), 0 },
	{ 0x0005, RTL8189FTV_PWR_BASE_MAC, RTL8189FTV_PWR_CMD_WRITE,
	  BIT(3), 0 },
	{ 0x0005, RTL8189FTV_PWR_BASE_MAC, RTL8189FTV_PWR_CMD_WRITE,
	  BIT(0), BIT(0) },
	{ 0x0005, RTL8189FTV_PWR_BASE_MAC, RTL8189FTV_PWR_CMD_POLLING,
	  BIT(0), 0 },
	{ 0x0027, RTL8189FTV_PWR_BASE_MAC, RTL8189FTV_PWR_CMD_WRITE,
	  0xff, 0x35 },
	{ 0, 0, RTL8189FTV_PWR_CMD_END, 0, 0 },
};

static const struct rtl8189ftv_pwrseq_entry rtl8189ftv_card_disable_flow[] = {
	{ 0x001f, RTL8189FTV_PWR_BASE_MAC, RTL8189FTV_PWR_CMD_WRITE,
	  0xff, 0x00 },
	{ 0x004e, RTL8189FTV_PWR_BASE_MAC, RTL8189FTV_PWR_CMD_WRITE,
	  BIT(7), 0 },
	{ 0x0027, RTL8189FTV_PWR_BASE_MAC, RTL8189FTV_PWR_CMD_WRITE,
	  0xff, 0x34 },
	{ 0x0005, RTL8189FTV_PWR_BASE_MAC, RTL8189FTV_PWR_CMD_WRITE,
	  BIT(1), BIT(1) },
	{ 0x0005, RTL8189FTV_PWR_BASE_MAC, RTL8189FTV_PWR_CMD_POLLING,
	  BIT(1), 0 },

	{ 0x0007, RTL8189FTV_PWR_BASE_MAC, RTL8189FTV_PWR_CMD_WRITE,
	  0xff, 0x00 },
	{ 0x0005, RTL8189FTV_PWR_BASE_MAC, RTL8189FTV_PWR_CMD_WRITE,
	  BIT(3) | BIT(4), BIT(3) },
	{ 0x0086, RTL8189FTV_PWR_BASE_SDIO, RTL8189FTV_PWR_CMD_WRITE,
	  BIT(0), BIT(0) },
	{ 0x0086, RTL8189FTV_PWR_BASE_SDIO, RTL8189FTV_PWR_CMD_POLLING,
	  BIT(1), 0 },
	{ 0, 0, RTL8189FTV_PWR_CMD_END, 0, 0 },
};

static u32 rtl8189ftv_pwrseq_addr(const struct rtl8189ftv_pwrseq_entry *entry)
{
	if (entry->base == RTL8189FTV_PWR_BASE_SDIO)
		return RTL8189FTV_SDIO_LOCAL_BASE | entry->offset;

	return entry->offset;
}

static int rtl8189ftv_pwrseq_run(struct rtl8189ftv_dev *rtl,
				 const struct rtl8189ftv_pwrseq_entry *flow)
{
	const struct rtl8189ftv_pwrseq_entry *entry;
	unsigned int i;
	unsigned int poll;
	u32 addr;
	u8 val;
	int ret;

	for (i = 0; ; i++) {
		entry = &flow[i];
		if (entry->cmd == RTL8189FTV_PWR_CMD_END)
			return 0;

		addr = rtl8189ftv_pwrseq_addr(entry);

		switch (entry->cmd) {
		case RTL8189FTV_PWR_CMD_WRITE:
			ret = rtl8189ftv_sdio_read8(rtl, addr, &val);
			if (ret)
				return ret;
			val = (val & ~entry->mask) |
			      (entry->value & entry->mask);
			ret = rtl8189ftv_sdio_write8(rtl, addr, val);
			if (ret)
				return ret;
			break;
		case RTL8189FTV_PWR_CMD_POLLING:
			for (poll = 0; poll < 5000; poll++) {
				ret = rtl8189ftv_sdio_read8(rtl, addr, &val);
				if (ret)
					return ret;
				if ((val & entry->mask) ==
				    (entry->value & entry->mask))
					break;
				usleep_range(10, 20);
			}
			if (poll == 5000) {
				dev_err(rtl->dev,
					"pwrseq polling timeout addr=0x%04x val=0x%02x\n",
					addr, val);
				return -ETIMEDOUT;
			}
			break;
		case RTL8189FTV_PWR_CMD_DELAY:
			if (entry->value)
				msleep(entry->offset);
			else
				udelay(entry->offset);
			break;
		default:
			break;
		}
	}
}

static int rtl8189ftv_power_on_check(struct rtl8189ftv_dev *rtl)
{
	u8 cr_bytes[4];
	u32 val_mix = 0;
	u32 val;
	unsigned int i;
	int ret;

	for (i = 0; i < 4; i++) {
		ret = rtl8189ftv_sdio_read8(rtl, RTL8189FTV_REG_CR + i,
					    &cr_bytes[i]);
		if (ret)
			return ret;
		if (cr_bytes[i] == 0xea) {
			dev_err(rtl->dev, "power-on check: REG_CR is 0xea\n");
			return -EIO;
		}
		val_mix |= (u32)cr_bytes[i] << (i * 8);
	}

	for (i = 0; i < 100; i++) {
		ret = rtl8189ftv_sdio_read32(rtl, RTL8189FTV_REG_CR, &val);
		if (ret)
			return ret;
		if (val == val_mix)
			goto test_reg;
	}

	dev_err(rtl->dev,
		"power-on check: CMD52/CMD53 mismatch val_mix=0x%08x val=0x%08x\n",
		val_mix, val);
	return -EIO;

test_reg:
	for (i = 0; i < 100; i++) {
		ret = rtl8189ftv_sdio_write32(rtl, 0x1b8, 0x12345678);
		if (ret)
			return ret;
		ret = rtl8189ftv_sdio_read32(rtl, 0x1b8, &val);
		if (ret)
			return ret;
		if (val == 0x12345678)
			return 0;
	}

	dev_err(rtl->dev, "power-on check: 0x1b8 test failed\n");
	return -EIO;
}

int rtl8189ftv_power_on(struct rtl8189ftv_dev *rtl)
{
	u16 cr;
	int attempt;
	int ret;

	for (attempt = 0; attempt < 2; attempt++) {
		if (!rtl->mac_power_on) {
			ret = rtl8189ftv_sdio_write8(rtl,
						     RTL8189FTV_REG_RSV_CTRL, 0);
			if (ret)
				return ret;

			ret = rtl8189ftv_pwrseq_run(rtl,
						    rtl8189ftv_card_enable_flow);
			if (ret) {
				dev_err(rtl->dev, "card enable flow failed: %d\n",
					ret);
				return ret;
			}
			rtl->mac_power_on = true;
		}

		ret = rtl8189ftv_sdio_write8(rtl, RTL8189FTV_REG_CR, 0x00);
		if (ret)
			return ret;

		ret = rtl8189ftv_sdio_read16(rtl, RTL8189FTV_REG_CR, &cr);
		if (ret)
			return ret;
		cr |= RTL8189FTV_CR_INIT_MASK;
		ret = rtl8189ftv_sdio_write16(rtl, RTL8189FTV_REG_CR, cr);
		if (ret)
			return ret;

		ret = rtl8189ftv_power_on_check(rtl);
		if (!ret)
			return 0;

		dev_warn(rtl->dev, "power-on check failed (attempt %d): %d\n",
			 attempt + 1, ret);
	}

	return ret;
}

int rtl8189ftv_reset_8051(struct rtl8189ftv_dev *rtl)
{
	u8 val;
	int ret;

	ret = rtl8189ftv_sdio_read8(rtl, RTL8189FTV_REG_RSV_CTRL + 1, &val);
	if (ret)
		return ret;
	ret = rtl8189ftv_sdio_write8(rtl, RTL8189FTV_REG_RSV_CTRL + 1,
				     val & ~RTL8189FTV_RSV_CTRL_IO_EN);
	if (ret)
		return ret;

	ret = rtl8189ftv_sdio_read8(rtl, RTL8189FTV_REG_SYS_FUNC_EN + 1, &val);
	if (ret)
		return ret;
	ret = rtl8189ftv_sdio_write8(rtl, RTL8189FTV_REG_SYS_FUNC_EN + 1,
				     val & ~RTL8189FTV_SYS_FUNC_EN_CPU);
	if (ret)
		return ret;

	ret = rtl8189ftv_sdio_read8(rtl, RTL8189FTV_REG_RSV_CTRL + 1, &val);
	if (ret)
		return ret;
	ret = rtl8189ftv_sdio_write8(rtl, RTL8189FTV_REG_RSV_CTRL + 1,
				     val | RTL8189FTV_RSV_CTRL_IO_EN);
	if (ret)
		return ret;

	ret = rtl8189ftv_sdio_read8(rtl, RTL8189FTV_REG_SYS_FUNC_EN + 1, &val);
	if (ret)
		return ret;
	return rtl8189ftv_sdio_write8(rtl, RTL8189FTV_REG_SYS_FUNC_EN + 1,
				      val | RTL8189FTV_SYS_FUNC_EN_CPU);
}

int rtl8189ftv_power_off(struct rtl8189ftv_dev *rtl)
{
	u8 val;
	int ret;

	ret = rtl8189ftv_sdio_read8(rtl, RTL8189FTV_REG_MCUFWDL, &val);
	if (ret)
		return ret;

	if (val & RTL8189FTV_MCUFWDL_RAM_DL_SEL) {
		ret = rtl8189ftv_sdio_write8(rtl,
					     RTL8189FTV_REG_HMETFR + 3, 0x20);
		if (ret)
			return ret;
		usleep_range(50, 100);
		ret = rtl8189ftv_reset_8051(rtl);
		if (ret)
			return ret;
	}

	ret = rtl8189ftv_sdio_read8(rtl, RTL8189FTV_REG_SYS_FUNC_EN + 1, &val);
	if (ret)
		return ret;
	ret = rtl8189ftv_sdio_write8(rtl, RTL8189FTV_REG_SYS_FUNC_EN + 1,
				     val & ~RTL8189FTV_SYS_FUNC_EN_CPU);
	if (ret)
		return ret;

	ret = rtl8189ftv_sdio_write8(rtl, RTL8189FTV_REG_MCUFWDL, 0);
	if (ret)
		return ret;

	rtl->mac_power_on = false;
	ret = rtl8189ftv_pwrseq_run(rtl, rtl8189ftv_card_disable_flow);
	if (ret)
		dev_err(rtl->dev, "card disable flow failed: %d\n", ret);

	return ret;
}
