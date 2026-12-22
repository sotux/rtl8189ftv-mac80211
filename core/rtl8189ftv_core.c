// SPDX-License-Identifier: GPL-2.0
#include <linux/kernel.h>
#include <linux/module.h>

#include "rtl8189ftv.h"
#include "rtl8189ftv_sdio.h"

unsigned int rtl8189ftv_debug;
module_param_named(debug, rtl8189ftv_debug, uint, 0644);
MODULE_PARM_DESC(debug, "Debug mask (bit0: RX, bit1: IRQ, bit2: TX, bit3: TX report/C2H, bit4: survey)");

static int __init rtl8189ftv_init(void)
{
	int ret;

	pr_info(RTL8189FTV_DRV_NAME ": loading\n");

	ret = rtl8189ftv_sdio_register();
	if (ret) {
		pr_err(RTL8189FTV_DRV_NAME ": failed to register SDIO driver: %d\n",
		       ret);
		return ret;
	}

	return 0;
}

static void __exit rtl8189ftv_exit(void)
{
	rtl8189ftv_sdio_unregister();
	pr_info(RTL8189FTV_DRV_NAME ": unloaded\n");
}

module_init(rtl8189ftv_init);
module_exit(rtl8189ftv_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("rtl8189ftv-mac80211 contributors");
MODULE_DESCRIPTION("RTL8189FTV SDIO mac80211 driver");
MODULE_VERSION("0.0.1");
