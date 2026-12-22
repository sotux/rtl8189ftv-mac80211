// SPDX-License-Identifier: GPL-2.0
#include <linux/delay.h>
#include <linux/errno.h>
#include <linux/firmware.h>
#include <linux/jiffies.h>
#include <linux/kernel.h>
#include <linux/module.h>

#include "rtl8189ftv.h"
#include "rtl8189ftv_sdio.h"
#include "rtl8189ftv_pwrseq.h"
#include "rtl8189ftv_fw.h"

#define RTL8189FTV_FW_HDR_SIZE			32

MODULE_FIRMWARE(RTL8189FTV_FW_NAME);
MODULE_FIRMWARE(RTL8189FTV_FW_FALLBACK_NAME);

static u16 rtl8189ftv_fw_le16(const u8 *buf)
{
	return (u16)buf[0] | ((u16)buf[1] << 8);
}

static u32 rtl8189ftv_fw_le32(const u8 *buf)
{
	return (u32)buf[0] | ((u32)buf[1] << 8) |
	       ((u32)buf[2] << 16) | ((u32)buf[3] << 24);
}

static int rtl8189ftv_fw_download_enable(struct rtl8189ftv_dev *rtl,
					 bool enable)
{
	u8 val;
	unsigned int count;
	int ret;

	if (!enable) {
		ret = rtl8189ftv_sdio_read8(rtl, RTL8189FTV_REG_MCUFWDL, &val);
		if (ret)
			return ret;
		return rtl8189ftv_sdio_write8(rtl, RTL8189FTV_REG_MCUFWDL,
					      val & ~RTL8189FTV_MCUFWDL_EN);
	}

	ret = rtl8189ftv_sdio_read8(rtl, RTL8189FTV_REG_SYS_FUNC_EN + 1, &val);
	if (ret)
		return ret;
	ret = rtl8189ftv_sdio_write8(rtl, RTL8189FTV_REG_SYS_FUNC_EN + 1,
				     val | RTL8189FTV_SYS_FUNC_EN_CPU);
	if (ret)
		return ret;

	ret = rtl8189ftv_sdio_read8(rtl, RTL8189FTV_REG_MCUFWDL, &val);
	if (ret)
		return ret;
	ret = rtl8189ftv_sdio_write8(rtl, RTL8189FTV_REG_MCUFWDL,
				     val | RTL8189FTV_MCUFWDL_EN);
	if (ret)
		return ret;

	for (count = 0; count < 100; count++) {
		ret = rtl8189ftv_sdio_read8(rtl, RTL8189FTV_REG_MCUFWDL,
					    &val);
		if (ret)
			return ret;
		if (val & RTL8189FTV_MCUFWDL_EN)
			break;
		ret = rtl8189ftv_sdio_write8(rtl, RTL8189FTV_REG_MCUFWDL,
					     val | RTL8189FTV_MCUFWDL_EN);
		if (ret)
			return ret;
		usleep_range(1000, 1500);
	}

	if (count == 100) {
		dev_err(rtl->dev, "FWDL enable timeout\n");
		return -ETIMEDOUT;
	}

	ret = rtl8189ftv_sdio_read8(rtl, RTL8189FTV_REG_MCUFWDL + 2, &val);
	if (ret)
		return ret;
	return rtl8189ftv_sdio_write8(rtl, RTL8189FTV_REG_MCUFWDL + 2,
				      val & ~RTL8189FTV_MCUFWDL_RESET_CPU);
}

static int rtl8189ftv_fw_write_block(struct rtl8189ftv_dev *rtl,
				     const u8 *buf, u32 size)
{
	u32 i;
	int ret;

	for (i = 0; i + 4 <= size; i += 4) {
		ret = rtl8189ftv_sdio_write32(rtl,
					      RTL8189FTV_FW_START_ADDRESS + i,
					      rtl8189ftv_fw_le32(buf + i));
		if (ret)
			return ret;
	}

	for (; i < size; i++) {
		ret = rtl8189ftv_sdio_write8(rtl,
					     RTL8189FTV_FW_START_ADDRESS + i,
					     buf[i]);
		if (ret)
			return ret;
	}

	return 0;
}

static int rtl8189ftv_fw_write_page(struct rtl8189ftv_dev *rtl, u32 page,
				    const u8 *buf, u32 size)
{
	u8 val;
	int ret;

	ret = rtl8189ftv_sdio_read8(rtl, RTL8189FTV_REG_MCUFWDL + 2, &val);
	if (ret)
		return ret;
	val = (val & ~RTL8189FTV_MCUFWDL_PAGE_MASK) |
	      (page & RTL8189FTV_MCUFWDL_PAGE_MASK);
	ret = rtl8189ftv_sdio_write8(rtl, RTL8189FTV_REG_MCUFWDL + 2, val);
	if (ret)
		return ret;

	return rtl8189ftv_fw_write_block(rtl, buf, size);
}

static int rtl8189ftv_fw_write_image(struct rtl8189ftv_dev *rtl,
				     const u8 *buf, u32 size)
{
	u32 offset = 0;
	u32 page = 0;
	u32 chunk;
	int ret;

	while (offset < size) {
		chunk = min_t(u32, size - offset, RTL8189FTV_FW_PAGE_SIZE);
		ret = rtl8189ftv_fw_write_page(rtl, page, buf + offset, chunk);
		if (ret)
			return ret;
		offset += chunk;
		page++;
	}

	return 0;
}

static int rtl8189ftv_fw_poll_chksum(struct rtl8189ftv_dev *rtl)
{
	unsigned long start = jiffies;
	u32 val = 0;
	unsigned int count = 0;
	int ret;

	do {
		count++;
		ret = rtl8189ftv_sdio_read32(rtl, RTL8189FTV_REG_MCUFWDL,
					     &val);
		if (ret)
			return ret;
		if (val & RTL8189FTV_MCUFWDL_CHKSUM_RPT)
			return 0;
		usleep_range(50, 100);
	} while (time_before(jiffies, start + msecs_to_jiffies(50)) ||
		 count < 5);

	dev_err(rtl->dev, "FWDL checksum timeout MCUFWDL=0x%08x\n", val);
	return -ETIMEDOUT;
}

static int rtl8189ftv_fw_free_to_go(struct rtl8189ftv_dev *rtl)
{
	const u32 expected = RTL8189FTV_MCUFWDL_RDY |
			     RTL8189FTV_MCUFWDL_CHKSUM_RPT |
			     RTL8189FTV_MCUFWDL_WINTINI_RDY |
			     RTL8189FTV_MCUFWDL_RAM_DL_SEL;
	unsigned long start = jiffies;
	u32 val;
	unsigned int count = 0;
	int ret;

	ret = rtl8189ftv_sdio_read32(rtl, RTL8189FTV_REG_MCUFWDL, &val);
	if (ret)
		return ret;
	val |= RTL8189FTV_MCUFWDL_RDY;
	val &= ~RTL8189FTV_MCUFWDL_WINTINI_RDY;
	ret = rtl8189ftv_sdio_write32(rtl, RTL8189FTV_REG_MCUFWDL, val);
	if (ret)
		return ret;

	ret = rtl8189ftv_reset_8051(rtl);
	if (ret)
		return ret;

	do {
		count++;
		ret = rtl8189ftv_sdio_read32(rtl, RTL8189FTV_REG_MCUFWDL,
					     &val);
		if (ret)
			return ret;
		if ((val & expected) == expected) {
			dev_info(rtl->dev, "firmware ready: MCUFWDL=0x%08x\n",
				 val);
			return 0;
		}
		usleep_range(50, 100);
	} while (time_before(jiffies, start + msecs_to_jiffies(200)) ||
		 count < 10);

	dev_err(rtl->dev, "FWDL ready timeout MCUFWDL=0x%08x\n", val);
	return -ETIMEDOUT;
}

int rtl8189ftv_fw_download(struct rtl8189ftv_dev *rtl)
{
	const struct firmware *fw;
	const char *fw_name = RTL8189FTV_FW_NAME;
	const u8 *data;
	size_t len;
	unsigned long start;
	u16 signature, version, subversion;
	u8 val;
	unsigned int attempt = 0;
	u32 elapsed;
	int ret;

	ret = request_firmware(&fw, RTL8189FTV_FW_NAME, rtl->dev);
	if (ret == -ENOENT) {
		dev_warn(rtl->dev,
			 "firmware %s not found, falling back to %s\n",
			 RTL8189FTV_FW_NAME, RTL8189FTV_FW_FALLBACK_NAME);
		ret = request_firmware(&fw, RTL8189FTV_FW_FALLBACK_NAME, rtl->dev);
		if (!ret)
			fw_name = RTL8189FTV_FW_FALLBACK_NAME;
	}
	if (ret) {
		dev_err(rtl->dev,
			"failed to load firmware %s: %d (install the bundled rtl8189ftv firmware to /lib/firmware/rtlwifi/)\n",
			RTL8189FTV_FW_NAME, ret);
		return ret;
	}

	dev_info(rtl->dev, "using firmware %s (%zu bytes)\n",
		 fw_name, fw->size);

	data = fw->data;
	len = fw->size;
	if (len < RTL8189FTV_FW_HDR_SIZE) {
		dev_err(rtl->dev, "firmware too small: %zu bytes\n", len);
		ret = -EINVAL;
		goto out;
	}

	signature = rtl8189ftv_fw_le16(data);
	version = rtl8189ftv_fw_le16(data + 4);
	subversion = rtl8189ftv_fw_le16(data + 6);

	dev_info(rtl->dev,
		 "firmware header: sig=0x%04x ver=0x%04x subver=0x%04x date=%02x/%02x %02x:%02x\n",
		 signature, version, subversion, data[8], data[9],
		 data[10], data[11]);

	if ((signature & 0xfff0) == 0x88f0) {
		data += RTL8189FTV_FW_HDR_SIZE;
		len -= RTL8189FTV_FW_HDR_SIZE;
	}

	if (!len || len > RTL8189FTV_FW_SIZE) {
		dev_err(rtl->dev, "invalid firmware size: %zu bytes\n", len);
		ret = -EINVAL;
		goto out;
	}

	ret = rtl8189ftv_sdio_read8(rtl, RTL8189FTV_REG_PWR_CTRL, &val);
	if (ret)
		goto out;
	ret = rtl8189ftv_sdio_write8(rtl, RTL8189FTV_REG_PWR_CTRL,
				     (val & 0xf8) | 0x02);
	if (ret)
		goto out;

	ret = rtl8189ftv_sdio_read8(rtl, RTL8189FTV_REG_PWR_STATE, &val);
	if (ret)
		goto out;
	dev_dbg(rtl->dev, "power state 0x%02x\n", val & 0x03);

	ret = rtl8189ftv_sdio_read8(rtl, RTL8189FTV_REG_MCUFWDL, &val);
	if (ret)
		goto out;
	if (val & RTL8189FTV_MCUFWDL_RAM_DL_SEL) {
		ret = rtl8189ftv_sdio_write8(rtl, RTL8189FTV_REG_MCUFWDL, 0);
		if (ret)
			goto out;
		ret = rtl8189ftv_reset_8051(rtl);
		if (ret)
			goto out;
	}

	start = jiffies;
	ret = rtl8189ftv_fw_download_enable(rtl, true);
	if (ret)
		goto out;

	do {
		ret = rtl8189ftv_sdio_read8(rtl, RTL8189FTV_REG_MCUFWDL, &val);
		if (ret)
			goto err_disable;
		ret = rtl8189ftv_sdio_write8(rtl, RTL8189FTV_REG_MCUFWDL,
					     val | RTL8189FTV_MCUFWDL_CHKSUM_RPT);
		if (ret)
			goto err_disable;

		ret = rtl8189ftv_fw_write_image(rtl, data, (u32)len);
		if (!ret)
			ret = rtl8189ftv_fw_poll_chksum(rtl);
		if (!ret)
			break;

		attempt++;
	} while (attempt < 3 ||
		 (attempt < 10 &&
		  time_before(jiffies, start + msecs_to_jiffies(500))));

	if (ret)
		goto err_disable;

	ret = rtl8189ftv_fw_download_enable(rtl, false);
	if (ret)
		goto err_disable;

	ret = rtl8189ftv_fw_free_to_go(rtl);
	if (ret)
		goto err_disable;

	rtl->fw_signature = signature;
	rtl->fw_version = version;
	rtl->fw_subversion = subversion;

	ret = rtl8189ftv_sdio_write8(rtl, RTL8189FTV_REG_HMETFR, 0x0f);
	if (ret)
		goto err_disable;

	elapsed = jiffies_to_msecs(jiffies - start);
	dev_info(rtl->dev,
		 "firmware downloaded: %zu bytes, ver=0x%04x subver=0x%04x, %u ms\n",
		 len, version, subversion, elapsed);

	ret = 0;
	goto out;

err_disable:
	rtl8189ftv_sdio_read8(rtl, RTL8189FTV_REG_MCUFWDL, &val);
	rtl8189ftv_sdio_write8(rtl, RTL8189FTV_REG_MCUFWDL,
			       val & ~(RTL8189FTV_MCUFWDL_EN |
				       RTL8189FTV_MCUFWDL_RDY));
	dev_err(rtl->dev, "firmware download failed: %d\n", ret);
out:
	release_firmware(fw);
	return ret;
}
