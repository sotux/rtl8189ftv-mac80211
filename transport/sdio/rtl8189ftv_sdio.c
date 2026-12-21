// SPDX-License-Identifier: GPL-2.0
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/mod_devicetable.h>
#include <linux/mmc/sdio_func.h>
#include <linux/mmc/sdio_ids.h>

#include "rtl8189ftv.h"
#include "rtl8189ftv_sdio.h"

static const struct sdio_device_id rtl8189ftv_sdio_ids[] = {
	{ SDIO_DEVICE(RTL8189FTV_SDIO_VENDOR_ID, RTL8189FTV_SDIO_DEVICE_ID) },
	{ /* sentinel */ }
};
MODULE_DEVICE_TABLE(sdio, rtl8189ftv_sdio_ids);

static int rtl8189ftv_probe(struct sdio_func *func,
			    const struct sdio_device_id *id)
{
	struct rtl8189ftv_dev *rtl;

	dev_info(&func->dev, RTL8189FTV_DRV_NAME ": probe %04x:%04x\n",
		 func->vendor, func->device);

	rtl = devm_kzalloc(&func->dev, sizeof(*rtl), GFP_KERNEL);
	if (!rtl)
		return -ENOMEM;

	rtl->func = func;
	rtl->dev = &func->dev;
	sdio_set_drvdata(func, rtl);

	return 0;
}

static void rtl8189ftv_remove(struct sdio_func *func)
{
	dev_info(&func->dev, RTL8189FTV_DRV_NAME ": remove\n");
	sdio_set_drvdata(func, NULL);
}

static struct sdio_driver rtl8189ftv_sdio_driver = {
	.name		= RTL8189FTV_DRV_NAME,
	.id_table	= rtl8189ftv_sdio_ids,
	.probe		= rtl8189ftv_probe,
	.remove		= rtl8189ftv_remove,
};

int rtl8189ftv_sdio_register(void)
{
	return sdio_register_driver(&rtl8189ftv_sdio_driver);
}

void rtl8189ftv_sdio_unregister(void)
{
	sdio_unregister_driver(&rtl8189ftv_sdio_driver);
}
