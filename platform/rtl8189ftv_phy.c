// SPDX-License-Identifier: GPL-2.0
#include <linux/bits.h>
#include <linux/delay.h>
#include <linux/errno.h>
#include <linux/kernel.h>
#include <linux/module.h>

#include "rtl8189ftv.h"
#include "rtl8189ftv_sdio.h"
#include "rtl8189ftv_phy.h"

#define REG_SYS_FUNC			0x0002
#define SYS_FUNC_BBRSTB			BIT(0)
#define SYS_FUNC_BB_GLB_RSTN		BIT(1)
#define SYS_FUNC_USBA			BIT(2)
#define SYS_FUNC_USBD			BIT(4)
#define SYS_FUNC_DIO_RF			BIT(13)

#define REG_RF_CTRL			0x001f
#define RF_ENABLE			BIT(0)
#define RF_RSTB				BIT(1)
#define RF_SDMRSTB			BIT(2)

#define REG_FPGA0_XA_HSSI_PARM1		0x0820
#define REG_FPGA0_XA_HSSI_PARM2		0x0824
#define REG_FPGA0_XA_LSSI_PARM		0x0840
#define REG_FPGA0_XA_LSSI_READBACK	0x08a0
#define REG_HSPI_XA_READBACK		0x08b8
#define FPGA0_HSSI_PARM1_PI		BIT(8)
#define FPGA0_HSSI_3WIRE_DATA_LEN	BIT(11)
#define FPGA0_HSSI_3WIRE_ADDR_LEN	BIT(10)
#define FPGA0_HSSI_PARM2_ADDR_SHIFT	23
#define FPGA0_HSSI_PARM2_ADDR_MASK	0x7f800000
#define FPGA0_HSSI_PARM2_EDGE_READ	BIT(31)
#define FPGA0_LSSI_PARM_ADDR_SHIFT	20
#define FPGA0_LSSI_PARM_DATA_MASK	0x000fffff

#define REG_FPGA0_XA_RF_INT_OE		0x0860
#define REG_FPGA0_XB_RF_INT_OE		0x0864
#define REG_FPGA0_XA_RF_SW_CTRL		0x0870
#define REG_FPGA0_XAB_RF_SW_CTRL	0x0870
#define FPGA0_RF_RFENV			BIT(4)
#define FPGA0_RF_TRSW			BIT(5)
#define FPGA0_RF_TRSWB			BIT(6)
#define FPGA0_RF_ANTSW			BIT(8)
#define FPGA0_RF_ANTSWB			BIT(9)
#define FPGA0_RF_PAPE			BIT(10)
#define FPGA0_RF_BD_CTRL_SHIFT		16

#define REG_FPGA0_TX_INFO		0x0804
#define REG_FPGA0_RF_MODE		0x0800
#define REG_FPGA1_RF_MODE		0x0900
#define FPGA_RF_MODE			BIT(0)
#define FPGA_RF_MODE_CCK		BIT(24)
#define FPGA_RF_MODE_OFDM		BIT(25)

#define REG_OFDM0_TRX_PATH_ENABLE	0x0c04
#define OFDM_RF_PATH_RX_MASK		0x0f
#define OFDM_RF_PATH_RX_A		BIT(0)
#define OFDM_RF_PATH_TX_MASK		0xf0
#define OFDM_RF_PATH_TX_A		BIT(4)

#define REG_AFE_XTAL_CTRL		0x0024
#define XTAL1_MASK			GENMASK(22, 17)
#define XTAL0_MASK			GENMASK(16, 11)

#define REG_TXPAUSE			0x0522
#define REG_CCK_PD_THRESH		0x0a0a
#define CCK_PD_TYPE1_LV1_TH		0x83

#define REG_OFDM0_TX_PSDO_NOISE_WEIGHT	0x0ce4
#define REG_OFDM0_XA_RX_AFE		0x0c10
#define REG_OFDM_RX_DFIR		0x0954
#define REG_CCK0_SYSTEM			0x0a00
#define CCK0_SIDEBAND			BIT(4)
#define REG_DATA_SUBCHANNEL		0x0483
#define REG_RESPONSE_RATE_SET		0x0440
#define RSR_RSC_BANDWIDTH_40M		(BIT(22) | BIT(21))

#define REG_TX_AGC_A_RATE18_06		0x0e00
#define REG_TX_AGC_A_RATE54_24		0x0e04
#define REG_TX_AGC_A_CCK1_MCS32		0x0e08
#define REG_TX_AGC_A_MCS03_MCS00	0x0e10
#define REG_TX_AGC_A_MCS07_MCS04	0x0e14
#define REG_TX_AGC_A_MCS11_MCS08	0x0e18
#define REG_TX_AGC_A_MCS15_MCS12	0x0e1c
#define REG_TX_AGC_B_CCK11_A_CCK2_11	0x086c

#define REG_OFDM0_RX_D_SYNC_PATH	0x0c40
#define REG_S0S1_PATH_SWITCH		0x0948
#define REG_FPGA0_ANALOG4		0x088c
#define REG_FPGA0_PSD_FUNC		0x0808
#define REG_FPGA0_PSD_REPORT		0x08b4
#define REG_OFDM1_CSI_FIX_MASK1		0x0d40
#define REG_OFDM1_CSI_FIX_MASK2		0x0d44
#define REG_OFDM1_CFO_TRACKING		0x0d2c
#define REG_OFDM0_XA_AGC_CORE1		0x0c50
#define OFDM0_X_AGC_CORE1_IGI_MASK	0x0000007f

#define REG_OFDM1_LSTF			0x0d00
#define OFDM_LSTF_MASK			0x70000000

#define RF6052_REG_IQADJ_G1		0x01
#define RF6052_REG_MODE_AG		0x18
#define MODE_AG_CHANNEL_MASK		0x3ff
#define MODE_AG_BW_20MHZ_8723B		(BIT(10) | BIT(11))
#define MODE_AG_BW_40MHZ_8723B		BIT(10)
#define RF6052_REG_RX_G2		0x1b
#define RF6052_REG_RX_BB2		0x1c
#define RF6052_REG_RXG_MIX_SWBW		0x87
#define RF6052_REG_GAIN_CCA		0xdf

#define IQK_REG_FPGA0_IQK		0x0e28
#define IQK_REG_TX_IQK_TONE_A		0x0e30
#define IQK_REG_RX_IQK_TONE_A		0x0e34
#define IQK_REG_TX_IQK_PI_A		0x0e38
#define IQK_REG_RX_IQK_PI_A		0x0e3c
#define IQK_REG_TX_IQK			0x0e40
#define IQK_REG_RX_IQK			0x0e44
#define IQK_REG_IQK_AGC_PTS		0x0e48
#define IQK_REG_IQK_AGC_RSP		0x0e4c
#define IQK_REG_TX_POWER_BEFORE_A	0x0e94
#define IQK_REG_TX_POWER_AFTER_A	0x0e9c
#define IQK_REG_RX_POWER_BEFORE_A2	0x0ea4
#define IQK_REG_RX_POWER_AFTER_A2	0x0eac
#define IQK_REG_OFDM0_TRX_PATH_EN	0x0c04
#define IQK_REG_OFDM0_TR_MUX_PAR	0x0c08
#define IQK_REG_FPGA0_XCD_RF_INT_SW	0x0874
#define IQK_REG_OFDM0_XA_TX_IQ_IMB	0x0c80
#define IQK_REG_OFDM0_XC_TX_AFE		0x0c94
#define IQK_REG_OFDM0_ECCA_THRESH	0x0c4c
#define IQK_REG_OFDM0_XA_RX_IQ_IMB	0x0c14
#define IQK_REG_OFDM0_RX_IQ_EXT_ANTA	0x0ca0
#define IQK_REG_OFDM0_AGC_RSSI_TABLE	0x0c78
#define IQK_MASK_H3BYTES		0xffffff00
#define IQK_DELAY_MS			25
#define IQK_MAX_TOLERANCE		5

#define RTL8189FTV_TX_POWER_INDEX_MAX	0x3f

struct rtl8189ftv_reg32val {
	u16 reg;
	u32 val;
};

struct rtl8189ftv_rfregval {
	u8 reg;
	u32 val;
};

/*
 * PHY, AGC and RF initialization tables derived from Realtek v5.15.6
 * (hal/phydm/rtl8188f/halhwimg8188f_{bb,rf}.c) and Linux rtl8xxxu,
 * GPL-2.0.
 */
static const struct rtl8189ftv_reg32val rtl8189ftv_phy_init_table[] = {
	{0x800, 0x80045700}, {0x804, 0x00000001},
	{0x808, 0x0000fc00}, {0x80c, 0x0000000a},
	{0x810, 0x10001331}, {0x814, 0x020c3d10},
	{0x818, 0x00200385}, {0x81c, 0x00000000},
	{0x820, 0x01000100}, {0x824, 0x00390204},
	{0x828, 0x00000000}, {0x82c, 0x00000000},
	{0x830, 0x00000000}, {0x834, 0x00000000},
	{0x838, 0x00000000}, {0x83c, 0x00000000},
	{0x840, 0x00010000}, {0x844, 0x00000000},
	{0x848, 0x00000000}, {0x84c, 0x00000000},
	{0x850, 0x00030000}, {0x854, 0x00000000},
	{0x858, 0x569a569a}, {0x85c, 0x569a569a},
	{0x860, 0x00000130}, {0x864, 0x00000000},
	{0x868, 0x00000000}, {0x86c, 0x27272700},
	{0x870, 0x00000000}, {0x874, 0x25004000},
	{0x878, 0x00000808}, {0x87c, 0x004f0201},
	{0x880, 0xb0000b1e}, {0x884, 0x00000007},
	{0x888, 0x00000000}, {0x88c, 0xccc000c0},
	{0x890, 0x00000800}, {0x894, 0xfffffffe},
	{0x898, 0x40302010}, {0x89c, 0x00706050},
	{0x900, 0x00000000}, {0x904, 0x00000023},
	{0x908, 0x00000000}, {0x90c, 0x81121111},
	{0x910, 0x00000002}, {0x914, 0x00000201},
	{0x948, 0x99000000}, {0x94c, 0x00000010},
	{0x950, 0x20003000}, {0x954, 0x4a880000},
	{0x958, 0x4bc5d87a}, {0x95c, 0x04eb9b79},
	{0x96c, 0x00000003}, {0xa00, 0x00d046c8},
	{0xa04, 0x80ff800c}, {0xa08, 0x8c038300},
	{0xa0c, 0x2e7f120f}, {0xa10, 0x9500bb78},
	{0xa14, 0x1114d028}, {0xa18, 0x00881117},
	{0xa1c, 0x89140f00}, {0xa20, 0xd1d80000},
	{0xa24, 0x5a7da0bd}, {0xa28, 0x0000223b},
	{0xa2c, 0x00d30000}, {0xa70, 0x101fbf00},
	{0xa74, 0x00000007}, {0xa78, 0x00008900},
	{0xa7c, 0x225b0606}, {0xa80, 0x218075b1},
	{0xa84, 0x00120000}, {0xa88, 0x040c0000},
	{0xa8c, 0x12345678}, {0xa90, 0xabcdef00},
	{0xa94, 0x001b1b89}, {0xa98, 0x05100000},
	{0xa9c, 0x3f000000}, {0xaa0, 0x00000000},
	{0xb2c, 0x00000000}, {0xc00, 0x48071d40},
	{0xc04, 0x03a05611}, {0xc08, 0x000000e4},
	{0xc0c, 0x6c6c6c6c}, {0xc10, 0x18800000},
	{0xc14, 0x40000100}, {0xc18, 0x08800000},
	{0xc1c, 0x40000100}, {0xc20, 0x00000000},
	{0xc24, 0x00000000}, {0xc28, 0x00000000},
	{0xc2c, 0x00000000}, {0xc30, 0x69e9cc4a},
	{0xc34, 0x31000040}, {0xc38, 0x21688080},
	{0xc3c, 0x00001714}, {0xc40, 0x1f78403f},
	{0xc44, 0x00010036}, {0xc48, 0xec020107},
	{0xc4c, 0x007f037f}, {0xc50, 0x69553420},
	{0xc54, 0x43bc0094}, {0xc58, 0x00013169},
	{0xc5c, 0x00250492}, {0xc60, 0x00000000},
	{0xc64, 0x7112848b}, {0xc68, 0x47c07bff},
	{0xc6c, 0x00000036}, {0xc70, 0x2c7f000d},
	{0xc74, 0x020600db}, {0xc78, 0x0000001f},
	{0xc7c, 0x00b91612}, {0xc80, 0x390000e4},
	{0xc84, 0x21f60000}, {0xc88, 0x40000100},
	{0xc8c, 0x20200000}, {0xc90, 0x00091521},
	{0xc94, 0x00000000}, {0xc98, 0x00121820},
	{0xc9c, 0x00007f7f}, {0xca0, 0x00000000},
	{0xca4, 0x000300a0}, {0xca8, 0x00000000},
	{0xcac, 0x00000000}, {0xcb0, 0x00000000},
	{0xcb4, 0x00000000}, {0xcb8, 0x00000000},
	{0xcbc, 0x28000000}, {0xcc0, 0x00000000},
	{0xcc4, 0x00000000}, {0xcc8, 0x00000000},
	{0xccc, 0x00000000}, {0xcd0, 0x00000000},
	{0xcd4, 0x00000000}, {0xcd8, 0x64b22427},
	{0xcdc, 0x00766932}, {0xce0, 0x00222222},
	{0xce4, 0x10000000}, {0xce8, 0x37644302},
	{0xcec, 0x2f97d40c}, {0xd00, 0x04030740},
	{0xd04, 0x40020401}, {0xd08, 0x0000907f},
	{0xd0c, 0x20010201}, {0xd10, 0xa0633333},
	{0xd14, 0x3333bc53}, {0xd18, 0x7a8f5b6f},
	{0xd2c, 0xcb979975}, {0xd30, 0x00000000},
	{0xd34, 0x40608000}, {0xd38, 0x98000000},
	{0xd3c, 0x40127353}, {0xd40, 0x00000000},
	{0xd44, 0x00000000}, {0xd48, 0x00000000},
	{0xd4c, 0x00000000}, {0xd50, 0x6437140a},
	{0xd54, 0x00000000}, {0xd58, 0x00000282},
	{0xd5c, 0x30032064}, {0xd60, 0x4653de68},
	{0xd64, 0x04518a3c}, {0xd68, 0x00002101},
	{0xd6c, 0x2a201c16}, {0xd70, 0x1812362e},
	{0xd74, 0x322c2220}, {0xd78, 0x000e3c24},
	{0xe00, 0x2d2d2d2d}, {0xe04, 0x2d2d2d2d},
	{0xe08, 0x0390272d}, {0xe10, 0x2d2d2d2d},
	{0xe14, 0x2d2d2d2d}, {0xe18, 0x2d2d2d2d},
	{0xe1c, 0x2d2d2d2d}, {0xe28, 0x00000000},
	{0xe30, 0x1000dc1f}, {0xe34, 0x10008c1f},
	{0xe38, 0x02140102}, {0xe3c, 0x681604c2},
	{0xe40, 0x01007c00}, {0xe44, 0x01004800},
	{0xe48, 0xfb000000}, {0xe4c, 0x000028d1},
	{0xe50, 0x1000dc1f}, {0xe54, 0x10008c1f},
	{0xe58, 0x02140102}, {0xe5c, 0x28160d05},
	{0xe60, 0x00000008}, {0xe60, 0x021400a0},
	{0xe64, 0x281600a0}, {0xe6c, 0x01c00010},
	{0xe70, 0x01c00010}, {0xe74, 0x02000010},
	{0xe78, 0x02000010}, {0xe7c, 0x02000010},
	{0xe80, 0x02000010}, {0xe84, 0x01c00010},
	{0xe88, 0x02000010}, {0xe8c, 0x01c00010},
	{0xed0, 0x01c00010}, {0xed4, 0x01c00010},
	{0xed8, 0x01c00010}, {0xedc, 0x00000010},
	{0xee0, 0x00000010}, {0xeec, 0x03c00010},
	{0xf14, 0x00000003}, {0xf4c, 0x00000000},
	{0xf00, 0x00000300},
	{0xffff, 0xffffffff},
};

static const struct rtl8189ftv_reg32val rtl8189ftv_agc_table[] = {
	{0xC78, 0xFC000001}, {0xC78, 0xFB010001},
	{0xC78, 0xFA020001}, {0xC78, 0xF9030001},
	{0xC78, 0xF8040001}, {0xC78, 0xF7050001},
	{0xC78, 0xF6060001}, {0xC78, 0xF5070001},
	{0xC78, 0xF4080001}, {0xC78, 0xF3090001},
	{0xC78, 0xF20A0001}, {0xC78, 0xF10B0001},
	{0xC78, 0xF00C0001}, {0xC78, 0xEF0D0001},
	{0xC78, 0xEE0E0001}, {0xC78, 0xED0F0001},
	{0xC78, 0xEC100001}, {0xC78, 0xEB110001},
	{0xC78, 0xEA120001}, {0xC78, 0xE9130001},
	{0xC78, 0xE8140001}, {0xC78, 0xE7150001},
	{0xC78, 0xE6160001}, {0xC78, 0xE5170001},
	{0xC78, 0xE4180001}, {0xC78, 0xE3190001},
	{0xC78, 0xE21A0001}, {0xC78, 0xE11B0001},
	{0xC78, 0xE01C0001}, {0xC78, 0xC21D0001},
	{0xC78, 0xC11E0001}, {0xC78, 0xC01F0001},
	{0xC78, 0xA5200001}, {0xC78, 0xA4210001},
	{0xC78, 0xA3220001}, {0xC78, 0xA2230001},
	{0xC78, 0xA1240001}, {0xC78, 0xA0250001},
	{0xC78, 0x65260001}, {0xC78, 0x64270001},
	{0xC78, 0x63280001}, {0xC78, 0x62290001},
	{0xC78, 0x612A0001}, {0xC78, 0x442B0001},
	{0xC78, 0x432C0001}, {0xC78, 0x422D0001},
	{0xC78, 0x412E0001}, {0xC78, 0x402F0001},
	{0xC78, 0x21300001}, {0xC78, 0x20310001},
	{0xC78, 0x05320001}, {0xC78, 0x04330001},
	{0xC78, 0x03340001}, {0xC78, 0x02350001},
	{0xC78, 0x01360001}, {0xC78, 0x00370001},
	{0xC78, 0x00380001}, {0xC78, 0x00390001},
	{0xC78, 0x003A0001}, {0xC78, 0x003B0001},
	{0xC78, 0x003C0001}, {0xC78, 0x003D0001},
	{0xC78, 0x003E0001}, {0xC78, 0x003F0001},
	{0xC50, 0x69553422}, {0xC50, 0x69553420},
	{0xffff, 0xffffffff}
};

static const struct rtl8189ftv_rfregval rtl8189ftv_radioa_init_table[] = {
	{0x00, 0x00030000}, {0x08, 0x00008400},
	{0x18, 0x00000407}, {0x19, 0x00000012},
	{0x1b, 0x00000c6c}, {0x1e, 0x00080009},
	{0x1f, 0x00000880}, {0x2f, 0x0001a060},
	{0x3f, 0x00028000}, {0x42, 0x000060c0},
	{0x57, 0x000d0000}, {0x58, 0x000c0160},
	{0x67, 0x00001552}, {0x83, 0x00000000},
	{0xb0, 0x000ff9f0}, {0xb1, 0x00022218},
	{0xb2, 0x00034c00}, {0xb4, 0x0004484b},
	{0xb5, 0x0000112a}, {0xb6, 0x0000053e},
	{0xb7, 0x00010408}, {0xb8, 0x00010200},
	{0xb9, 0x00080001}, {0xba, 0x00040001},
	{0xbb, 0x00000400}, {0xbf, 0x000c0000},
	{0xc2, 0x00002400}, {0xc3, 0x00000009},
	{0xc4, 0x00040c91}, {0xc5, 0x00099999},
	{0xc6, 0x000000a3}, {0xc7, 0x0008f820},
	{0xc8, 0x00076c06}, {0xc9, 0x00000000},
	{0xca, 0x00080000}, {0xdf, 0x00000180},
	{0xef, 0x000001a0}, {0x51, 0x000e8333},
	{0x52, 0x000fac88}, {0x53, 0x00000103},
	{0x54, 0x00055007}, {0x56, 0x000517f0},
	{0x35, 0x00000099}, {0x35, 0x00000199},
	{0x35, 0x00000299}, {0x5f, 0x000fffff},
	{0x36, 0x00000064}, {0x36, 0x00008064},
	{0x36, 0x00010064}, {0x36, 0x00018064},
	{0x18, 0x00000c07}, {0x5a, 0x00048000},
	{0x19, 0x000739d0}, {0x34, 0x0000add2},
	{0x34, 0x00009dcf}, {0x34, 0x00008cf2},
	{0x34, 0x00007cef}, {0x34, 0x00006cec},
	{0x34, 0x00005ce9}, {0x34, 0x00004cce},
	{0x34, 0x00003ccb}, {0x34, 0x00002cc8},
	{0x34, 0x00001c4b}, {0x34, 0x00000c48},
	{0x00, 0x00030159}, {0x84, 0x00048000},
	{0x86, 0x0000002a}, {0x87, 0x00000025},
	{0x8e, 0x00065540}, {0x8f, 0x00088000},
	{0xef, 0x000020a0}, {0x3b, 0x000f0f00},
	{0x3b, 0x000e0b00}, {0x3b, 0x000d0900},
	{0x3b, 0x000c0700}, {0x3b, 0x000b0600},
	{0x3b, 0x000a0400}, {0x3b, 0x00090200},
	{0x3b, 0x00080000}, {0x3b, 0x0007bf00},
	{0x3b, 0x00060b00}, {0x3b, 0x0005c900},
	{0x3b, 0x00040700}, {0x3b, 0x00030600},
	{0x3b, 0x0002d500}, {0x3b, 0x00010200},
	{0x3b, 0x0000e000}, {0xef, 0x000000a0},
	{0xef, 0x00000010}, {0x3b, 0x0000c0a8},
	{0x3b, 0x00010400}, {0xef, 0x00000000},
	{0xef, 0x00080000}, {0x30, 0x00010000},
	{0x31, 0x0000000f}, {0x32, 0x00007efe},
	{0xef, 0x00000000}, {0x00, 0x00010159},
	{0x18, 0x0000fc07}, {0xfe, 0x00000000},
	{0xfe, 0x00000000}, {0x1f, 0x00080003},
	{0xfe, 0x00000000}, {0xfe, 0x00000000},
	{0x1e, 0x00000001}, {0x1f, 0x00080000},
	{0x00, 0x00033d95},
	{0xff, 0xffffffff}
};

static const struct rtl8189ftv_rfregval rtl8189ftv_cut_b_radioa_init_table[] = {
	{0x00, 0x00030000}, {0x08, 0x00008400},
	{0x18, 0x00000407}, {0x19, 0x00000012},
	{0x1b, 0x00000c6c}, {0x1e, 0x00080009},
	{0x1f, 0x00000880}, {0x2f, 0x0001a060},
	{0x3f, 0x00028000}, {0x42, 0x000060c0},
	{0x57, 0x000d0000}, {0x58, 0x000c0160},
	{0x67, 0x00001552}, {0x83, 0x00000000},
	{0xb0, 0x000ff9f0}, {0xb1, 0x00022218},
	{0xb2, 0x00034c00}, {0xb4, 0x0004484b},
	{0xb5, 0x0000112a}, {0xb6, 0x0000053e},
	{0xb7, 0x00010408}, {0xb8, 0x00010200},
	{0xb9, 0x00080001}, {0xba, 0x00040001},
	{0xbb, 0x00000400}, {0xbf, 0x000c0000},
	{0xc2, 0x00002400}, {0xc3, 0x00000009},
	{0xc4, 0x00040c91}, {0xc5, 0x00099999},
	{0xc6, 0x000000a3}, {0xc7, 0x0008f820},
	{0xc8, 0x00076c06}, {0xc9, 0x00000000},
	{0xca, 0x00080000}, {0xdf, 0x00000180},
	{0xef, 0x000001a0}, {0x51, 0x000e8231},
	{0x52, 0x000fac88}, {0x53, 0x000001c1},
	{0x54, 0x00055007}, {0x56, 0x000517f0},
	{0x35, 0x00000090}, {0x35, 0x00000190},
	{0x35, 0x00000290}, {0x5f, 0x000fffff},
	{0x36, 0x00001064}, {0x36, 0x00009064},
	{0x36, 0x00011064}, {0x36, 0x00019064},
	{0x18, 0x00000c07}, {0x5a, 0x00048000},
	{0x19, 0x000739d0}, {0x34, 0x0000add2},
	{0x34, 0x00009dcf}, {0x34, 0x00008cf2},
	{0x34, 0x00007cef}, {0x34, 0x00006cec},
	{0x34, 0x00005ce9}, {0x34, 0x00004cce},
	{0x34, 0x00003ccb}, {0x34, 0x00002cc8},
	{0x34, 0x00001c4b}, {0x34, 0x00000c48},
	{0x00, 0x00030159}, {0x84, 0x00048000},
	{0x86, 0x0000002a}, {0x87, 0x00000025},
	{0x8e, 0x00065540}, {0x8f, 0x00088000},
	{0xef, 0x000020a0}, {0x3b, 0x000f0f00},
	{0x3b, 0x000e0b00}, {0x3b, 0x000d0900},
	{0x3b, 0x000c0700}, {0x3b, 0x000b0600},
	{0x3b, 0x000a0400}, {0x3b, 0x00090200},
	{0x3b, 0x00080000}, {0x3b, 0x0007bf00},
	{0x3b, 0x00060b00}, {0x3b, 0x0005c900},
	{0x3b, 0x00040700}, {0x3b, 0x00030600},
	{0x3b, 0x0002d500}, {0x3b, 0x00010200},
	{0x3b, 0x0000e000}, {0xef, 0x000000a0},
	{0xef, 0x00000010}, {0x3b, 0x0000c0a8},
	{0x3b, 0x00010400}, {0xef, 0x00000000},
	{0xef, 0x00080000}, {0x30, 0x00010000},
	{0x31, 0x0000000f}, {0x32, 0x00007efe},
	{0xef, 0x00000000}, {0x00, 0x00010159},
	{0x18, 0x0000fc07}, {0xfe, 0x00000000},
	{0xfe, 0x00000000}, {0x1f, 0x00080003},
	{0xfe, 0x00000000}, {0xfe, 0x00000000},
	{0x1e, 0x00000001}, {0x1f, 0x00080000},
	{0x00, 0x00033d95},
	{0xff, 0xffffffff}
};

static int rtl8189ftv_phy_read32(struct rtl8189ftv_dev *rtl, u32 addr,
				 u32 *val)
{
	return rtl8189ftv_sdio_read32(rtl, addr, val);
}

static int rtl8189ftv_phy_update32(struct rtl8189ftv_dev *rtl, u32 addr,
				   u32 clear, u32 set)
{
	u32 val;
	int ret;

	ret = rtl8189ftv_phy_read32(rtl, addr, &val);
	if (ret)
		return ret;
	val &= ~clear;
	val |= set;
	return rtl8189ftv_sdio_write32(rtl, addr, val);
}

/* Realtek PHY helpers take the value aligned to the mask's LSB. */
static void rtl8189ftv_phy_set32(struct rtl8189ftv_dev *rtl, u32 addr,
				 u32 mask, u32 val)
{
	val = (val << __ffs(mask)) & mask;
	rtl8189ftv_phy_update32(rtl, addr, mask, val);
}

static u32 rtl8189ftv_phy_rf_read(struct rtl8189ftv_dev *rtl, u8 reg)
{
	u32 hssia, val32, retval = 0;
	int ret;

	ret = rtl8189ftv_phy_read32(rtl, REG_FPGA0_XA_HSSI_PARM2, &hssia);
	if (ret)
		return 0;

	val32 = hssia;
	val32 &= ~FPGA0_HSSI_PARM2_ADDR_MASK;
	val32 |= (u32)reg << FPGA0_HSSI_PARM2_ADDR_SHIFT;
	val32 |= FPGA0_HSSI_PARM2_EDGE_READ;
	hssia &= ~FPGA0_HSSI_PARM2_EDGE_READ;
	rtl8189ftv_sdio_write32(rtl, REG_FPGA0_XA_HSSI_PARM2, hssia);
	udelay(10);

	rtl8189ftv_sdio_write32(rtl, REG_FPGA0_XA_HSSI_PARM2, val32);
	udelay(100);

	hssia |= FPGA0_HSSI_PARM2_EDGE_READ;
	rtl8189ftv_sdio_write32(rtl, REG_FPGA0_XA_HSSI_PARM2, hssia);
	udelay(10);

	ret = rtl8189ftv_phy_read32(rtl, REG_FPGA0_XA_HSSI_PARM1, &val32);
	if (ret)
		return 0;

	if (val32 & FPGA0_HSSI_PARM1_PI)
		rtl8189ftv_phy_read32(rtl, REG_HSPI_XA_READBACK, &retval);
	else
		rtl8189ftv_phy_read32(rtl, REG_FPGA0_XA_LSSI_READBACK,
				      &retval);

	return retval & FPGA0_LSSI_PARM_DATA_MASK;
}

static int rtl8189ftv_phy_rf_write(struct rtl8189ftv_dev *rtl, u8 reg,
				   u32 data)
{
	u32 dataaddr;
	int ret;

	data &= FPGA0_LSSI_PARM_DATA_MASK;
	dataaddr = ((u32)reg << FPGA0_LSSI_PARM_ADDR_SHIFT) | data;
	ret = rtl8189ftv_sdio_write32(rtl, REG_FPGA0_XA_LSSI_PARM, dataaddr);
	udelay(1);
	return ret;
}

static int rtl8189ftv_phy_write_table(struct rtl8189ftv_dev *rtl,
				      const struct rtl8189ftv_reg32val *table)
{
	int ret;
	int i;

	for (i = 0; table[i].reg != 0xffff; i++) {
		ret = rtl8189ftv_sdio_write32(rtl, table[i].reg,
					      table[i].val);
		if (ret)
			return ret;
		udelay(1);
	}

	return 0;
}

static int rtl8189ftv_phy_write_rf_table(struct rtl8189ftv_dev *rtl,
					 const struct rtl8189ftv_rfregval *table)
{
	int ret;
	int i;

	for (i = 0; ; i++) {
		u8 reg = table[i].reg;
		u32 val = table[i].val;

		if (reg == 0xff && val == 0xffffffff)
			break;

		switch (reg) {
		case 0xfe:
			msleep(50);
			continue;
		case 0xfd:
			mdelay(5);
			continue;
		case 0xfc:
			mdelay(1);
			continue;
		case 0xfb:
			udelay(50);
			continue;
		case 0xfa:
			udelay(5);
			continue;
		case 0xf9:
			udelay(1);
			continue;
		}

		ret = rtl8189ftv_phy_rf_write(rtl, reg, val);
		if (ret)
			return ret;
		udelay(1);
	}

	return 0;
}

static int rtl8189ftv_phy_init_rf(struct rtl8189ftv_dev *rtl)
{
	u16 val16, rfsi_rfenv;
	int ret;

	ret = rtl8189ftv_sdio_read16(rtl, REG_FPGA0_XA_RF_SW_CTRL, &val16);
	if (ret)
		return ret;
	rfsi_rfenv = val16 & FPGA0_RF_RFENV;

	ret = rtl8189ftv_phy_update32(rtl, REG_FPGA0_XA_RF_INT_OE, 0,
				      BIT(20));
	if (ret)
		return ret;
	udelay(1);

	ret = rtl8189ftv_phy_update32(rtl, REG_FPGA0_XA_RF_INT_OE, 0,
				      BIT(4));
	if (ret)
		return ret;
	udelay(1);

	ret = rtl8189ftv_phy_update32(rtl, REG_FPGA0_XA_HSSI_PARM2,
				      FPGA0_HSSI_3WIRE_ADDR_LEN, 0);
	if (ret)
		return ret;
	udelay(1);

	ret = rtl8189ftv_phy_update32(rtl, REG_FPGA0_XA_HSSI_PARM2,
				      FPGA0_HSSI_3WIRE_DATA_LEN, 0);
	if (ret)
		return ret;
	udelay(1);

	if (rtl->chip_cut == 1)
		ret = rtl8189ftv_phy_write_rf_table(
			rtl, rtl8189ftv_cut_b_radioa_init_table);
	else
		ret = rtl8189ftv_phy_write_rf_table(
			rtl, rtl8189ftv_radioa_init_table);
	if (ret)
		return ret;

	ret = rtl8189ftv_sdio_read16(rtl, REG_FPGA0_XA_RF_SW_CTRL, &val16);
	if (ret)
		return ret;
	val16 &= ~FPGA0_RF_RFENV;
	val16 |= rfsi_rfenv;
	return rtl8189ftv_sdio_write16(rtl, REG_FPGA0_XA_RF_SW_CTRL, val16);
}

static int rtl8189ftv_phy_set_crystal_cap(struct rtl8189ftv_dev *rtl,
					  u8 crystal_cap)
{
	u32 val32;
	int ret;

	ret = rtl8189ftv_phy_read32(rtl, REG_AFE_XTAL_CTRL, &val32);
	if (ret)
		return ret;

	val32 &= ~(XTAL1_MASK | XTAL0_MASK);
	val32 |= ((u32)crystal_cap << 17) | ((u32)crystal_cap << 11);
	return rtl8189ftv_sdio_write32(rtl, REG_AFE_XTAL_CTRL, val32);
}

static u8 rtl8189ftv_tx_power_clamp(int val)
{
	if (val < 0)
		return 0;
	if (val > RTL8189FTV_TX_POWER_INDEX_MAX)
		return RTL8189FTV_TX_POWER_INDEX_MAX;
	return val;
}

static void rtl8189ftv_phy_channel_to_group(int channel, int *group,
					    int *cck_group)
{
	if (channel < 3)
		*group = 0;
	else if (channel < 6)
		*group = 1;
	else if (channel < 9)
		*group = 2;
	else if (channel < 12)
		*group = 3;
	else
		*group = 4;

	*cck_group = channel == 14 ? 5 : *group;
}

static int rtl8189ftv_phy_set_tx_power(struct rtl8189ftv_dev *rtl,
				       int channel, bool ht40)
{
	u32 val32, ofdm, mcs;
	u8 cck, ofdmbase, mcsbase;
	int group, cck_group;
	int ret;

	rtl8189ftv_phy_channel_to_group(channel, &group, &cck_group);
	cck = rtl->cck_tx_power_index[cck_group];

	ret = rtl8189ftv_phy_read32(rtl, REG_TX_AGC_A_CCK1_MCS32, &val32);
	if (ret)
		return ret;
	val32 &= 0xffff00ff;
	val32 |= (u32)cck << 8;
	ret = rtl8189ftv_sdio_write32(rtl, REG_TX_AGC_A_CCK1_MCS32, val32);
	if (ret)
		return ret;

	ret = rtl8189ftv_phy_read32(rtl, REG_TX_AGC_B_CCK11_A_CCK2_11,
				    &val32);
	if (ret)
		return ret;
	val32 &= 0xff;
	val32 |= ((u32)cck << 8) | ((u32)cck << 16) | ((u32)cck << 24);
	ret = rtl8189ftv_sdio_write32(rtl, REG_TX_AGC_B_CCK11_A_CCK2_11,
				      val32);
	if (ret)
		return ret;

	ofdmbase = rtl8189ftv_tx_power_clamp(
		rtl->ht40_1s_tx_power_index[group] + rtl->ofdm_tx_power_diff);
	ofdm = (u32)ofdmbase | ((u32)ofdmbase << 8) |
	      ((u32)ofdmbase << 16) | ((u32)ofdmbase << 24);

	ret = rtl8189ftv_sdio_write32(rtl, REG_TX_AGC_A_RATE18_06, ofdm);
	if (ret)
		return ret;
	ret = rtl8189ftv_sdio_write32(rtl, REG_TX_AGC_A_RATE54_24, ofdm);
	if (ret)
		return ret;

	mcsbase = rtl8189ftv_tx_power_clamp(
		rtl->ht40_1s_tx_power_index[group] +
		(ht40 ? 0 : rtl->ht20_tx_power_diff));
	mcs = (u32)mcsbase | ((u32)mcsbase << 8) |
	      ((u32)mcsbase << 16) | ((u32)mcsbase << 24);

	ret = rtl8189ftv_sdio_write32(rtl, REG_TX_AGC_A_MCS03_MCS00, mcs);
	if (ret)
		return ret;
	ret = rtl8189ftv_sdio_write32(rtl, REG_TX_AGC_A_MCS07_MCS04, mcs);
	if (ret)
		return ret;
	ret = rtl8189ftv_sdio_write32(rtl, REG_TX_AGC_A_MCS11_MCS08, mcs);
	if (ret)
		return ret;
	return rtl8189ftv_sdio_write32(rtl, REG_TX_AGC_A_MCS15_MCS12, mcs);
}

struct rtl8189ftv_phy_iqk_state {
	u32 adda_backup[16];
	u8 mac8_backup[3];
	u32 mac32_backup;
	u32 bb_backup[9];
	u32 lok_result;
	bool pi_enabled;
};

static const u32 rtl8189ftv_phy_iqk_adda_regs[16] = {
	0x085c, 0x0e6c, 0x0e70, 0x0e74,
	0x0e78, 0x0e7c, 0x0e80, 0x0e84,
	0x0e88, 0x0e8c, 0x0ed0, 0x0ed4,
	0x0ed8, 0x0edc, 0x0ee0, 0x0eec,
};

static const u32 rtl8189ftv_phy_iqk_bb_regs[9] = {
	0x0c04, 0x0c08, 0x0874, 0x0b68,
	0x0b6c, 0x0870, 0x0860, 0x0864,
	0x0800,
};

static u32 rtl8189ftv_phy_iqk_read_bb(struct rtl8189ftv_dev *rtl, u32 addr)
{
	u32 val = 0;

	rtl8189ftv_phy_read32(rtl, addr, &val);
	return val;
}

static void rtl8189ftv_phy_iqk_write_bb(struct rtl8189ftv_dev *rtl, u32 addr,
					u32 val)
{
	rtl8189ftv_sdio_write32(rtl, addr, val);
}

static void rtl8189ftv_phy_iqk_set_bb(struct rtl8189ftv_dev *rtl, u32 addr,
				      u32 mask, u32 val)
{
	rtl8189ftv_phy_set32(rtl, addr, mask, val);
}

static void rtl8189ftv_phy_iqk_write_rf(struct rtl8189ftv_dev *rtl, u8 reg,
					u32 val)
{
	rtl8189ftv_phy_rf_write(rtl, reg, val);
}

static void rtl8189ftv_phy_iqk_set_rf(struct rtl8189ftv_dev *rtl, u8 reg,
				      u32 mask, u32 val)
{
	u32 old = rtl8189ftv_phy_rf_read(rtl, reg);

	val = (val << __ffs(mask)) & mask;
	rtl8189ftv_phy_rf_write(rtl, reg, (old & ~mask) | val);
}

static u32 rtl8189ftv_phy_iqk_read_rf(struct rtl8189ftv_dev *rtl, u8 reg)
{
	return rtl8189ftv_phy_rf_read(rtl, reg);
}

static u8 rtl8189ftv_phy_iqk_path_a_tx(struct rtl8189ftv_dev *rtl,
				       struct rtl8189ftv_phy_iqk_state *state)
{
	u32 reg_eac, reg_e94, reg_e9c;

	rtl8189ftv_phy_iqk_set_bb(rtl, IQK_REG_FPGA0_IQK,
				  IQK_MASK_H3BYTES, 0);
	rtl8189ftv_phy_iqk_set_rf(rtl, 0xef, BIT(19), 1);
	rtl8189ftv_phy_iqk_write_rf(rtl, 0x30, 0x20000);
	rtl8189ftv_phy_iqk_write_rf(rtl, 0x31, 0x0000f);
	rtl8189ftv_phy_iqk_write_rf(rtl, 0x32, 0x07ff7);
	rtl8189ftv_phy_iqk_write_rf(rtl, 0xdf, 0x980);
	rtl8189ftv_phy_iqk_write_rf(rtl, 0x56, 0x5102a);

	rtl8189ftv_phy_iqk_set_bb(rtl, IQK_REG_FPGA0_IQK,
				  IQK_MASK_H3BYTES, 0x808000);
	rtl8189ftv_phy_iqk_write_bb(rtl, IQK_REG_TX_IQK_TONE_A, 0x18008c1c);
	rtl8189ftv_phy_iqk_write_bb(rtl, IQK_REG_RX_IQK_TONE_A, 0x38008c1c);
	rtl8189ftv_phy_iqk_write_bb(rtl, IQK_REG_TX_IQK_PI_A, 0x821403ff);
	rtl8189ftv_phy_iqk_write_bb(rtl, IQK_REG_RX_IQK_PI_A, 0x28160000);
	rtl8189ftv_phy_iqk_write_bb(rtl, IQK_REG_IQK_AGC_RSP, 0x00462911);
	rtl8189ftv_phy_iqk_write_bb(rtl, IQK_REG_IQK_AGC_PTS, 0xf9000000);
	rtl8189ftv_phy_iqk_write_bb(rtl, IQK_REG_IQK_AGC_PTS, 0xf8000000);

	msleep(IQK_DELAY_MS);

	rtl8189ftv_phy_iqk_set_bb(rtl, IQK_REG_FPGA0_IQK,
				  IQK_MASK_H3BYTES, 0);
	rtl8189ftv_phy_iqk_write_rf(rtl, 0xdf, 0x180);
	state->lok_result = rtl8189ftv_phy_iqk_read_rf(rtl, 0x8);

	reg_eac = rtl8189ftv_phy_iqk_read_bb(rtl, IQK_REG_RX_POWER_AFTER_A2);
	reg_e94 = rtl8189ftv_phy_iqk_read_bb(rtl, IQK_REG_TX_POWER_BEFORE_A);
	reg_e9c = rtl8189ftv_phy_iqk_read_bb(rtl, IQK_REG_TX_POWER_AFTER_A);

	if (!(reg_eac & BIT(28)) &&
	    ((reg_e94 & 0x03ff0000) >> 16) != 0x142 &&
	    ((reg_e9c & 0x03ff0000) >> 16) != 0x42)
		return 1;

	return 0;
}

static u8 rtl8189ftv_phy_iqk_path_a_rx(struct rtl8189ftv_dev *rtl,
				       struct rtl8189ftv_phy_iqk_state *state)
{
	u32 reg_eac, reg_e94, reg_e9c, reg_ea4, tmp;
	u8 result = 0;

	rtl8189ftv_phy_iqk_set_bb(rtl, IQK_REG_FPGA0_IQK,
				  IQK_MASK_H3BYTES, 0);
	rtl8189ftv_phy_iqk_set_rf(rtl, 0xef, BIT(19), 1);
	rtl8189ftv_phy_iqk_write_rf(rtl, 0x30, 0x30000);
	rtl8189ftv_phy_iqk_write_rf(rtl, 0x31, 0x0000f);
	rtl8189ftv_phy_iqk_write_rf(rtl, 0x32, 0xf1173);
	rtl8189ftv_phy_iqk_write_rf(rtl, 0xdf, 0x980);
	rtl8189ftv_phy_iqk_write_rf(rtl, 0x56, 0x5102a);
	rtl8189ftv_phy_iqk_set_bb(rtl, IQK_REG_FPGA0_IQK,
				  IQK_MASK_H3BYTES, 0x808000);
	rtl8189ftv_phy_iqk_write_bb(rtl, IQK_REG_TX_IQK, 0x01007c00);
	rtl8189ftv_phy_iqk_write_bb(rtl, IQK_REG_RX_IQK, 0x01004800);
	rtl8189ftv_phy_iqk_write_bb(rtl, IQK_REG_TX_IQK_TONE_A, 0x10008c1c);
	rtl8189ftv_phy_iqk_write_bb(rtl, IQK_REG_RX_IQK_TONE_A, 0x30008c1c);
	rtl8189ftv_phy_iqk_write_bb(rtl, IQK_REG_TX_IQK_PI_A, 0x82160fff);
	rtl8189ftv_phy_iqk_write_bb(rtl, IQK_REG_RX_IQK_PI_A, 0x28160000);
	rtl8189ftv_phy_iqk_write_bb(rtl, IQK_REG_IQK_AGC_RSP, 0x00462911);
	rtl8189ftv_phy_iqk_write_bb(rtl, IQK_REG_IQK_AGC_PTS, 0xf9000000);
	rtl8189ftv_phy_iqk_write_bb(rtl, IQK_REG_IQK_AGC_PTS, 0xf8000000);

	msleep(IQK_DELAY_MS);

	rtl8189ftv_phy_iqk_set_bb(rtl, IQK_REG_FPGA0_IQK,
				  IQK_MASK_H3BYTES, 0);
	rtl8189ftv_phy_iqk_write_rf(rtl, 0xdf, 0x180);

	reg_eac = rtl8189ftv_phy_iqk_read_bb(rtl, IQK_REG_RX_POWER_AFTER_A2);
	reg_e94 = rtl8189ftv_phy_iqk_read_bb(rtl, IQK_REG_TX_POWER_BEFORE_A);
	reg_e9c = rtl8189ftv_phy_iqk_read_bb(rtl, IQK_REG_TX_POWER_AFTER_A);

	if (!(reg_eac & BIT(28)) &&
	    ((reg_e94 & 0x03ff0000) >> 16) != 0x142 &&
	    ((reg_e9c & 0x03ff0000) >> 16) != 0x42)
		result |= 0x01;
	else
		return result;

	tmp = 0x80007c00 | (reg_e94 & 0x03ff0000) |
	      ((reg_e9c & 0x03ff0000) >> 16);
	rtl8189ftv_phy_iqk_write_bb(rtl, IQK_REG_TX_IQK, tmp);

	rtl8189ftv_phy_iqk_set_bb(rtl, IQK_REG_FPGA0_IQK,
				  IQK_MASK_H3BYTES, 0);
	rtl8189ftv_phy_iqk_set_rf(rtl, 0xef, BIT(19), 1);
	rtl8189ftv_phy_iqk_write_rf(rtl, 0x30, 0x30000);
	rtl8189ftv_phy_iqk_write_rf(rtl, 0x31, 0x0000f);
	rtl8189ftv_phy_iqk_write_rf(rtl, 0x32, 0xf7ff2);
	rtl8189ftv_phy_iqk_write_rf(rtl, 0xdf, 0x980);
	rtl8189ftv_phy_iqk_write_rf(rtl, 0x56, 0x51000);
	rtl8189ftv_phy_iqk_set_bb(rtl, IQK_REG_FPGA0_IQK,
				  IQK_MASK_H3BYTES, 0x808000);
	rtl8189ftv_phy_iqk_write_bb(rtl, IQK_REG_RX_IQK, 0x01004800);
	rtl8189ftv_phy_iqk_write_bb(rtl, IQK_REG_TX_IQK_TONE_A, 0x30008c1c);
	rtl8189ftv_phy_iqk_write_bb(rtl, IQK_REG_RX_IQK_TONE_A, 0x10008c1c);
	rtl8189ftv_phy_iqk_write_bb(rtl, IQK_REG_TX_IQK_PI_A, 0x82160000);
	rtl8189ftv_phy_iqk_write_bb(rtl, IQK_REG_RX_IQK_PI_A, 0x281613ff);
	rtl8189ftv_phy_iqk_write_bb(rtl, IQK_REG_IQK_AGC_RSP, 0x0046a911);
	rtl8189ftv_phy_iqk_write_bb(rtl, IQK_REG_IQK_AGC_PTS, 0xf9000000);
	rtl8189ftv_phy_iqk_write_bb(rtl, IQK_REG_IQK_AGC_PTS, 0xf8000000);

	msleep(IQK_DELAY_MS);

	rtl8189ftv_phy_iqk_set_bb(rtl, IQK_REG_FPGA0_IQK,
				  IQK_MASK_H3BYTES, 0);
	rtl8189ftv_phy_iqk_write_rf(rtl, 0xdf, 0x180);
	rtl8189ftv_phy_iqk_write_rf(rtl, 0x8, state->lok_result);

	reg_eac = rtl8189ftv_phy_iqk_read_bb(rtl, IQK_REG_RX_POWER_AFTER_A2);
	reg_ea4 = rtl8189ftv_phy_iqk_read_bb(rtl, IQK_REG_RX_POWER_BEFORE_A2);

	if (!(reg_eac & BIT(27)) &&
	    ((reg_ea4 & 0x03ff0000) >> 16) != 0x132 &&
	    ((reg_eac & 0x03ff0000) >> 16) != 0x36)
		result |= 0x02;

	return result;
}

static bool
rtl8189ftv_phy_iqk_similarity_compare(s32 result[][8], u8 c1, u8 c2)
{
	u32 i, j, diff, similarity = 0;
	u8 final_candidate[2] = { 0xff, 0xff };
	s32 tmp1, tmp2;
	bool similar = true;

	for (i = 0; i < 8; i++) {
		if (i == 1 || i == 3 || i == 5 || i == 7) {
			tmp1 = (result[c1][i] & 0x200) ?
			       (s32)(result[c1][i] | 0xfffffc00) :
			       result[c1][i];
			tmp2 = (result[c2][i] & 0x200) ?
			       (s32)(result[c2][i] | 0xfffffc00) :
			       result[c2][i];
		} else {
			tmp1 = result[c1][i];
			tmp2 = result[c2][i];
		}

		diff = (tmp1 > tmp2) ? (tmp1 - tmp2) : (tmp2 - tmp1);
		if (diff > IQK_MAX_TOLERANCE) {
			if ((i == 2 || i == 6) && !similarity) {
				if (result[c1][i] + result[c1][i + 1] == 0)
					final_candidate[i / 4] = c2;
				else if (result[c2][i] + result[c2][i + 1] == 0)
					final_candidate[i / 4] = c1;
				else
					similarity |= BIT(i);
			} else {
				similarity |= BIT(i);
			}
		}
	}

	if (similarity == 0) {
		for (i = 0; i < 2; i++) {
			if (final_candidate[i] != 0xff) {
				for (j = i * 4; j < (i + 1) * 4 - 2; j++)
					result[3][j] = result[final_candidate[i]][j];
				similar = false;
			}
		}
		return similar;
	}

	if (!(similarity & 0x03)) {
		for (i = 0; i < 2; i++)
			result[3][i] = result[c1][i];
	}
	if (!(similarity & 0x0c)) {
		for (i = 2; i < 4; i++)
			result[3][i] = result[c1][i];
	}

	return false;
}

static void
rtl8189ftv_phy_iqk_path_a_fill_matrix(struct rtl8189ftv_dev *rtl,
				      bool ok, s32 result[][8],
				      u8 candidate, bool tx_only)
{
	u32 oldval_0, x, y, reg;
	s32 tx0_a, tx0_c;

	if (candidate == 0xff || !ok)
		return;

	oldval_0 = (rtl8189ftv_phy_iqk_read_bb(rtl,
					       IQK_REG_OFDM0_XA_TX_IQ_IMB) >>
		    22) & 0x3ff;
	x = result[candidate][0];
	if (x & 0x200)
		x |= 0xfffffc00;
	tx0_a = (x * oldval_0) >> 8;
	rtl8189ftv_phy_iqk_set_bb(rtl, IQK_REG_OFDM0_XA_TX_IQ_IMB, 0x3ff,
				  tx0_a);
	rtl8189ftv_phy_iqk_set_bb(rtl, IQK_REG_OFDM0_ECCA_THRESH, BIT(31),
				  (x * oldval_0 >> 7) & 1);

	y = result[candidate][1];
	if (y & 0x200)
		y |= 0xfffffc00;
	tx0_c = (y * oldval_0) >> 8;
	rtl8189ftv_phy_iqk_set_bb(rtl, IQK_REG_OFDM0_XC_TX_AFE,
				  0xf0000000, (tx0_c & 0x3c0) >> 6);
	rtl8189ftv_phy_iqk_set_bb(rtl, IQK_REG_OFDM0_XA_TX_IQ_IMB,
				  0x003f0000, tx0_c & 0x3f);
	rtl8189ftv_phy_iqk_set_bb(rtl, IQK_REG_OFDM0_ECCA_THRESH, BIT(29),
				  (y * oldval_0 >> 7) & 1);

	if (tx_only)
		return;

	reg = result[candidate][2];
	rtl8189ftv_phy_iqk_set_bb(rtl, IQK_REG_OFDM0_XA_RX_IQ_IMB, 0x3ff,
				  reg);
	reg = result[candidate][3] & 0x3f;
	rtl8189ftv_phy_iqk_set_bb(rtl, IQK_REG_OFDM0_XA_RX_IQ_IMB, 0xfc00,
				  reg);
	reg = (result[candidate][3] >> 6) & 0xf;
	rtl8189ftv_phy_iqk_set_bb(rtl, IQK_REG_OFDM0_RX_IQ_EXT_ANTA,
				  0xf0000000, reg);
}

static void
rtl8189ftv_phy_iqk_pass(struct rtl8189ftv_dev *rtl,
			struct rtl8189ftv_phy_iqk_state *state,
			s32 result[][8], u32 pass)
{
	u32 tmp_c50 = rtl8189ftv_phy_iqk_read_bb(rtl, 0x0c50) & 0xff;
	u8 rx_ok;
	int i, retry;

	if (pass == 0) {
		static const u32 mac8_regs[3] = { 0x0522, 0x0550, 0x0551 };

		for (i = 0; i < ARRAY_SIZE(state->adda_backup); i++)
			state->adda_backup[i] =
				rtl8189ftv_phy_iqk_read_bb(rtl,
							   rtl8189ftv_phy_iqk_adda_regs[i]);
		for (i = 0; i < 3; i++)
			rtl8189ftv_sdio_read8(rtl, mac8_regs[i],
					      &state->mac8_backup[i]);
		state->mac32_backup = 0;
		rtl8189ftv_sdio_read32(rtl, 0x0040,
				       &state->mac32_backup);
		for (i = 0; i < ARRAY_SIZE(state->bb_backup); i++)
			state->bb_backup[i] =
				rtl8189ftv_phy_iqk_read_bb(rtl,
							   rtl8189ftv_phy_iqk_bb_regs[i]);
		state->pi_enabled =
			rtl8189ftv_phy_iqk_read_bb(rtl,
						   REG_FPGA0_XA_HSSI_PARM1) &
			BIT(8);
	}

	for (i = 0; i < ARRAY_SIZE(rtl8189ftv_phy_iqk_adda_regs); i++)
		rtl8189ftv_phy_iqk_write_bb(rtl,
					    rtl8189ftv_phy_iqk_adda_regs[i],
					    0x03c00014);

	rtl8189ftv_phy_iqk_write_bb(rtl, IQK_REG_OFDM0_TRX_PATH_EN,
				    0x03a05600);
	rtl8189ftv_phy_iqk_write_bb(rtl, IQK_REG_OFDM0_TR_MUX_PAR,
				    0x000800e4);
	rtl8189ftv_phy_iqk_write_bb(rtl, IQK_REG_FPGA0_XCD_RF_INT_SW,
				    0x25204000);
	rtl8189ftv_phy_iqk_set_bb(rtl, 0x0520, 0x00ff0000, 0xff);
	rtl8189ftv_phy_iqk_set_bb(rtl, IQK_REG_FPGA0_IQK,
				  IQK_MASK_H3BYTES, 0x808000);
	rtl8189ftv_phy_iqk_write_bb(rtl, IQK_REG_TX_IQK, 0x01007c00);
	rtl8189ftv_phy_iqk_write_bb(rtl, IQK_REG_RX_IQK, 0x01004800);

	for (retry = 0; retry < 2; retry++) {
		if (rtl8189ftv_phy_iqk_path_a_tx(rtl, state)) {
			rtl8189ftv_phy_iqk_set_bb(rtl, IQK_REG_FPGA0_IQK,
						  IQK_MASK_H3BYTES, 0);
			state->lok_result =
				rtl8189ftv_phy_iqk_read_rf(rtl, 0x8);
			result[pass][0] =
				(rtl8189ftv_phy_iqk_read_bb(rtl,
							    IQK_REG_TX_POWER_BEFORE_A) &
				 0x03ff0000) >> 16;
			result[pass][1] =
				(rtl8189ftv_phy_iqk_read_bb(rtl,
							    IQK_REG_TX_POWER_AFTER_A) &
				 0x03ff0000) >> 16;
			break;
		}
	}

	for (retry = 0; retry < 2; retry++) {
		rx_ok = rtl8189ftv_phy_iqk_path_a_rx(rtl, state);
		if (rx_ok == 0x03) {
			result[pass][2] =
				(rtl8189ftv_phy_iqk_read_bb(rtl,
							    IQK_REG_RX_POWER_BEFORE_A2) &
				 0x03ff0000) >> 16;
			result[pass][3] =
				(rtl8189ftv_phy_iqk_read_bb(rtl,
							    IQK_REG_RX_POWER_AFTER_A2) &
				 0x03ff0000) >> 16;
			break;
		}
	}

	rtl8189ftv_phy_iqk_set_bb(rtl, IQK_REG_FPGA0_IQK,
				  IQK_MASK_H3BYTES, 0);

	if (pass != 0) {
		if (!state->pi_enabled) {
			rtl8189ftv_phy_iqk_write_bb(rtl,
						    REG_FPGA0_XA_HSSI_PARM1,
						    0x01000000);
			rtl8189ftv_phy_iqk_write_bb(rtl, 0x0828, 0x01000000);
		}
		for (i = 0; i < ARRAY_SIZE(rtl8189ftv_phy_iqk_adda_regs); i++)
			rtl8189ftv_phy_iqk_write_bb(rtl,
						    rtl8189ftv_phy_iqk_adda_regs[i],
						    state->adda_backup[i]);
		for (i = 0; i < 3; i++)
			rtl8189ftv_sdio_write8(rtl,
					       (i == 0) ? 0x0522 :
					       (i == 1) ? 0x0550 : 0x0551,
					       state->mac8_backup[i]);
		rtl8189ftv_phy_iqk_write_bb(rtl, 0x0040, state->mac32_backup);
		for (i = 0; i < ARRAY_SIZE(rtl8189ftv_phy_iqk_bb_regs); i++)
			rtl8189ftv_phy_iqk_write_bb(rtl,
						    rtl8189ftv_phy_iqk_bb_regs[i],
						    state->bb_backup[i]);
		rtl8189ftv_phy_iqk_set_bb(rtl, 0x0c50, 0xff, 0x50);
		rtl8189ftv_phy_iqk_set_bb(rtl, 0x0c50, 0xff, tmp_c50);
		rtl8189ftv_phy_iqk_write_bb(rtl, IQK_REG_TX_IQK_TONE_A,
					    0x01008c00);
		rtl8189ftv_phy_iqk_write_bb(rtl, IQK_REG_RX_IQK_TONE_A,
					    0x01008c00);
	}
}

void rtl8189ftv_phy_iq_calibrate(struct rtl8189ftv_dev *rtl)
{
	s32 result[4][8] = {};
	struct rtl8189ftv_phy_iqk_state state = {};
	u8 candidate = 0xff;
	u32 reg_tmp = 0;
	bool patha_ok = false;
	int i, j;

	for (i = 0; i < 3; i++) {
		rtl8189ftv_phy_iqk_pass(rtl, &state, result, i);
		if (i == 1) {
			if (rtl8189ftv_phy_iqk_similarity_compare(result, 0, 1)) {
				candidate = 0;
				break;
			}
		}
		if (i == 2) {
			if (rtl8189ftv_phy_iqk_similarity_compare(result, 0, 2)) {
				candidate = 0;
				break;
			}
			if (rtl8189ftv_phy_iqk_similarity_compare(result, 1, 2)) {
				candidate = 1;
			} else {
				for (j = 0; j < 8; j++)
					reg_tmp += result[3][j];
				candidate = reg_tmp ? 3 : 0xff;
			}
		}
	}

	if (candidate != 0xff) {
		patha_ok = true;
		if (result[candidate][0] != 0)
			rtl8189ftv_phy_iqk_path_a_fill_matrix(rtl, patha_ok,
							      result,
							      candidate,
							      result[candidate][2] == 0);
		dev_info(rtl->dev,
			 "IQK: candidate=%u tx_before=0x%x tx_after=0x%x rx_before=0x%x rx_after=0x%x\n",
			 candidate, result[candidate][0], result[candidate][1],
			 result[candidate][2], result[candidate][3]);
	} else {
		dev_warn(rtl->dev, "IQK failed, using default calibration\n");
	}

	if (rtl8189ftv_debug & RTL8189FTV_DEBUG_TX)
		dev_info(rtl->dev,
			 "IQK regs: c80=0x%08x c94=0x%08x c14=0x%08x ca0=0x%08x c4c=0x%08x\n",
			 rtl8189ftv_phy_iqk_read_bb(rtl, IQK_REG_OFDM0_XA_TX_IQ_IMB),
			 rtl8189ftv_phy_iqk_read_bb(rtl, IQK_REG_OFDM0_XC_TX_AFE),
			 rtl8189ftv_phy_iqk_read_bb(rtl, IQK_REG_OFDM0_XA_RX_IQ_IMB),
			 rtl8189ftv_phy_iqk_read_bb(rtl, IQK_REG_OFDM0_RX_IQ_EXT_ANTA),
			 rtl8189ftv_phy_iqk_read_bb(rtl, IQK_REG_OFDM0_ECCA_THRESH));
}

static void rtl8189ftv_phy_spur_calibration(struct rtl8189ftv_dev *rtl,
					    u8 channel)
{
	static const u32 frequencies[15] = {
		[5] = 0xFCCD, [6] = 0xFC4D, [7] = 0xFFCD,
		[8] = 0xFF4D, [11] = 0xFDCD, [13] = 0xFCCD,
		[14] = 0xFF9A,
	};
	static const u32 reg_d40[15] = {
		[5] = 0x06000000, [6] = 0x00000600, [13] = 0x06000000,
	};
	static const u32 reg_d44[15] = {
		[11] = 0x04000000,
	};
	static const u32 reg_d4c[15] = {
		[7] = 0x06000000, [8] = 0x00000380, [14] = 0x00180000,
	};
	static const u8 notch_filter[15] = {
		[5] = 0xB, [6] = 0x4, [7] = 0x3, [8] = 0xA,
		[11] = 0x19, [13] = 0xB, [14] = 0x5,
	};
	const u8 threshold = 0x16;
	bool do_notch, hw_ctrl, sw_ctrl, hw_ctrl_s1 = false, sw_ctrl_s1 = false;
	u32 val32, initial_gain, reg948;

	rtl8189ftv_phy_update32(rtl, REG_OFDM0_RX_D_SYNC_PATH, BIT(9), 0);

	if (channel <= 14 && frequencies[channel]) {
		rtl8189ftv_phy_read32(rtl, REG_S0S1_PATH_SWITCH, &reg948);
		hw_ctrl = reg948 & BIT(6);
		sw_ctrl = !hw_ctrl;

		if (hw_ctrl) {
			rtl8189ftv_phy_read32(rtl, REG_FPGA0_XB_RF_INT_OE,
					      &val32);
			val32 &= GENMASK(5, 3);
			hw_ctrl_s1 = val32 == BIT(3);
		} else if (sw_ctrl) {
			sw_ctrl_s1 = !(reg948 & BIT(9));
		}

		if (hw_ctrl_s1 || sw_ctrl_s1) {
			rtl8189ftv_phy_read32(rtl, REG_OFDM0_XA_AGC_CORE1,
					      &initial_gain);

			rtl8189ftv_phy_update32(rtl, REG_FPGA0_RF_MODE,
						FPGA_RF_MODE_CCK, 0);

			val32 = initial_gain & ~OFDM0_X_AGC_CORE1_IGI_MASK;
			val32 |= 0x30;
			rtl8189ftv_sdio_write32(rtl, REG_OFDM0_XA_AGC_CORE1,
						val32);

			rtl8189ftv_sdio_write32(rtl, REG_FPGA0_ANALOG4,
						0xccf000c0);
			rtl8189ftv_sdio_write32(rtl, REG_FPGA0_PSD_FUNC,
						frequencies[channel]);
			rtl8189ftv_sdio_write32(rtl, REG_FPGA0_PSD_FUNC,
						0x400000 |
						frequencies[channel]);

			msleep(30);

			rtl8189ftv_phy_read32(rtl, REG_FPGA0_PSD_REPORT,
					      &val32);
			do_notch = val32 >= threshold;

			rtl8189ftv_sdio_write32(rtl, REG_FPGA0_PSD_FUNC,
						frequencies[channel]);
			rtl8189ftv_sdio_write32(rtl, REG_FPGA0_ANALOG4,
						0xccc000c0);
			rtl8189ftv_phy_update32(rtl, REG_FPGA0_RF_MODE, 0,
						FPGA_RF_MODE_CCK);
			rtl8189ftv_sdio_write32(rtl, REG_OFDM0_XA_AGC_CORE1,
						initial_gain);

			if (do_notch && channel <= 14 &&
			    notch_filter[channel]) {
				rtl8189ftv_phy_update32(rtl,
							REG_OFDM0_RX_D_SYNC_PATH,
							GENMASK(28, 24),
							(u32)notch_filter[channel] << 24);
				rtl8189ftv_phy_update32(rtl,
							REG_OFDM0_RX_D_SYNC_PATH,
							0, BIT(9));
				rtl8189ftv_sdio_write32(rtl,
							REG_OFDM1_CSI_FIX_MASK1,
							reg_d40[channel]);
				rtl8189ftv_sdio_write32(rtl,
							REG_OFDM1_CSI_FIX_MASK2,
							reg_d44[channel]);
				rtl8189ftv_sdio_write32(rtl, 0xd48, 0);
				rtl8189ftv_sdio_write32(rtl, 0xd4c,
							reg_d4c[channel]);
				rtl8189ftv_phy_update32(rtl,
							REG_OFDM1_CFO_TRACKING,
							0, BIT(28));
				return;
			}
		}
	}

	rtl8189ftv_phy_update32(rtl, REG_OFDM0_RX_D_SYNC_PATH, BIT(9), 0);
	rtl8189ftv_phy_update32(rtl, REG_OFDM1_CFO_TRACKING, BIT(28), 0);
}

static int rtl8189ftv_phy_lc_calibrate(struct rtl8189ftv_dev *rtl)
{
	u32 val32, rf_amode, lstf;
	int i;
	int ret;

	ret = rtl8189ftv_phy_read32(rtl, REG_OFDM1_LSTF, &lstf);
	if (ret)
		return ret;

	if (lstf & OFDM_LSTF_MASK) {
		val32 = lstf & ~OFDM_LSTF_MASK;
		ret = rtl8189ftv_sdio_write32(rtl, REG_OFDM1_LSTF, val32);
		if (ret)
			return ret;
	} else {
		ret = rtl8189ftv_sdio_write8(rtl, REG_TXPAUSE, 0xff);
		if (ret)
			return ret;
	}

	rf_amode = rtl8189ftv_phy_rf_read(rtl, RF6052_REG_MODE_AG);
	ret = rtl8189ftv_phy_rf_write(rtl, RF6052_REG_MODE_AG,
				      rf_amode | BIT(15));
	if (ret)
		return ret;

	for (i = 0; i < 100; i++) {
		if (!(rtl8189ftv_phy_rf_read(rtl, RF6052_REG_MODE_AG) & BIT(15)))
			break;
		usleep_range(10000, 11000);
	}

	if (i == 100)
		dev_warn(rtl->dev, "LC calibration timed out\n");

	ret = rtl8189ftv_phy_rf_write(rtl, RF6052_REG_MODE_AG, rf_amode);
	if (ret)
		return ret;

	if (lstf & OFDM_LSTF_MASK)
		return rtl8189ftv_sdio_write32(rtl, REG_OFDM1_LSTF, lstf);

	return rtl8189ftv_sdio_write8(rtl, REG_TXPAUSE, 0);
}

int rtl8189ftv_phy_config_channel(struct rtl8189ftv_dev *rtl, u8 channel,
				  bool ht40, bool sec_ch_above)
{
	u8 primary = channel;
	u8 center;
	u8 subchannel;
	u32 val32;
	int ret;

	center = channel;
	if (ht40)
		center += sec_ch_above ? 2 : -2;

	val32 = rtl8189ftv_phy_rf_read(rtl, RF6052_REG_MODE_AG);
	val32 &= ~MODE_AG_CHANNEL_MASK;
	val32 |= primary;
	ret = rtl8189ftv_phy_rf_write(rtl, RF6052_REG_MODE_AG, val32);
	if (ret)
		return ret;

	/* Vendor calibrates spurs relative to the primary channel LO. */
	rtl8189ftv_phy_spur_calibration(rtl, primary);

	ret = rtl8189ftv_phy_update32(rtl, REG_FPGA0_RF_MODE,
				      FPGA_RF_MODE,
				      ht40 ? FPGA_RF_MODE : 0);
	if (ret)
		return ret;
	ret = rtl8189ftv_phy_update32(rtl, REG_FPGA1_RF_MODE,
				      FPGA_RF_MODE,
				      ht40 ? FPGA_RF_MODE : 0);
	if (ret)
		return ret;

	ret = rtl8189ftv_phy_update32(rtl, REG_FPGA0_RF_MODE, 0,
				      GENMASK(10, 8));
	if (ret)
		return ret;

	ret = rtl8189ftv_phy_update32(rtl, REG_FPGA0_RF_MODE, BIT(13),
				      BIT(14) | BIT(12));
	if (ret)
		return ret;

	ret = rtl8189ftv_phy_update32(rtl, REG_OFDM0_TX_PSDO_NOISE_WEIGHT,
				      GENMASK(31, 30), 0);
	if (ret)
		return ret;

	ret = rtl8189ftv_phy_update32(rtl, REG_OFDM0_TX_PSDO_NOISE_WEIGHT,
				      BIT(29), BIT(28));
	if (ret)
		return ret;

	ret = rtl8189ftv_phy_update32(rtl, REG_OFDM0_XA_RX_AFE,
				      BIT(29), BIT(28));
	if (ret)
		return ret;

	ret = rtl8189ftv_phy_update32(rtl, REG_OFDM_RX_DFIR, BIT(19), 0);
	if (ret)
		return ret;

	ret = rtl8189ftv_phy_update32(rtl, REG_OFDM_RX_DFIR, GENMASK(23, 20),
				      BIT(21) | (ht40 ? BIT(22) : BIT(20)));
	if (ret)
		return ret;

	if (ht40) {
		ret = rtl8189ftv_phy_update32(rtl, REG_CCK0_SYSTEM,
					      CCK0_SIDEBAND,
					      sec_ch_above ? 0 : CCK0_SIDEBAND);
		if (ret)
			return ret;

		subchannel = sec_ch_above ? 2 : 1;
		ret = rtl8189ftv_phy_update32(rtl, REG_DATA_SUBCHANNEL,
					      GENMASK(3, 0), subchannel);
		if (ret)
			return ret;
	} else {
		ret = rtl8189ftv_phy_update32(rtl, REG_CCK0_SYSTEM,
					      CCK0_SIDEBAND, 0);
		if (ret)
			return ret;

		ret = rtl8189ftv_phy_update32(rtl, REG_DATA_SUBCHANNEL,
					      GENMASK(3, 0), 0);
		if (ret)
			return ret;
	}

	ret = rtl8189ftv_phy_update32(rtl, REG_RESPONSE_RATE_SET,
				      RSR_RSC_BANDWIDTH_40M, 0);
	if (ret)
		return ret;

	val32 = rtl8189ftv_phy_rf_read(rtl, RF6052_REG_MODE_AG);
	val32 &= ~(MODE_AG_CHANNEL_MASK | MODE_AG_BW_20MHZ_8723B);
	val32 |= center;
	val32 |= ht40 ? MODE_AG_BW_40MHZ_8723B : MODE_AG_BW_20MHZ_8723B;
	ret = rtl8189ftv_phy_rf_write(rtl, RF6052_REG_MODE_AG, val32);
	if (ret)
		return ret;

	ret = rtl8189ftv_phy_rf_write(rtl, RF6052_REG_RXG_MIX_SWBW,
				      ht40 ? 0x00025 : 0x00065);
	if (ret)
		return ret;

	ret = rtl8189ftv_phy_rf_write(rtl, RF6052_REG_RX_BB2,
				      ht40 ? 0x00800 : 0x0);
	if (ret)
		return ret;

	ret = rtl8189ftv_phy_rf_write(rtl, RF6052_REG_GAIN_CCA, 0x00140);
	if (ret)
		return ret;

	ret = rtl8189ftv_phy_rf_write(rtl, RF6052_REG_RX_G2, 0x00c6c);
	if (ret)
		return ret;

	ret = rtl8189ftv_phy_set_tx_power(rtl, primary, ht40);
	if (ret)
		return ret;

	rtl->current_channel = primary;
	rtl8189ftv_phy_read32(rtl, REG_TX_AGC_A_RATE18_06, &val32);
	dev_info(rtl->dev,
		 "channel %u (%s) configured: RF_MODE_AG=0x%06x TX_AGC=0x%08x\n",
		 primary, ht40 ? "HT40" : "20MHz",
		 rtl8189ftv_phy_rf_read(rtl, RF6052_REG_MODE_AG), val32);
	return 0;
}

int rtl8189ftv_phy_enable_rf(struct rtl8189ftv_dev *rtl)
{
	int ret;

	ret = rtl8189ftv_sdio_write8(rtl, REG_RF_CTRL,
				     RF_ENABLE | RF_RSTB | RF_SDMRSTB);
	if (ret)
		return ret;

	ret = rtl8189ftv_phy_update32(rtl, REG_OFDM0_TRX_PATH_ENABLE,
				      OFDM_RF_PATH_RX_MASK |
				      OFDM_RF_PATH_TX_MASK,
				      OFDM_RF_PATH_RX_A |
				      OFDM_RF_PATH_TX_A);
	if (ret)
		return ret;

	return rtl8189ftv_sdio_write8(rtl, REG_TXPAUSE, 0);
}

int rtl8189ftv_phy_init(struct rtl8189ftv_dev *rtl)
{
	u16 val16;
	u32 val32;
	int ret;

	dev_info(rtl->dev, "PHY init: cut %c crystal_cap=0x%02x\n",
		 rtl->chip_cut <= 25 ? 'A' + rtl->chip_cut : '?',
		 rtl->crystal_cap);

	ret = rtl8189ftv_sdio_read16(rtl, REG_SYS_FUNC, &val16);
	if (ret)
		return ret;
	ret = rtl8189ftv_sdio_write16(rtl, REG_SYS_FUNC,
				      val16 | SYS_FUNC_BB_GLB_RSTN |
				      SYS_FUNC_BBRSTB | SYS_FUNC_DIO_RF);
	if (ret)
		return ret;

	ret = rtl8189ftv_sdio_write8(rtl, REG_RF_CTRL,
				     RF_ENABLE | RF_RSTB | RF_SDMRSTB);
	if (ret)
		return ret;

	usleep_range(10, 20);

	ret = rtl8189ftv_phy_rf_write(rtl, RF6052_REG_IQADJ_G1, 0x780);
	if (ret)
		return ret;

	ret = rtl8189ftv_sdio_write8(rtl, REG_SYS_FUNC,
				     SYS_FUNC_BB_GLB_RSTN | SYS_FUNC_BBRSTB |
				     SYS_FUNC_USBA | SYS_FUNC_USBD);
	if (ret)
		return ret;

	ret = rtl8189ftv_phy_write_table(rtl, rtl8189ftv_phy_init_table);
	if (ret)
		return ret;

	ret = rtl8189ftv_phy_write_table(rtl, rtl8189ftv_agc_table);
	if (ret)
		return ret;

	ret = rtl8189ftv_phy_init_rf(rtl);
	if (ret)
		return ret;

	ret = rtl8189ftv_sdio_write32(rtl, REG_FPGA0_TX_INFO, 0x00000003);
	if (ret)
		return ret;

	val32 = FPGA0_RF_TRSW | FPGA0_RF_TRSWB | FPGA0_RF_ANTSW |
		FPGA0_RF_ANTSWB |
		((FPGA0_RF_ANTSW | FPGA0_RF_ANTSWB) <<
		 FPGA0_RF_BD_CTRL_SHIFT) |
		FPGA0_RF_PAPE |
		(FPGA0_RF_PAPE << FPGA0_RF_BD_CTRL_SHIFT);
	ret = rtl8189ftv_sdio_write32(rtl, REG_FPGA0_XAB_RF_SW_CTRL, val32);
	if (ret)
		return ret;

	ret = rtl8189ftv_sdio_write32(rtl, REG_FPGA0_XA_RF_INT_OE, 0x66f60210);
	if (ret)
		return ret;

	ret = rtl8189ftv_phy_set_crystal_cap(rtl, rtl->crystal_cap);
	if (ret)
		return ret;

	ret = rtl8189ftv_sdio_write8(rtl, REG_CCK_PD_THRESH,
				     CCK_PD_TYPE1_LV1_TH);
	if (ret)
		return ret;

	ret = rtl8189ftv_phy_set_tx_power(rtl, 6, false);
	if (ret)
		return ret;

	ret = rtl8189ftv_phy_lc_calibrate(rtl);
	if (ret)
		return ret;

	ret = rtl8189ftv_phy_enable_rf(rtl);
	if (ret)
		return ret;

	ret = rtl8189ftv_phy_update32(rtl, REG_FPGA0_RF_MODE, 0,
				      FPGA_RF_MODE_CCK | FPGA_RF_MODE_OFDM);
	if (ret)
		return ret;

	return rtl8189ftv_phy_config_channel(rtl, 6, false, false);
}
