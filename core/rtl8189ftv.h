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

#define RTL8189FTV_REG_SYS_FUNC_EN		0x0002
#define RTL8189FTV_REG_RSV_CTRL			0x001c
#define RTL8189FTV_REG_MCUFWDL			0x0080
#define RTL8189FTV_REG_PWR_STATE		0x00a0
#define RTL8189FTV_REG_PWR_CTRL			0x00a3
#define RTL8189FTV_REG_SYS_CFG			0x00f0
#define RTL8189FTV_REG_CR			0x0100
#define RTL8189FTV_REG_HMETFR			0x01cc

#define RTL8189FTV_SYS_FUNC_EN_CPU		BIT(2)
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
#define RTL8189FTV_FW_NAME			"rtlwifi/rtl8188fufw.bin"

struct rtl8189ftv_dev {
	struct sdio_func *func;
	struct device *dev;
	u32 sys_cfg;
	bool mac_power_on;
	u16 fw_version;
	u16 fw_subversion;
	u16 fw_signature;
};

#endif /* _RTL8189FTV_H */
