/* SPDX-License-Identifier: GPL-2.0 */
#ifndef _RTL8189FTV_EFUSE_H
#define _RTL8189FTV_EFUSE_H

#include <linux/types.h>

struct rtl8189ftv_dev;

int rtl8189ftv_efuse_read(struct rtl8189ftv_dev *rtl);

#endif /* _RTL8189FTV_EFUSE_H */
