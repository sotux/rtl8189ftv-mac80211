/* SPDX-License-Identifier: GPL-2.0 */
#ifndef _RTL8189FTV_RX_H
#define _RTL8189FTV_RX_H

#include <linux/types.h>

struct rtl8189ftv_dev;

int rtl8189ftv_rx_init(struct rtl8189ftv_dev *rtl);
void rtl8189ftv_rx_cleanup(struct rtl8189ftv_dev *rtl);
void rtl8189ftv_rx_start(struct rtl8189ftv_dev *rtl);
void rtl8189ftv_rx_stop(struct rtl8189ftv_dev *rtl);
void rtl8189ftv_rx_config_filters(struct rtl8189ftv_dev *rtl, u32 flags);

#endif /* _RTL8189FTV_RX_H */
