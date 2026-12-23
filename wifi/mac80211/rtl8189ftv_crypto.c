// SPDX-License-Identifier: GPL-2.0
#include <linux/delay.h>
#include <linux/etherdevice.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <net/mac80211.h>

#include "rtl8189ftv.h"
#include "rtl8189ftv_sdio.h"
#include "rtl8189ftv_crypto.h"

#define RTL8189FTV_REG_CAM_CMD			0x0670
#define RTL8189FTV_REG_CAM_WRITE		0x0674
#define RTL8189FTV_REG_SECURITY_CFG		0x0680

#define RTL8189FTV_CR_SECURITY_ENABLE		BIT(9)
#define RTL8189FTV_CAM_CMD_POLLING		BIT(31)
#define RTL8189FTV_CAM_CMD_WRITE		BIT(16)
#define RTL8189FTV_CAM_CMD_KEY_SHIFT		3
#define RTL8189FTV_CAM_WRITE_VALID		BIT(15)
#define RTL8189FTV_CAM_CTRL_GROUP		BIT(6)

#define RTL8189FTV_SEC_CFG_DEFAULT		0xcf
#define RTL8189FTV_CAM_POLL_RETRIES		100
#define RTL8189FTV_CAM_POLL_DELAY_US		10

static int rtl8189ftv_cam_cmd(struct rtl8189ftv_dev *rtl, u32 cmd)
{
	u32 val;
	int ret, i;

	ret = rtl8189ftv_sdio_write32(rtl, RTL8189FTV_REG_CAM_CMD, cmd);
	if (ret)
		return ret;

	for (i = 0; i < RTL8189FTV_CAM_POLL_RETRIES; i++) {
		ret = rtl8189ftv_sdio_read32(rtl, RTL8189FTV_REG_CAM_CMD,
					     &val);
		if (ret)
			return ret;
		if (!(val & RTL8189FTV_CAM_CMD_POLLING))
			return 0;
		usleep_range(RTL8189FTV_CAM_POLL_DELAY_US,
			     RTL8189FTV_CAM_POLL_DELAY_US * 2);
	}

	return -ETIMEDOUT;
}

static int rtl8189ftv_cam_write(struct rtl8189ftv_dev *rtl, u8 idx,
				const u8 *mac, const u8 *key_data,
				u8 key_len, u16 ctrl)
{
	u32 addr = (u32)idx << RTL8189FTV_CAM_CMD_KEY_SHIFT;
	u8 key_pad[16] = {};
	u32 val;
	int j, ret;

	memcpy(key_pad, key_data, min_t(size_t, key_len, sizeof(key_pad)));

	for (j = 7; j >= 0; j--) {
		switch (j) {
		case 0:
			val = ctrl | ((u32)mac[0] << 16) |
			      ((u32)mac[1] << 24);
			break;
		case 1:
			val = mac[2] | ((u32)mac[3] << 8) |
			      ((u32)mac[4] << 16) | ((u32)mac[5] << 24);
			break;
		case 6:
		case 7:
			val = 0;
			break;
		default: {
			int i = (j - 2) * 4;

			val = key_pad[i] | ((u32)key_pad[i + 1] << 8) |
			      ((u32)key_pad[i + 2] << 16) |
			      ((u32)key_pad[i + 3] << 24);
			break;
		}
		}

		ret = rtl8189ftv_sdio_write32(rtl, RTL8189FTV_REG_CAM_WRITE,
					      val);
		if (ret)
			return ret;
		ret = rtl8189ftv_cam_cmd(rtl, RTL8189FTV_CAM_CMD_POLLING |
					 RTL8189FTV_CAM_CMD_WRITE |
					 (addr + j));
		if (ret)
			return ret;
	}

	return 0;
}

static int rtl8189ftv_cam_disable(struct rtl8189ftv_dev *rtl, u8 idx)
{
	u32 addr = (u32)idx << RTL8189FTV_CAM_CMD_KEY_SHIFT;
	int ret;

	ret = rtl8189ftv_sdio_write32(rtl, RTL8189FTV_REG_CAM_WRITE, 0);
	if (ret)
		return ret;
	return rtl8189ftv_cam_cmd(rtl, RTL8189FTV_CAM_CMD_POLLING |
				  RTL8189FTV_CAM_CMD_WRITE | addr);
}

static int rtl8189ftv_crypto_enable(struct rtl8189ftv_dev *rtl)
{
	u16 cr;
	int ret;

	ret = rtl8189ftv_sdio_read16(rtl, RTL8189FTV_REG_CR, &cr);
	if (ret)
		return ret;
	if (!(cr & RTL8189FTV_CR_SECURITY_ENABLE)) {
		cr |= RTL8189FTV_CR_SECURITY_ENABLE;
		ret = rtl8189ftv_sdio_write16(rtl, RTL8189FTV_REG_CR, cr);
		if (ret)
			return ret;
	}

	return rtl8189ftv_sdio_write8(rtl, RTL8189FTV_REG_SECURITY_CFG,
				      RTL8189FTV_SEC_CFG_DEFAULT);
}

static void rtl8189ftv_crypto_mac_addr(struct ieee80211_vif *vif,
				       struct ieee80211_sta *sta,
				       struct ieee80211_key_conf *key,
				       u8 *mac)
{
	if (key->flags & IEEE80211_KEY_FLAG_PAIRWISE) {
		ether_addr_copy(mac, sta->addr);
		return;
	}

	if (vif->type == NL80211_IFTYPE_AP) {
		ether_addr_copy(mac, vif->addr);
		return;
	}

	if (!is_zero_ether_addr(vif->bss_conf.bssid))
		ether_addr_copy(mac, vif->bss_conf.bssid);
	else
		ether_addr_copy(mac, vif->cfg.ap_addr);
}

int rtl8189ftv_crypto_set_key(struct ieee80211_hw *hw, enum set_key_cmd cmd,
			      struct ieee80211_vif *vif,
			      struct ieee80211_sta *sta,
			      struct ieee80211_key_conf *key)
{
	struct rtl8189ftv_dev *rtl = hw->priv;
	u8 mac[ETH_ALEN] = {};
	u16 ctrl;
	int idx, ret;

	/*
	 * Management keys (BIP keyidx 4/5) are always handled in software
	 * by mac80211.  Unsupported ciphers below also fall back to software
	 * through -EOPNOTSUPP.
	 */
	if (key->keyidx > 3)
		return -EOPNOTSUPP;

	switch (key->cipher) {
	case WLAN_CIPHER_SUITE_WEP40:
	case WLAN_CIPHER_SUITE_WEP104:
		break;
	case WLAN_CIPHER_SUITE_TKIP:
		key->flags |= IEEE80211_KEY_FLAG_GENERATE_MMIC;
		break;
	case WLAN_CIPHER_SUITE_CCMP:
		key->flags |= IEEE80211_KEY_FLAG_SW_MGMT_TX;
		break;
	default:
		return -EOPNOTSUPP;
	}

	if ((key->flags & IEEE80211_KEY_FLAG_PAIRWISE) && !sta)
		return -EINVAL;

	mutex_lock(&rtl->cam_mutex);

	switch (cmd) {
	case SET_KEY:
		idx = find_first_zero_bit(rtl->cam_map,
					  RTL8189FTV_CAM_ENTRIES);
		if (idx >= RTL8189FTV_CAM_ENTRIES) {
			ret = -ENOSPC;
			goto unlock;
		}

		key->hw_key_idx = idx;
		key->flags |= IEEE80211_KEY_FLAG_GENERATE_IV;

		ret = rtl8189ftv_crypto_enable(rtl);
		if (ret)
			goto unlock;

		rtl8189ftv_crypto_mac_addr(vif, sta, key, mac);
		ctrl = RTL8189FTV_CAM_WRITE_VALID |
		       ((key->cipher & 0x0f) << 2) | key->keyidx;
		if (!(key->flags & IEEE80211_KEY_FLAG_PAIRWISE))
			ctrl |= RTL8189FTV_CAM_CTRL_GROUP;

		ret = rtl8189ftv_cam_write(rtl, idx, mac, key->key,
					   key->keylen, ctrl);
		if (ret)
			goto unlock;

		set_bit(idx, rtl->cam_map);
		if (vif->type == NL80211_IFTYPE_AP &&
		    !(key->flags & IEEE80211_KEY_FLAG_PAIRWISE))
			rtl->bmc_key_idx = idx;
		break;
	case DISABLE_KEY:
		idx = key->hw_key_idx;
		if (idx >= RTL8189FTV_CAM_ENTRIES) {
			ret = -EINVAL;
			goto unlock;
		}

		ret = rtl8189ftv_cam_disable(rtl, idx);
		if (ret)
			goto unlock;

		clear_bit(idx, rtl->cam_map);
		if (idx == rtl->bmc_key_idx)
			rtl->bmc_key_idx = 0xff;
		break;
	default:
		ret = -EOPNOTSUPP;
		break;
	}

unlock:
	mutex_unlock(&rtl->cam_mutex);
	return ret;
}

int rtl8189ftv_crypto_init(struct rtl8189ftv_dev *rtl)
{
	mutex_init(&rtl->cam_mutex);
	bitmap_zero(rtl->cam_map, RTL8189FTV_CAM_ENTRIES);
	rtl->bmc_key_idx = 0xff;
	return 0;
}

void rtl8189ftv_crypto_cleanup(struct rtl8189ftv_dev *rtl)
{
	mutex_destroy(&rtl->cam_mutex);
}
