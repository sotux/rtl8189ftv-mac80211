/* SPDX-License-Identifier: GPL-2.0 */
#ifndef _RTL8189FTV_OPS_H
#define _RTL8189FTV_OPS_H

struct rtl8189ftv_dev;

extern const struct ieee80211_ops rtl8189ftv_ops;

int rtl8189ftv_wifi_register(struct rtl8189ftv_dev *rtl);
void rtl8189ftv_wifi_unregister(struct rtl8189ftv_dev *rtl);

#endif /* _RTL8189FTV_OPS_H */
