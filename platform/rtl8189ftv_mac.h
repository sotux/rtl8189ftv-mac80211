/* SPDX-License-Identifier: GPL-2.0 */
#ifndef _RTL8189FTV_MAC_H
#define _RTL8189FTV_MAC_H

struct rtl8189ftv_dev;

int rtl8189ftv_mac_init(struct rtl8189ftv_dev *rtl);
int rtl8189ftv_mac_init_queues(struct rtl8189ftv_dev *rtl);
int rtl8189ftv_mac_init_tx(struct rtl8189ftv_dev *rtl);

#endif /* _RTL8189FTV_MAC_H */
