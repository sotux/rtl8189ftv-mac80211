// SPDX-License-Identifier: GPL-2.0
#include <linux/etherdevice.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <net/mac80211.h>

#include "rtl8189ftv.h"
#include "rtl8189ftv_phy.h"
#include "rtl8189ftv_rx.h"
#include "rtl8189ftv_tx.h"
#include "rtl8189ftv_crypto.h"
#include "rtl8189ftv_ops.h"
#include "rtl8189ftv_survey.h"

static struct ieee80211_channel rtl8189ftv_2ghz_channels[] = {
	{ .band = NL80211_BAND_2GHZ, .center_freq = 2412, .hw_value = 1 },
	{ .band = NL80211_BAND_2GHZ, .center_freq = 2417, .hw_value = 2 },
	{ .band = NL80211_BAND_2GHZ, .center_freq = 2422, .hw_value = 3 },
	{ .band = NL80211_BAND_2GHZ, .center_freq = 2427, .hw_value = 4 },
	{ .band = NL80211_BAND_2GHZ, .center_freq = 2432, .hw_value = 5 },
	{ .band = NL80211_BAND_2GHZ, .center_freq = 2437, .hw_value = 6 },
	{ .band = NL80211_BAND_2GHZ, .center_freq = 2442, .hw_value = 7 },
	{ .band = NL80211_BAND_2GHZ, .center_freq = 2447, .hw_value = 8 },
	{ .band = NL80211_BAND_2GHZ, .center_freq = 2452, .hw_value = 9 },
	{ .band = NL80211_BAND_2GHZ, .center_freq = 2457, .hw_value = 10 },
	{ .band = NL80211_BAND_2GHZ, .center_freq = 2462, .hw_value = 11 },
	{ .band = NL80211_BAND_2GHZ, .center_freq = 2467, .hw_value = 12 },
	{ .band = NL80211_BAND_2GHZ, .center_freq = 2472, .hw_value = 13 },
	{ .band = NL80211_BAND_2GHZ, .center_freq = 2484, .hw_value = 14 },
};

static struct ieee80211_rate rtl8189ftv_2ghz_rates[] = {
	{ .bitrate = 10, .hw_value = 0 },
	{ .bitrate = 20, .hw_value = 1 },
	{ .bitrate = 55, .hw_value = 2 },
	{ .bitrate = 110, .hw_value = 3 },
	{ .bitrate = 60, .hw_value = 4 },
	{ .bitrate = 90, .hw_value = 5 },
	{ .bitrate = 120, .hw_value = 6 },
	{ .bitrate = 180, .hw_value = 7 },
	{ .bitrate = 240, .hw_value = 8 },
	{ .bitrate = 360, .hw_value = 9 },
	{ .bitrate = 480, .hw_value = 10 },
	{ .bitrate = 540, .hw_value = 11 },
};

static struct ieee80211_supported_band rtl8189ftv_band_2ghz = {
	.band = NL80211_BAND_2GHZ,
	.channels = rtl8189ftv_2ghz_channels,
	.n_channels = ARRAY_SIZE(rtl8189ftv_2ghz_channels),
	.bitrates = rtl8189ftv_2ghz_rates,
	.n_bitrates = ARRAY_SIZE(rtl8189ftv_2ghz_rates),
	.ht_cap = {
		.ht_supported = true,
		.cap = IEEE80211_HT_CAP_SUP_WIDTH_20_40 |
		       IEEE80211_HT_CAP_SGI_20 |
		       IEEE80211_HT_CAP_SGI_40 |
		       IEEE80211_HT_CAP_MAX_AMSDU,
		.ampdu_factor = IEEE80211_HT_MAX_AMPDU_16K,
		.ampdu_density = IEEE80211_HT_MPDU_DENSITY_16,
		.mcs = {
			.rx_mask = { 0xff },
			.tx_params = IEEE80211_HT_MCS_TX_DEFINED,
		},
	},
};

static void rtl8189ftv_ops_tx(struct ieee80211_hw *hw,
			      struct ieee80211_tx_control *control,
			      struct sk_buff *skb)
{
	rtl8189ftv_tx_handler(hw, control, skb);
}

static int rtl8189ftv_ops_start(struct ieee80211_hw *hw)
{
	struct rtl8189ftv_dev *rtl = hw->priv;
	struct ieee80211_conf *conf = &hw->conf;
	int ret;

	dev_info(rtl->dev, "mac80211 start\n");

	ret = rtl8189ftv_phy_enable_rf(rtl);
	if (ret)
		return ret;

	if (conf->chandef.chan) {
		ret = rtl8189ftv_phy_config_channel(
			rtl, conf->chandef.chan->hw_value,
			conf->chandef.width == NL80211_CHAN_WIDTH_40,
			conf->chandef.center_freq1 >
				conf->chandef.chan->center_freq);
		if (ret)
			return ret;
	}

	if (!rtl->iqk_done) {
		rtl8189ftv_phy_iq_calibrate(rtl);
		rtl->iqk_done = true;
	}

	rtl8189ftv_rx_start(rtl);
	rtl8189ftv_tx_start(rtl);
	rtl8189ftv_survey_enable(rtl);
	if (conf->chandef.chan)
		rtl8189ftv_survey_channel_enter(rtl,
						conf->chandef.chan->hw_value);
	return 0;
}

static void rtl8189ftv_ops_stop(struct ieee80211_hw *hw, bool suspend)
{
	struct rtl8189ftv_dev *rtl = hw->priv;

	rtl8189ftv_survey_disable(rtl);
	rtl8189ftv_tx_stop(rtl);
	rtl8189ftv_rx_stop(rtl);
	dev_info(rtl->dev, "mac80211 stop%s\n", suspend ? " (suspend)" : "");
}

static int rtl8189ftv_ops_add_interface(struct ieee80211_hw *hw,
					struct ieee80211_vif *vif)
{
	struct rtl8189ftv_dev *rtl = hw->priv;

	return rtl8189ftv_tx_set_interface(rtl, vif);
}

static void rtl8189ftv_ops_remove_interface(struct ieee80211_hw *hw,
					    struct ieee80211_vif *vif)
{
	struct rtl8189ftv_dev *rtl = hw->priv;

	rtl8189ftv_tx_clear_interface(rtl, vif);
}

static int rtl8189ftv_ops_config(struct ieee80211_hw *hw, int radio_idx,
				 u32 changed)
{
	struct rtl8189ftv_dev *rtl = hw->priv;
	struct ieee80211_conf *conf = &hw->conf;
	bool ht40, sec_ch_above;
	int ret;

	if (!(changed & IEEE80211_CONF_CHANGE_CHANNEL) ||
	    !conf->chandef.chan)
		return 0;

	ht40 = conf->chandef.width == NL80211_CHAN_WIDTH_40;
	sec_ch_above = ht40 &&
		       conf->chandef.center_freq1 > conf->chandef.chan->center_freq;

	rtl8189ftv_survey_channel_leave(rtl);
	ret = rtl8189ftv_phy_config_channel(rtl,
					    conf->chandef.chan->hw_value,
					    ht40, sec_ch_above);
	if (!ret)
		rtl8189ftv_survey_channel_enter(rtl,
						conf->chandef.chan->hw_value);
	return ret;
}

static void rtl8189ftv_ops_configure_filter(struct ieee80211_hw *hw,
					    unsigned int changed_flags,
					    unsigned int *total_flags,
					    u64 multicast)
{
	struct rtl8189ftv_dev *rtl = hw->priv;

	rtl8189ftv_rx_config_filters(rtl, *total_flags);
	*total_flags &= FIF_ALLMULTI | FIF_FCSFAIL | FIF_BCN_PRBRESP_PROMISC |
			FIF_CONTROL | FIF_OTHER_BSS | FIF_PSPOLL | FIF_PROBE_REQ;
}

static void rtl8189ftv_ops_sw_scan_start(struct ieee80211_hw *hw,
					 struct ieee80211_vif *vif,
					 const u8 *mac_addr)
{
	struct rtl8189ftv_dev *rtl = hw->priv;

	if (rtl8189ftv_debug)
		dev_info(rtl->dev, "sw scan start on channel %u\n",
			 rtl->current_channel);
}

static void rtl8189ftv_ops_sw_scan_complete(struct ieee80211_hw *hw,
					    struct ieee80211_vif *vif)
{
	struct rtl8189ftv_dev *rtl = hw->priv;

	if (rtl8189ftv_debug)
		dev_info(rtl->dev, "sw scan complete\n");
}

static void rtl8189ftv_ops_bss_info_changed(struct ieee80211_hw *hw,
					    struct ieee80211_vif *vif,
					    struct ieee80211_bss_conf *info,
					    u64 changed)
{
	struct rtl8189ftv_dev *rtl = hw->priv;
	int ret;

	ret = rtl8189ftv_tx_bss_info(rtl, vif, info, changed);
	if (ret)
		dev_warn(rtl->dev,
			 "bss_info_changed (0x%llx) failed: %d\n",
			 changed, ret);
}

static int rtl8189ftv_ops_start_ap(struct ieee80211_hw *hw,
				   struct ieee80211_vif *vif,
				   struct ieee80211_bss_conf *link_conf)
{
	struct rtl8189ftv_dev *rtl = hw->priv;

	return rtl8189ftv_tx_start_ap(rtl, vif, link_conf);
}

static void rtl8189ftv_ops_stop_ap(struct ieee80211_hw *hw,
				   struct ieee80211_vif *vif,
				   struct ieee80211_bss_conf *link_conf)
{
	struct rtl8189ftv_dev *rtl = hw->priv;

	rtl8189ftv_tx_stop_ap(rtl, vif);
}

static int rtl8189ftv_ops_set_tim(struct ieee80211_hw *hw,
				  struct ieee80211_sta *sta, bool set)
{
	struct rtl8189ftv_dev *rtl = hw->priv;

	return rtl8189ftv_tx_set_tim(rtl);
}

static int rtl8189ftv_ops_set_key(struct ieee80211_hw *hw,
				  enum set_key_cmd cmd,
				  struct ieee80211_vif *vif,
				  struct ieee80211_sta *sta,
				  struct ieee80211_key_conf *key)
{
	return rtl8189ftv_crypto_set_key(hw, cmd, vif, sta, key);
}

static int rtl8189ftv_ops_conf_tx(struct ieee80211_hw *hw,
				  struct ieee80211_vif *vif,
				  unsigned int link_id, u16 queue,
				  const struct ieee80211_tx_queue_params *params)
{
	struct rtl8189ftv_dev *rtl = hw->priv;

	return rtl8189ftv_tx_conf_tx(rtl, queue, params);
}

static int rtl8189ftv_ops_sta_state(struct ieee80211_hw *hw,
				    struct ieee80211_vif *vif,
				    struct ieee80211_sta *sta,
				    enum ieee80211_sta_state old_state,
				    enum ieee80211_sta_state new_state)
{
	struct rtl8189ftv_dev *rtl = hw->priv;
	int ret, tid;

	if (old_state == IEEE80211_STA_NOTEXIST)
		ret = rtl8189ftv_tx_sta_add(rtl, vif, sta);
	else if (new_state == IEEE80211_STA_NOTEXIST)
		ret = rtl8189ftv_tx_sta_remove(rtl, vif, sta);
	else
		ret = rtl8189ftv_tx_sta_config(rtl, vif, sta, new_state);
	if (ret)
		return ret;

	if (new_state == IEEE80211_STA_AUTHORIZED && sta->wme &&
	    sta->deflink.ht_cap.ht_supported) {
		for (tid = 0; tid < IEEE80211_FIRST_TSPEC_TSID; tid++)
			ieee80211_start_tx_ba_session(sta, tid, 0);
	}
	return 0;
}

static int rtl8189ftv_ops_set_rts_threshold(struct ieee80211_hw *hw,
					    int radio_idx, u32 value)
{
	struct rtl8189ftv_dev *rtl = hw->priv;

	if (value > 2347 && value != (u32)-1)
		return -EINVAL;

	rtl->rts_threshold = value;
	return 0;
}

static int rtl8189ftv_ops_ampdu_action(struct ieee80211_hw *hw,
				       struct ieee80211_vif *vif,
				       struct ieee80211_ampdu_params *params)
{
	struct rtl8189ftv_dev *rtl = hw->priv;

	return rtl8189ftv_tx_ampdu_action(rtl, vif, params);
}

/*
 * WEP, TKIP and CCMP are uploaded to the hardware CAM.  The remaining
 * suites have no hardware support in RTL8189F, but mac80211 can handle
 * them in software (with AES instructions on the host CPU), so advertise
 * them for modern WPA3/OWE/GCMP configurations and return -EOPNOTSUPP
 * from set_key() for those keys.
 */
static const u32 rtl8189ftv_cipher_suites[] = {
	WLAN_CIPHER_SUITE_WEP40,
	WLAN_CIPHER_SUITE_WEP104,
	WLAN_CIPHER_SUITE_TKIP,
	WLAN_CIPHER_SUITE_CCMP,
	WLAN_CIPHER_SUITE_CCMP_256,
	WLAN_CIPHER_SUITE_GCMP,
	WLAN_CIPHER_SUITE_GCMP_256,
	WLAN_CIPHER_SUITE_AES_CMAC,
	WLAN_CIPHER_SUITE_BIP_CMAC_256,
	WLAN_CIPHER_SUITE_BIP_GMAC_128,
	WLAN_CIPHER_SUITE_BIP_GMAC_256,
};

const struct ieee80211_ops rtl8189ftv_ops = {
	.add_chanctx = ieee80211_emulate_add_chanctx,
	.remove_chanctx = ieee80211_emulate_remove_chanctx,
	.change_chanctx = ieee80211_emulate_change_chanctx,
	.switch_vif_chanctx = ieee80211_emulate_switch_vif_chanctx,
	.tx = rtl8189ftv_ops_tx,
	.start = rtl8189ftv_ops_start,
	.stop = rtl8189ftv_ops_stop,
	.add_interface = rtl8189ftv_ops_add_interface,
	.remove_interface = rtl8189ftv_ops_remove_interface,
	.config = rtl8189ftv_ops_config,
	.configure_filter = rtl8189ftv_ops_configure_filter,
	.bss_info_changed = rtl8189ftv_ops_bss_info_changed,
	.start_ap = rtl8189ftv_ops_start_ap,
	.stop_ap = rtl8189ftv_ops_stop_ap,
	.set_tim = rtl8189ftv_ops_set_tim,
	.set_key = rtl8189ftv_ops_set_key,
	.conf_tx = rtl8189ftv_ops_conf_tx,
	.sta_state = rtl8189ftv_ops_sta_state,
	.set_rts_threshold = rtl8189ftv_ops_set_rts_threshold,
	.ampdu_action = rtl8189ftv_ops_ampdu_action,
	.wake_tx_queue = ieee80211_handle_wake_tx_queue,
	.sw_scan_start = rtl8189ftv_ops_sw_scan_start,
	.sw_scan_complete = rtl8189ftv_ops_sw_scan_complete,
	.get_survey = rtl8189ftv_survey_get,
};

int rtl8189ftv_wifi_register(struct rtl8189ftv_dev *rtl)
{
	struct ieee80211_hw *hw = rtl->hw;
	int ret;

	ieee80211_hw_set(hw, SIGNAL_DBM);
	ieee80211_hw_set(hw, AMPDU_AGGREGATION);
	ieee80211_hw_set(hw, HAS_RATE_CONTROL);
	ieee80211_hw_set(hw, MFP_CAPABLE);
	hw->queues = 4;
	hw->extra_tx_headroom = 40;
	hw->sta_data_size = sizeof(struct rtl8189ftv_sta);
	hw->wiphy->interface_modes = BIT(NL80211_IFTYPE_STATION) |
				     BIT(NL80211_IFTYPE_AP);
	hw->wiphy->max_ap_assoc_sta = 15;
	hw->wiphy->available_antennas_tx = 1;
	hw->wiphy->available_antennas_rx = 1;
	hw->wiphy->bands[NL80211_BAND_2GHZ] = &rtl8189ftv_band_2ghz;
	hw->wiphy->cipher_suites = rtl8189ftv_cipher_suites;
	hw->wiphy->n_cipher_suites = ARRAY_SIZE(rtl8189ftv_cipher_suites);
	hw->wiphy->rts_threshold = 2347;
	rtl->rts_threshold = hw->wiphy->rts_threshold;

	SET_IEEE80211_DEV(hw, rtl->dev);
	SET_IEEE80211_PERM_ADDR(hw, rtl->mac_addr);

	ret = ieee80211_register_hw(hw);
	if (ret) {
		dev_err(rtl->dev, "ieee80211_register_hw failed: %d\n", ret);
		return ret;
	}

	rtl->hw_registered = true;
	dev_info(rtl->dev, "mac80211 registered: MAC %pM\n", rtl->mac_addr);
	return 0;
}

void rtl8189ftv_wifi_unregister(struct rtl8189ftv_dev *rtl)
{
	if (!rtl->hw_registered)
		return;

	ieee80211_unregister_hw(rtl->hw);
	rtl->hw_registered = false;
}
