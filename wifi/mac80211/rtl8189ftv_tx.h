/* SPDX-License-Identifier: GPL-2.0 */
#ifndef _RTL8189FTV_TX_H
#define _RTL8189FTV_TX_H

#include <linux/types.h>

struct rtl8189ftv_dev;
struct ieee80211_hw;
struct ieee80211_vif;
struct ieee80211_bss_conf;
struct ieee80211_sta;
struct ieee80211_tx_control;
struct ieee80211_ampdu_params;
struct ieee80211_tx_queue_params;
struct sk_buff;

int rtl8189ftv_tx_init(struct rtl8189ftv_dev *rtl);
void rtl8189ftv_tx_cleanup(struct rtl8189ftv_dev *rtl);
void rtl8189ftv_tx_start(struct rtl8189ftv_dev *rtl);
void rtl8189ftv_tx_stop(struct rtl8189ftv_dev *rtl);
void rtl8189ftv_tx_handler(struct ieee80211_hw *hw,
			   struct ieee80211_tx_control *control,
			   struct sk_buff *skb);

int rtl8189ftv_tx_set_interface(struct rtl8189ftv_dev *rtl,
				struct ieee80211_vif *vif);
void rtl8189ftv_tx_clear_interface(struct rtl8189ftv_dev *rtl,
				   struct ieee80211_vif *vif);
int rtl8189ftv_tx_bss_info(struct rtl8189ftv_dev *rtl,
			   struct ieee80211_vif *vif,
			   struct ieee80211_bss_conf *info, u64 changed);
int rtl8189ftv_tx_start_ap(struct rtl8189ftv_dev *rtl,
			   struct ieee80211_vif *vif,
			   struct ieee80211_bss_conf *info);
void rtl8189ftv_tx_stop_ap(struct rtl8189ftv_dev *rtl,
			   struct ieee80211_vif *vif);
int rtl8189ftv_tx_set_tim(struct rtl8189ftv_dev *rtl);
int rtl8189ftv_tx_conf_tx(struct rtl8189ftv_dev *rtl, u16 queue,
			  const struct ieee80211_tx_queue_params *params);
int rtl8189ftv_tx_sta_add(struct rtl8189ftv_dev *rtl,
			  struct ieee80211_vif *vif,
			  struct ieee80211_sta *sta);
int rtl8189ftv_tx_sta_remove(struct rtl8189ftv_dev *rtl,
			     struct ieee80211_vif *vif,
			     struct ieee80211_sta *sta);
int rtl8189ftv_tx_sta_config(struct rtl8189ftv_dev *rtl,
			     struct ieee80211_vif *vif,
			     struct ieee80211_sta *sta, u16 state);
int rtl8189ftv_tx_ampdu_action(struct rtl8189ftv_dev *rtl,
			       struct ieee80211_vif *vif,
			       struct ieee80211_ampdu_params *params);
void rtl8189ftv_tx_report_c2h(struct rtl8189ftv_dev *rtl, const u8 *data,
			      u16 len);

#endif /* _RTL8189FTV_TX_H */
