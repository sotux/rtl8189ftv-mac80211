/* SPDX-License-Identifier: GPL-2.0 */
#ifndef _RTL8189FTV_H
#define _RTL8189FTV_H

#include <linux/device.h>
#include <linux/mmc/sdio_func.h>

#define RTL8189FTV_DRV_NAME		"rtl8189ftv"

#define RTL8189FTV_SDIO_VENDOR_ID	0x024c
#define RTL8189FTV_SDIO_DEVICE_ID	0xf179

struct rtl8189ftv_dev {
	struct sdio_func *func;
	struct device *dev;
};

#endif /* _RTL8189FTV_H */
