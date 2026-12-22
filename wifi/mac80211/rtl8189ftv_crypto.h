/* SPDX-License-Identifier: GPL-2.0 */
#ifndef _RTL8189FTV_CRYPTO_H
#define _RTL8189FTV_CRYPTO_H

#include <net/mac80211.h>

struct rtl8189ftv_dev;

int rtl8189ftv_crypto_init(struct rtl8189ftv_dev *rtl);
void rtl8189ftv_crypto_cleanup(struct rtl8189ftv_dev *rtl);
int rtl8189ftv_crypto_set_key(struct ieee80211_hw *hw,
			      enum set_key_cmd cmd,
			      struct ieee80211_vif *vif,
			      struct ieee80211_sta *sta,
			      struct ieee80211_key_conf *key);

#endif /* _RTL8189FTV_CRYPTO_H */
