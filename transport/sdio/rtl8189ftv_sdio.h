/* SPDX-License-Identifier: GPL-2.0 */
#ifndef _RTL8189FTV_SDIO_H
#define _RTL8189FTV_SDIO_H

#include <linux/types.h>

struct rtl8189ftv_dev;

#define RTL8189FTV_SDIO_LOCAL_BASE	0x10250000
#define RTL8189FTV_SDIO_IOREG_BASE	0x10260000
#define RTL8189FTV_SDIO_FW_FIFO_BASE	0x10270000
#define RTL8189FTV_SDIO_TX_HIQ_BASE	0x10310000
#define RTL8189FTV_SDIO_TX_MIQ_BASE	0x10320000
#define RTL8189FTV_SDIO_TX_LOQ_BASE	0x10330000
#define RTL8189FTV_SDIO_RX0FF_BASE	0x10340000

int rtl8189ftv_sdio_register(void);
void rtl8189ftv_sdio_unregister(void);

int rtl8189ftv_sdio_read8(struct rtl8189ftv_dev *rtl, u32 addr, u8 *val);
int rtl8189ftv_sdio_read16(struct rtl8189ftv_dev *rtl, u32 addr, u16 *val);
int rtl8189ftv_sdio_read32(struct rtl8189ftv_dev *rtl, u32 addr, u32 *val);
int rtl8189ftv_sdio_readn(struct rtl8189ftv_dev *rtl, u32 addr, void *buf,
			  size_t len);

int rtl8189ftv_sdio_write8(struct rtl8189ftv_dev *rtl, u32 addr, u8 val);
int rtl8189ftv_sdio_write16(struct rtl8189ftv_dev *rtl, u32 addr, u16 val);
int rtl8189ftv_sdio_write32(struct rtl8189ftv_dev *rtl, u32 addr, u32 val);
int rtl8189ftv_sdio_writen(struct rtl8189ftv_dev *rtl, u32 addr,
			   const void *buf, size_t len);

#endif /* _RTL8189FTV_SDIO_H */
