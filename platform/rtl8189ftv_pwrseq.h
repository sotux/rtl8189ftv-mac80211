/* SPDX-License-Identifier: GPL-2.0 */
#ifndef _RTL8189FTV_PWRSEQ_H
#define _RTL8189FTV_PWRSEQ_H

struct rtl8189ftv_dev;

int rtl8189ftv_power_on(struct rtl8189ftv_dev *rtl);
int rtl8189ftv_power_off(struct rtl8189ftv_dev *rtl);
int rtl8189ftv_reset_8051(struct rtl8189ftv_dev *rtl);

#endif /* _RTL8189FTV_PWRSEQ_H */
