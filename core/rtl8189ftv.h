/* SPDX-License-Identifier: GPL-2.0 */
#ifndef _RTL8189FTV_H
#define _RTL8189FTV_H

#include <linux/bits.h>
#include <linux/device.h>
#include <linux/mmc/sdio_func.h>
#include <linux/types.h>

#define RTL8189FTV_DRV_NAME		"rtl8189ftv"

#define RTL8189FTV_SDIO_VENDOR_ID	0x024c
#define RTL8189FTV_SDIO_DEVICE_ID	0xf179

#define RTL8189FTV_REG_SYS_CFG			0x00f0
#define RTL8189FTV_CHIP_VER_RTL_MASK		GENMASK(15, 12)
#define RTL8189FTV_CHIP_VER_RTL_SHIFT		12
#define RTL8189FTV_EXT_VENDOR_ID		(BIT(19) | BIT(18))
#define RTL8189FTV_EXT_VENDOR_ID_SHIFT		18
#define RTL8189FTV_RTL_ID			BIT(23)

struct rtl8189ftv_dev {
	struct sdio_func *func;
	struct device *dev;
	u32 sys_cfg;
	bool mac_power_on;
};

#endif /* _RTL8189FTV_H */
