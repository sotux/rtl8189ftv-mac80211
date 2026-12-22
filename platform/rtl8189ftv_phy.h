/* SPDX-License-Identifier: GPL-2.0 */
#ifndef _RTL8189FTV_PHY_H
#define _RTL8189FTV_PHY_H

#include <linux/types.h>

struct rtl8189ftv_dev;

int rtl8189ftv_phy_init(struct rtl8189ftv_dev *rtl);
int rtl8189ftv_phy_config_channel(struct rtl8189ftv_dev *rtl, u8 channel,
				  bool ht40, bool sec_ch_above);
int rtl8189ftv_phy_enable_rf(struct rtl8189ftv_dev *rtl);
void rtl8189ftv_phy_iq_calibrate(struct rtl8189ftv_dev *rtl);

#endif /* _RTL8189FTV_PHY_H */
