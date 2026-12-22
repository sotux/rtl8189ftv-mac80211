// SPDX-License-Identifier: GPL-2.0
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/mod_devicetable.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/mmc/sdio_func.h>
#include <linux/mmc/sdio_ids.h>
#include <net/mac80211.h>

#include "rtl8189ftv.h"
#include "rtl8189ftv_sdio.h"
#include "rtl8189ftv_pwrseq.h"
#include "rtl8189ftv_fw.h"
#include "rtl8189ftv_efuse.h"
#include "rtl8189ftv_mac.h"
#include "rtl8189ftv_phy.h"
#include "rtl8189ftv_rx.h"
#include "rtl8189ftv_tx.h"
#include "rtl8189ftv_crypto.h"
#include "rtl8189ftv_survey.h"
#include "rtl8189ftv_ops.h"

#define RTL8189FTV_SDIO_LOCAL_DEVICE_ID	0
#define RTL8189FTV_SDIO_TX_HIQ_DEVICE_ID	4
#define RTL8189FTV_SDIO_TX_MIQ_DEVICE_ID	5
#define RTL8189FTV_SDIO_TX_LOQ_DEVICE_ID	6
#define RTL8189FTV_SDIO_RX0FF_DEVICE_ID	7
#define RTL8189FTV_SDIO_IOREG_DEVICE_ID	8

static u16 rtl8189ftv_le16(const u8 *buf)
{
	return (u16)buf[0] | ((u16)buf[1] << 8);
}

static u32 rtl8189ftv_le32(const u8 *buf)
{
	return (u32)buf[0] | ((u32)buf[1] << 8) |
	       ((u32)buf[2] << 16) | ((u32)buf[3] << 24);
}

static u32 rtl8189ftv_sdio_map_addr(u32 addr, u8 *device_id, u16 *offset)
{
	switch (addr >> 16) {
	case RTL8189FTV_SDIO_LOCAL_BASE >> 16:
		*device_id = RTL8189FTV_SDIO_LOCAL_DEVICE_ID;
		*offset = addr & 0x0fff;
		break;
	case RTL8189FTV_SDIO_IOREG_BASE >> 16:
		*device_id = RTL8189FTV_SDIO_IOREG_DEVICE_ID;
		*offset = addr & 0x7fff;
		break;
	case RTL8189FTV_SDIO_TX_HIQ_BASE >> 16:
		*device_id = RTL8189FTV_SDIO_TX_HIQ_DEVICE_ID;
		*offset = addr & 0x1fff;
		break;
	case RTL8189FTV_SDIO_TX_MIQ_BASE >> 16:
		*device_id = RTL8189FTV_SDIO_TX_MIQ_DEVICE_ID;
		*offset = addr & 0x1fff;
		break;
	case RTL8189FTV_SDIO_TX_LOQ_BASE >> 16:
		*device_id = RTL8189FTV_SDIO_TX_LOQ_DEVICE_ID;
		*offset = addr & 0x1fff;
		break;
	case RTL8189FTV_SDIO_RX0FF_BASE >> 16:
		*device_id = RTL8189FTV_SDIO_RX0FF_DEVICE_ID;
		*offset = addr & 0x0003;
		break;
	default:
		*device_id = RTL8189FTV_SDIO_IOREG_DEVICE_ID;
		*offset = addr & 0x7fff;
		break;
	}

	return ((u32)*device_id << 13) | *offset;
}

static bool rtl8189ftv_sdio_force_cmd52(struct rtl8189ftv_dev *rtl,
					u8 device_id, u16 offset)
{
	if (device_id == RTL8189FTV_SDIO_IOREG_DEVICE_ID && offset < 0x100)
		return true;

	return !rtl->mac_power_on;
}

static int rtl8189ftv_sdio_cmd52_read(struct sdio_func *func, u32 addr,
				      u8 *buf, size_t len)
{
	int err = 0;
	size_t i;

	for (i = 0; i < len; i++) {
		buf[i] = sdio_readb(func, addr + i, &err);
		if (err)
			return err;
	}

	return 0;
}

static int rtl8189ftv_sdio_cmd52_write(struct sdio_func *func, u32 addr,
				       const u8 *buf, size_t len)
{
	int err = 0;
	size_t i;

	for (i = 0; i < len; i++) {
		sdio_writeb(func, buf[i], addr + i, &err);
		if (err)
			return err;
	}

	return 0;
}

int rtl8189ftv_sdio_read8(struct rtl8189ftv_dev *rtl, u32 addr, u8 *val)
{
	u8 device_id;
	u16 offset;
	u32 ftaddr;
	int err;

	ftaddr = rtl8189ftv_sdio_map_addr(addr, &device_id, &offset);

	sdio_claim_host(rtl->func);
	*val = sdio_readb(rtl->func, ftaddr, &err);
	sdio_release_host(rtl->func);

	if (err)
		dev_err(rtl->dev, "read8 0x%05x failed: %d\n", addr, err);

	return err;
}

int rtl8189ftv_sdio_read16(struct rtl8189ftv_dev *rtl, u32 addr, u16 *val)
{
	u8 device_id;
	u16 offset;
	u32 ftaddr;
	u8 buf[2];
	int err;

	ftaddr = rtl8189ftv_sdio_map_addr(addr, &device_id, &offset);

	sdio_claim_host(rtl->func);
	err = rtl8189ftv_sdio_cmd52_read(rtl->func, ftaddr, buf, sizeof(buf));
	sdio_release_host(rtl->func);

	if (err) {
		dev_err(rtl->dev, "read16 0x%05x failed: %d\n", addr, err);
		return err;
	}

	*val = rtl8189ftv_le16(buf);
	return 0;
}

int rtl8189ftv_sdio_read32(struct rtl8189ftv_dev *rtl, u32 addr, u32 *val)
{
	u8 buf[8];
	u8 device_id;
	u16 offset;
	u32 ftaddr;
	u32 shift;
	int err;

	ftaddr = rtl8189ftv_sdio_map_addr(addr, &device_id, &offset);

	if (rtl8189ftv_sdio_force_cmd52(rtl, device_id, offset)) {
		sdio_claim_host(rtl->func);
		err = rtl8189ftv_sdio_cmd52_read(rtl->func, ftaddr, buf, 4);
		sdio_release_host(rtl->func);
		if (err) {
			dev_err(rtl->dev, "read32 0x%05x failed: %d\n", addr, err);
			return err;
		}

		*val = rtl8189ftv_le32(buf);
		return 0;
	}

	shift = ftaddr & 0x3;
	if (shift == 0) {
		sdio_claim_host(rtl->func);
		*val = sdio_readl(rtl->func, ftaddr, &err);
		sdio_release_host(rtl->func);
	} else {
		sdio_claim_host(rtl->func);
		err = sdio_memcpy_fromio(rtl->func, buf, ftaddr & ~0x3U, 8);
		sdio_release_host(rtl->func);
		if (!err)
			*val = rtl8189ftv_le32(buf + shift);
	}

	if (err)
		dev_err(rtl->dev, "read32 0x%05x failed: %d\n", addr, err);

	return err;
}

int rtl8189ftv_sdio_readn(struct rtl8189ftv_dev *rtl, u32 addr, void *buf,
			  size_t len)
{
	u8 device_id;
	u16 offset;
	u32 ftaddr;
	u32 shift;
	u8 *tmp;
	int err;

	if (!len)
		return 0;

	ftaddr = rtl8189ftv_sdio_map_addr(addr, &device_id, &offset);

	if (rtl8189ftv_sdio_force_cmd52(rtl, device_id, offset)) {
		sdio_claim_host(rtl->func);
		err = rtl8189ftv_sdio_cmd52_read(rtl->func, ftaddr, buf, len);
		sdio_release_host(rtl->func);
		if (err)
			dev_err(rtl->dev, "readn 0x%05x len %zu failed: %d\n",
				addr, len, err);
		return err;
	}

	shift = ftaddr & 0x3;
	if (shift == 0) {
		sdio_claim_host(rtl->func);
		err = sdio_memcpy_fromio(rtl->func, buf, ftaddr, len);
		sdio_release_host(rtl->func);
		if (err)
			dev_err(rtl->dev, "readn 0x%05x len %zu failed: %d\n",
				addr, len, err);
		return err;
	}

	tmp = kmalloc(shift + len, GFP_KERNEL);
	if (!tmp)
		return -ENOMEM;

	sdio_claim_host(rtl->func);
	err = sdio_memcpy_fromio(rtl->func, tmp, ftaddr & ~0x3U,
				 shift + len);
	sdio_release_host(rtl->func);

	if (!err)
		memcpy(buf, tmp + shift, len);
	else
		dev_err(rtl->dev, "readn 0x%05x len %zu failed: %d\n",
			addr, len, err);

	kfree(tmp);
	return err;
}

int rtl8189ftv_sdio_write8(struct rtl8189ftv_dev *rtl, u32 addr, u8 val)
{
	u8 device_id;
	u16 offset;
	u32 ftaddr;
	int err = 0;

	ftaddr = rtl8189ftv_sdio_map_addr(addr, &device_id, &offset);

	sdio_claim_host(rtl->func);
	sdio_writeb(rtl->func, val, ftaddr, &err);
	sdio_release_host(rtl->func);

	if (err)
		dev_err(rtl->dev, "write8 0x%05x failed: %d\n", addr, err);

	return err;
}

int rtl8189ftv_sdio_write16(struct rtl8189ftv_dev *rtl, u32 addr, u16 val)
{
	u8 device_id;
	u16 offset;
	u32 ftaddr;
	u8 buf[2] = { val & 0xff, (val >> 8) & 0xff };
	int err;

	ftaddr = rtl8189ftv_sdio_map_addr(addr, &device_id, &offset);

	sdio_claim_host(rtl->func);
	err = rtl8189ftv_sdio_cmd52_write(rtl->func, ftaddr, buf, sizeof(buf));
	sdio_release_host(rtl->func);

	if (err)
		dev_err(rtl->dev, "write16 0x%05x failed: %d\n", addr, err);

	return err;
}

int rtl8189ftv_sdio_write32(struct rtl8189ftv_dev *rtl, u32 addr, u32 val)
{
	u8 device_id;
	u16 offset;
	u32 ftaddr;
	u8 buf[4] = {
		val & 0xff, (val >> 8) & 0xff,
		(val >> 16) & 0xff, (val >> 24) & 0xff,
	};
	int err;

	ftaddr = rtl8189ftv_sdio_map_addr(addr, &device_id, &offset);

	if (rtl8189ftv_sdio_force_cmd52(rtl, device_id, offset) ||
	    (ftaddr & 0x3)) {
		sdio_claim_host(rtl->func);
		err = rtl8189ftv_sdio_cmd52_write(rtl->func, ftaddr, buf,
						  sizeof(buf));
		sdio_release_host(rtl->func);
	} else {
		sdio_claim_host(rtl->func);
		sdio_writel(rtl->func, val, ftaddr, &err);
		sdio_release_host(rtl->func);
	}

	if (err)
		dev_err(rtl->dev, "write32 0x%05x failed: %d\n", addr, err);

	return err;
}

int rtl8189ftv_sdio_writen(struct rtl8189ftv_dev *rtl, u32 addr,
			   const void *buf, size_t len)
{
	u8 device_id;
	u16 offset;
	u32 ftaddr;
	int err;

	if (!len)
		return 0;

	ftaddr = rtl8189ftv_sdio_map_addr(addr, &device_id, &offset);

	if (rtl8189ftv_sdio_force_cmd52(rtl, device_id, offset) ||
	    (ftaddr & 0x3)) {
		sdio_claim_host(rtl->func);
		err = rtl8189ftv_sdio_cmd52_write(rtl->func, ftaddr, buf, len);
		sdio_release_host(rtl->func);
	} else {
		sdio_claim_host(rtl->func);
		err = sdio_memcpy_toio(rtl->func, ftaddr, (void *)buf, len);
		sdio_release_host(rtl->func);
	}

	if (err)
		dev_err(rtl->dev, "writen 0x%05x len %zu failed: %d\n",
			addr, len, err);

	return err;
}

#define RTL8189FTV_SDIO_BLOCK_SIZE	512
#define RTL8189FTV_SDIO_RX0FF_DEVICE_ID	7

int rtl8189ftv_sdio_local_read_raw(struct rtl8189ftv_dev *rtl, u16 offset,
				   void *buf, size_t len)
{
	u8 *p = buf;
	int err = 0;
	size_t i;

	for (i = 0; i < len; i++) {
		p[i] = sdio_readb(rtl->func, offset + i, &err);
		if (err)
			return err;
	}

	return 0;
}

int rtl8189ftv_sdio_local_write_raw(struct rtl8189ftv_dev *rtl, u16 offset,
				    const void *buf, size_t len)
{
	const u8 *p = buf;
	int err = 0;
	size_t i;

	for (i = 0; i < len; i++) {
		sdio_writeb(rtl->func, p[i], offset + i, &err);
		if (err)
			return err;
	}

	return 0;
}

int rtl8189ftv_sdio_local_read(struct rtl8189ftv_dev *rtl, u16 offset,
			       void *buf, size_t len)
{
	int err;

	sdio_claim_host(rtl->func);
	if (len >= 4 && !(offset & 3) && !(len & 3))
		err = sdio_memcpy_fromio(rtl->func, buf, offset, len);
	else
		err = rtl8189ftv_sdio_local_read_raw(rtl, offset, buf, len);
	sdio_release_host(rtl->func);

	if (err)
		dev_err(rtl->dev, "local read 0x%04x len %zu failed: %d\n",
			offset, len, err);
	return err;
}

int rtl8189ftv_sdio_local_write(struct rtl8189ftv_dev *rtl, u16 offset,
				const void *buf, size_t len)
{
	int err;

	sdio_claim_host(rtl->func);
	if (len >= 4 && !(offset & 3) && !(len & 3))
		err = sdio_memcpy_toio(rtl->func, offset, (void *)buf, len);
	else
		err = rtl8189ftv_sdio_local_write_raw(rtl, offset, buf, len);
	sdio_release_host(rtl->func);

	if (err)
		dev_err(rtl->dev, "local write 0x%04x len %zu failed: %d\n",
			offset, len, err);
	return err;
}

int rtl8189ftv_sdio_read_rx_fifo(struct rtl8189ftv_dev *rtl, u32 seq,
				 void *buf, size_t len)
{
	u32 ftaddr;
	u32 readlen;
	int err;

	if (!len)
		return 0;

	readlen = (len + 3) & ~3U;
	if (readlen > RTL8189FTV_SDIO_BLOCK_SIZE)
		readlen = round_up(readlen, RTL8189FTV_SDIO_BLOCK_SIZE);

	ftaddr = ((u32)RTL8189FTV_SDIO_RX0FF_DEVICE_ID << 13) | (seq & 0x3);

	sdio_claim_host(rtl->func);
	err = sdio_memcpy_fromio(rtl->func, buf, ftaddr, readlen);
	sdio_release_host(rtl->func);

	if (err)
		dev_err(rtl->dev,
			"rx fifo read seq %u len %zu (readlen %u) failed: %d\n",
			seq & 0x3, len, readlen, err);
	return err;
}

int rtl8189ftv_sdio_write_tx_fifo(struct rtl8189ftv_dev *rtl, u8 device_id,
				  const void *buf, size_t len)
{
	u32 ftaddr;
	u32 writelen;
	u32 fifo_len;
	int err;

	if (!len)
		return 0;

	if (device_id < RTL8189FTV_SDIO_TX_HIQ_DEVICE_ID ||
	    device_id > RTL8189FTV_SDIO_TX_LOQ_DEVICE_ID)
		return -EINVAL;

	fifo_len = (len + 3) & ~3U;
	if (fifo_len > RTL8189FTV_SDIO_BLOCK_SIZE)
		writelen = round_up(fifo_len, RTL8189FTV_SDIO_BLOCK_SIZE);
	else
		writelen = fifo_len;

	ftaddr = ((u32)device_id << 13) | ((fifo_len >> 2) & 0x1fff);

	sdio_claim_host(rtl->func);
	err = sdio_memcpy_toio(rtl->func, ftaddr, (void *)buf, writelen);
	sdio_release_host(rtl->func);

	if (err)
		dev_err(rtl->dev,
			"tx fifo write dev %u len %zu (fifo_len %u writelen %u) failed: %d\n",
			device_id, len, fifo_len, writelen, err);
	return err;
}

int rtl8189ftv_sdio_claim_irq(struct rtl8189ftv_dev *rtl,
			      void (*handler)(struct sdio_func *func))
{
	int ret;

	sdio_claim_host(rtl->func);
	ret = sdio_claim_irq(rtl->func, handler);
	sdio_release_host(rtl->func);
	return ret;
}

void rtl8189ftv_sdio_release_irq(struct rtl8189ftv_dev *rtl)
{
	sdio_claim_host(rtl->func);
	sdio_release_irq(rtl->func);
	sdio_release_host(rtl->func);
}

static const char *rtl8189ftv_vendor_name(u8 vendor)
{
	switch (vendor) {
	case 0:
		return "TSMC";
	case 1:
		return "SMIC";
	case 2:
		return "UMC";
	default:
		return "unknown";
	}
}

static int rtl8189ftv_sdio_identify_chip(struct rtl8189ftv_dev *rtl)
{
	u32 sys_cfg;
	u8 cut;
	u8 vendor;
	int ret;

	ret = rtl8189ftv_sdio_read32(rtl, RTL8189FTV_REG_SYS_CFG, &sys_cfg);
	if (ret)
		return ret;

	if (sys_cfg == 0xffffffff) {
		dev_err(rtl->dev, "invalid REG_SYS_CFG value 0x%08x\n", sys_cfg);
		return -ENODEV;
	}

	rtl->sys_cfg = sys_cfg;
	cut = (sys_cfg & RTL8189FTV_CHIP_VER_RTL_MASK) >>
	      RTL8189FTV_CHIP_VER_RTL_SHIFT;
	vendor = (sys_cfg & RTL8189FTV_EXT_VENDOR_ID) >>
		 RTL8189FTV_EXT_VENDOR_ID_SHIFT;
	rtl->chip_cut = cut;
	rtl->chip_vendor = vendor;

	dev_info(rtl->dev,
		 "RTL8189FTV detected: sys_cfg=0x%08x type=%s cut=%c vendor=%s rf=1T1R\n",
		 sys_cfg, (sys_cfg & RTL8189FTV_RTL_ID) ? "test" : "normal",
		 cut <= 25 ? 'A' + cut : '?', rtl8189ftv_vendor_name(vendor));

	return 0;
}

static const struct sdio_device_id rtl8189ftv_sdio_ids[] = {
	{ SDIO_DEVICE(RTL8189FTV_SDIO_VENDOR_ID, RTL8189FTV_SDIO_DEVICE_ID) },
	{ /* sentinel */ }
};
MODULE_DEVICE_TABLE(sdio, rtl8189ftv_sdio_ids);

static int rtl8189ftv_probe(struct sdio_func *func,
			    const struct sdio_device_id *id)
{
	struct ieee80211_hw *hw;
	struct rtl8189ftv_dev *rtl;
	int ret;

	hw = ieee80211_alloc_hw(sizeof(*rtl), &rtl8189ftv_ops);
	if (!hw)
		return -ENOMEM;

	rtl = hw->priv;
	rtl->func = func;
	rtl->dev = &func->dev;
	rtl->hw = hw;
	rtl->mac_power_on = false;

	sdio_claim_host(func);
	ret = sdio_enable_func(func);
	if (ret) {
		dev_err(&func->dev, "sdio_enable_func failed: %d\n", ret);
		goto err_release;
	}

	ret = sdio_set_block_size(func, 512);
	if (ret) {
		dev_err(&func->dev, "sdio_set_block_size failed: %d\n", ret);
		sdio_disable_func(func);
		goto err_release;
	}
	sdio_release_host(func);

	ret = rtl8189ftv_power_on(rtl);
	if (ret) {
		dev_err(&func->dev, "power on failed: %d\n", ret);
		goto err_power_off;
	}

	ret = rtl8189ftv_sdio_identify_chip(rtl);
	if (ret) {
		dev_err(&func->dev, "chip identification failed: %d\n", ret);
		goto err_power_off;
	}

	ret = rtl8189ftv_fw_download(rtl);
	if (ret) {
		dev_err(&func->dev, "firmware download failed: %d\n", ret);
		goto err_power_off;
	}

	ret = rtl8189ftv_efuse_read(rtl);
	if (ret) {
		dev_err(&func->dev, "efuse read failed: %d\n", ret);
		goto err_power_off;
	}

	ret = rtl8189ftv_mac_init(rtl);
	if (ret) {
		dev_err(&func->dev, "MAC init failed: %d\n", ret);
		goto err_power_off;
	}

	ret = rtl8189ftv_phy_init(rtl);
	if (ret) {
		dev_err(&func->dev, "PHY init failed: %d\n", ret);
		goto err_power_off;
	}

	ret = rtl8189ftv_mac_init_queues(rtl);
	if (ret) {
		dev_err(&func->dev, "queue/LLT init failed: %d\n", ret);
		goto err_power_off;
	}

	ret = rtl8189ftv_mac_init_tx(rtl);
	if (ret) {
		dev_err(&func->dev, "TX MAC init failed: %d\n", ret);
		goto err_power_off;
	}

	ret = rtl8189ftv_rx_init(rtl);
	if (ret) {
		dev_err(&func->dev, "RX init failed: %d\n", ret);
		goto err_power_off;
	}

	ret = rtl8189ftv_tx_init(rtl);
	if (ret) {
		dev_err(&func->dev, "TX init failed: %d\n", ret);
		goto err_rx_cleanup;
	}

	rtl->wq = alloc_workqueue(RTL8189FTV_DRV_NAME,
				   WQ_HIGHPRI | WQ_MEM_RECLAIM, 0);
	if (!rtl->wq) {
		ret = -ENOMEM;
		dev_err(&func->dev, "workqueue allocation failed\n");
		goto err_tx_cleanup;
	}

	ret = rtl8189ftv_crypto_init(rtl);
	if (ret) {
		dev_err(&func->dev, "crypto init failed: %d\n", ret);
		goto err_tx_cleanup;
	}
	rtl8189ftv_survey_init(rtl);

	ret = rtl8189ftv_wifi_register(rtl);
	if (ret) {
		dev_err(&func->dev, "mac80211 registration failed: %d\n", ret);
		goto err_crypto_cleanup;
	}

	sdio_set_drvdata(func, rtl);
	dev_info(&func->dev, RTL8189FTV_DRV_NAME ": probed %04x:%04x\n",
		 func->vendor, func->device);

	return 0;

err_crypto_cleanup:
	rtl8189ftv_crypto_cleanup(rtl);
err_tx_cleanup:
	rtl8189ftv_tx_cleanup(rtl);
err_rx_cleanup:
	rtl8189ftv_rx_cleanup(rtl);
	if (rtl->wq) {
		destroy_workqueue(rtl->wq);
		rtl->wq = NULL;
	}
err_power_off:
	rtl8189ftv_wifi_unregister(rtl);
	rtl8189ftv_power_off(rtl);

	sdio_claim_host(func);
	sdio_disable_func(func);
	sdio_release_host(func);
	ieee80211_free_hw(hw);
	return ret;

err_release:
	sdio_release_host(func);
	ieee80211_free_hw(hw);
	return ret;
}

static void rtl8189ftv_remove(struct sdio_func *func)
{
	struct ieee80211_hw *hw;
	struct rtl8189ftv_dev *rtl = sdio_get_drvdata(func);

	dev_info(&func->dev, RTL8189FTV_DRV_NAME ": remove\n");

	if (rtl) {
		hw = rtl->hw;
		rtl8189ftv_wifi_unregister(rtl);
		rtl8189ftv_crypto_cleanup(rtl);
		rtl8189ftv_tx_cleanup(rtl);
		rtl8189ftv_rx_cleanup(rtl);
		destroy_workqueue(rtl->wq);
		rtl->wq = NULL;
		rtl8189ftv_power_off(rtl);

		sdio_set_drvdata(func, NULL);

		sdio_claim_host(func);
		sdio_disable_func(func);
		sdio_release_host(func);
		ieee80211_free_hw(hw);
		return;
	}

	sdio_set_drvdata(func, NULL);

	sdio_claim_host(func);
	sdio_disable_func(func);
	sdio_release_host(func);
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
