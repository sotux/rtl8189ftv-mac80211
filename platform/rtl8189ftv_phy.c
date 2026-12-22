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
 * PHY, AGC and RF initialization tables derived from Linux rtl8xxxu
 * (drivers/net/wireless/realtek/rtl8xxxu/8188f.c), GPL-2.0-only.
 */
static const struct rtl8189ftv_reg32val rtl8189ftv_phy_init_table[] = {
	{0x800, 0x80045700}, {0x804, 0x00000001},
	{0x808, 0x0000FC00}, {0x80C, 0x0000000A},
	{0x810, 0x10001331}, {0x814, 0x020C3D10},
	{0x818, 0x00200385}, {0x81C, 0x00000000},
	{0x820, 0x01000100}, {0x824, 0x00390204},
	{0x828, 0x00000000}, {0x82C, 0x00000000},
	{0x830, 0x00000000}, {0x834, 0x00000000},
	{0x838, 0x00000000}, {0x83C, 0x00000000},
	{0x840, 0x00010000}, {0x844, 0x00000000},
	{0x848, 0x00000000}, {0x84C, 0x00000000},
	{0x850, 0x00030000}, {0x854, 0x00000000},
	{0x858, 0x569A569A}, {0x85C, 0x569A569A},
	{0x860, 0x00000130}, {0x864, 0x00000000},
	{0x868, 0x00000000}, {0x86C, 0x27272700},
	{0x870, 0x00000000}, {0x874, 0x25004000},
	{0x878, 0x00000808}, {0x87C, 0x004F0201},
	{0x880, 0xB0000B1E}, {0x884, 0x00000007},
	{0x888, 0x00000000}, {0x88C, 0xCCC000C0},
	{0x890, 0x00000800}, {0x894, 0xFFFFFFFE},
	{0x898, 0x40302010}, {0x89C, 0x00706050},
	{0x900, 0x00000000}, {0x904, 0x00000023},
	{0x908, 0x00000000}, {0x90C, 0x81121111},
	{0x910, 0x00000002}, {0x914, 0x00000201},
	{0x948, 0x99000000}, {0x94C, 0x00000010},
	{0x950, 0x20003000}, {0x954, 0x4A880000},
	{0x958, 0x4BC5D87A}, {0x95C, 0x04EB9B79},
	{0x96C, 0x00000003}, {0xA00, 0x00D047C8},
	{0xA04, 0x80FF800C}, {0xA08, 0x8C898300},
	{0xA0C, 0x2E7F120F}, {0xA10, 0x9500BB78},
	{0xA14, 0x1114D028}, {0xA18, 0x00881117},
	{0xA1C, 0x89140F00}, {0xA20, 0xD1D80000},
	{0xA24, 0x5A7DA0BD}, {0xA28, 0x0000223B},
	{0xA2C, 0x00D30000}, {0xA70, 0x101FBF00},
	{0xA74, 0x00000007}, {0xA78, 0x00000900},
	{0xA7C, 0x225B0606}, {0xA80, 0x218075B1},
	{0xA84, 0x00120000}, {0xA88, 0x040C0000},
	{0xA8C, 0x12345678}, {0xA90, 0xABCDEF00},
	{0xA94, 0x001B1B89}, {0xA98, 0x05100000},
	{0xA9C, 0x3F000000}, {0xAA0, 0x00000000},
	{0xB2C, 0x00000000}, {0xC00, 0x48071D40},
	{0xC04, 0x03A05611}, {0xC08, 0x000000E4},
	{0xC0C, 0x6C6C6C6C}, {0xC10, 0x18800000},
	{0xC14, 0x40000100}, {0xC18, 0x08800000},
	{0xC1C, 0x40000100}, {0xC20, 0x00000000},
	{0xC24, 0x00000000}, {0xC28, 0x00000000},
	{0xC2C, 0x00000000}, {0xC30, 0x69E9CC4A},
	{0xC34, 0x31000040}, {0xC38, 0x21688080},
	{0xC3C, 0x00001714}, {0xC40, 0x1F78403F},
	{0xC44, 0x00010036}, {0xC48, 0xEC020107},
	{0xC4C, 0x007F037F}, {0xC50, 0x69553420},
	{0xC54, 0x43BC0094}, {0xC58, 0x00013169},
	{0xC5C, 0x00250492}, {0xC60, 0x00000000},
	{0xC64, 0x7112848B}, {0xC68, 0x47C07BFF},
	{0xC6C, 0x00000036}, {0xC70, 0x2C7F000D},
	{0xC74, 0x020600DB}, {0xC78, 0x0000001F},
	{0xC7C, 0x00B91612}, {0xC80, 0x390000E4},
	{0xC84, 0x11F60000},
	{0xC88, 0x40000100}, {0xC8C, 0x20200000},
	{0xC90, 0x00091521}, {0xC94, 0x00000000},
	{0xC98, 0x00121820}, {0xC9C, 0x00007F7F},
	{0xCA0, 0x00000000}, {0xCA4, 0x000300A0},
	{0xCA8, 0x00000000}, {0xCAC, 0x00000000},
	{0xCB0, 0x00000000}, {0xCB4, 0x00000000},
	{0xCB8, 0x00000000}, {0xCBC, 0x28000000},
	{0xCC0, 0x00000000}, {0xCC4, 0x00000000},
	{0xCC8, 0x00000000}, {0xCCC, 0x00000000},
	{0xCD0, 0x00000000}, {0xCD4, 0x00000000},
	{0xCD8, 0x64B22427}, {0xCDC, 0x00766932},
	{0xCE0, 0x00222222}, {0xCE4, 0x10000000},
	{0xCE8, 0x37644302}, {0xCEC, 0x2F97D40C},
	{0xD00, 0x04030740}, {0xD04, 0x40020401},
	{0xD08, 0x0000907F}, {0xD0C, 0x20010201},
	{0xD10, 0xA0633333}, {0xD14, 0x3333BC53},
	{0xD18, 0x7A8F5B6F}, {0xD2C, 0xCB979975},
	{0xD30, 0x00000000}, {0xD34, 0x80608000},
	{0xD38, 0x98000000}, {0xD3C, 0x40127353},
	{0xD40, 0x00000000}, {0xD44, 0x00000000},
	{0xD48, 0x00000000}, {0xD4C, 0x00000000},
	{0xD50, 0x6437140A}, {0xD54, 0x00000000},
	{0xD58, 0x00000282}, {0xD5C, 0x30032064},
	{0xD60, 0x4653DE68}, {0xD64, 0x04518A3C},
	{0xD68, 0x00002101}, {0xD6C, 0x2A201C16},
	{0xD70, 0x1812362E}, {0xD74, 0x322C2220},
	{0xD78, 0x000E3C24}, {0xE00, 0x2D2D2D2D},
	{0xE04, 0x2D2D2D2D}, {0xE08, 0x0390272D},
	{0xE10, 0x2D2D2D2D}, {0xE14, 0x2D2D2D2D},
	{0xE18, 0x2D2D2D2D}, {0xE1C, 0x2D2D2D2D},
	{0xE28, 0x00000000}, {0xE30, 0x1000DC1F},
	{0xE34, 0x10008C1F}, {0xE38, 0x02140102},
	{0xE3C, 0x681604C2}, {0xE40, 0x01007C00},
	{0xE44, 0x01004800}, {0xE48, 0xFB000000},
	{0xE4C, 0x000028D1}, {0xE50, 0x1000DC1F},
	{0xE54, 0x10008C1F}, {0xE58, 0x02140102},
	{0xE5C, 0x28160D05}, {0xE60, 0x00000008},
	{0xE60, 0x021400A0}, {0xE64, 0x281600A0},
	{0xE6C, 0x01C00010}, {0xE70, 0x01C00010},
	{0xE74, 0x02000010}, {0xE78, 0x02000010},
	{0xE7C, 0x02000010}, {0xE80, 0x02000010},
	{0xE84, 0x01C00010}, {0xE88, 0x02000010},
	{0xE8C, 0x01C00010}, {0xED0, 0x01C00010},
	{0xED4, 0x01C00010}, {0xED8, 0x01C00010},
	{0xEDC, 0x00000010}, {0xEE0, 0x00000010},
	{0xEEC, 0x03C00010}, {0xF14, 0x00000003},
	{0xF4C, 0x00000000}, {0xF00, 0x00000300},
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
	{0x1B, 0x00001C6C},
	{0x1E, 0x00080009}, {0x1F, 0x00000880},
	{0x2F, 0x0001A060}, {0x3F, 0x00028000},
	{0x42, 0x000060C0}, {0x57, 0x000D0000},
	{0x58, 0x000C0160}, {0x67, 0x00001552},
	{0x83, 0x00000000}, {0xB0, 0x000FF9F0},
	{0xB1, 0x00022218}, {0xB2, 0x00034C00},
	{0xB4, 0x0004484B}, {0xB5, 0x0000112A},
	{0xB6, 0x0000053E}, {0xB7, 0x00010408},
	{0xB8, 0x00010200}, {0xB9, 0x00080001},
	{0xBA, 0x00040001}, {0xBB, 0x00000400},
	{0xBF, 0x000C0000}, {0xC2, 0x00002400},
	{0xC3, 0x00000009}, {0xC4, 0x00040C91},
	{0xC5, 0x00099999}, {0xC6, 0x000000A3},
	{0xC7, 0x0008F820}, {0xC8, 0x00076C06},
	{0xC9, 0x00000000}, {0xCA, 0x00080000},
	{0xDF, 0x00000180}, {0xEF, 0x000001A0},
	{0x51, 0x000E8333}, {0x52, 0x000FAC2C},
	{0x53, 0x00000103}, {0x56, 0x000517F0},
	{0x35, 0x00000099}, {0x35, 0x00000199},
	{0x35, 0x00000299}, {0x36, 0x00000064},
	{0x36, 0x00008064}, {0x36, 0x00010064},
	{0x36, 0x00018064}, {0x18, 0x00000C07},
	{0x5A, 0x00048000}, {0x19, 0x000739D0},
	{0x34, 0x0000ADD6}, {0x34, 0x00009DD3},
	{0x34, 0x00008CF4}, {0x34, 0x00007CF1},
	{0x34, 0x00006CEE}, {0x34, 0x00005CEB},
	{0x34, 0x00004CCE}, {0x34, 0x00003CCB},
	{0x34, 0x00002CC8}, {0x34, 0x00001C4B},
	{0x34, 0x00000C48},
	{0x00, 0x00030159}, {0x84, 0x00048000},
	{0x86, 0x0000002A}, {0x87, 0x00000025},
	{0x8E, 0x00065540}, {0x8F, 0x00088000},
	{0xEF, 0x000020A0}, {0x3B, 0x000F0F00},
	{0x3B, 0x000E0B00}, {0x3B, 0x000D0900},
	{0x3B, 0x000C0700}, {0x3B, 0x000B0600},
	{0x3B, 0x000A0400}, {0x3B, 0x00090200},
	{0x3B, 0x00080000}, {0x3B, 0x0007BF00},
	{0x3B, 0x00060B00}, {0x3B, 0x0005C900},
	{0x3B, 0x00040700}, {0x3B, 0x00030600},
	{0x3B, 0x0002D500}, {0x3B, 0x00010200},
	{0x3B, 0x0000E000}, {0xEF, 0x000000A0},
	{0xEF, 0x00000010}, {0x3B, 0x0000C0A8},
	{0x3B, 0x00010400}, {0xEF, 0x00000000},
	{0xEF, 0x00080000}, {0x30, 0x00010000},
	{0x31, 0x0000000F}, {0x32, 0x00007EFE},
	{0xEF, 0x00000000}, {0x00, 0x00010159},
	{0x18, 0x0000FC07}, {0xFE, 0x00000000},
	{0xFE, 0x00000000}, {0x1F, 0x00080003},
	{0xFE, 0x00000000}, {0xFE, 0x00000000},
	{0x1E, 0x00000001}, {0x1F, 0x00080000},
	{0x00, 0x00033D95},
	{0xff, 0xffffffff}
};

static const struct rtl8189ftv_rfregval rtl8189ftv_cut_b_radioa_init_table[] = {
	{0x00, 0x00030000}, {0x08, 0x00008400},
	{0x18, 0x00000407}, {0x19, 0x00000012},
	{0x1B, 0x00001C6C},
	{0x1E, 0x00080009}, {0x1F, 0x00000880},
	{0x2F, 0x0001A060}, {0x3F, 0x00028000},
	{0x42, 0x000060C0}, {0x57, 0x000D0000},
	{0x58, 0x000C0160}, {0x67, 0x00001552},
	{0x83, 0x00000000}, {0xB0, 0x000FF9F0},
	{0xB1, 0x00022218}, {0xB2, 0x00034C00},
	{0xB4, 0x0004484B}, {0xB5, 0x0000112A},
	{0xB6, 0x0000053E}, {0xB7, 0x00010408},
	{0xB8, 0x00010200}, {0xB9, 0x00080001},
	{0xBA, 0x00040001}, {0xBB, 0x00000400},
	{0xBF, 0x000C0000}, {0xC2, 0x00002400},
	{0xC3, 0x00000009}, {0xC4, 0x00040C91},
	{0xC5, 0x00099999}, {0xC6, 0x000000A3},
	{0xC7, 0x0008F820}, {0xC8, 0x00076C06},
	{0xC9, 0x00000000}, {0xCA, 0x00080000},
	{0xDF, 0x00000180}, {0xEF, 0x000001A0},
	{0x51, 0x000E8231}, {0x52, 0x000FAC2C},
	{0x53, 0x00000141}, {0x56, 0x000517F0},
	{0x35, 0x00000090}, {0x35, 0x00000190},
	{0x35, 0x00000290}, {0x36, 0x00001064},
	{0x36, 0x00009064}, {0x36, 0x00011064},
	{0x36, 0x00019064}, {0x18, 0x00000C07},
	{0x5A, 0x00048000}, {0x19, 0x000739D0},
	{0x34, 0x0000ADD2}, {0x34, 0x00009DD0},
	{0x34, 0x00008CF3}, {0x34, 0x00007CF0},
	{0x34, 0x00006CED}, {0x34, 0x00005CD2},
	{0x34, 0x00004CCF}, {0x34, 0x00003CCC},
	{0x34, 0x00002CC9}, {0x34, 0x00001C4C},
	{0x34, 0x00000C49},
	{0x00, 0x00030159}, {0x84, 0x00048000},
	{0x86, 0x0000002A}, {0x87, 0x00000025},
	{0x8E, 0x00065540}, {0x8F, 0x00088000},
	{0xEF, 0x000020A0}, {0x3B, 0x000F0F00},
	{0x3B, 0x000E0B00}, {0x3B, 0x000D0900},
	{0x3B, 0x000C0700}, {0x3B, 0x000B0600},
	{0x3B, 0x000A0400}, {0x3B, 0x00090200},
	{0x3B, 0x00080000}, {0x3B, 0x0007BF00},
	{0x3B, 0x00060B00}, {0x3B, 0x0005C900},
	{0x3B, 0x00040700}, {0x3B, 0x00030600},
	{0x3B, 0x0002D500}, {0x3B, 0x00010200},
	{0x3B, 0x0000E000}, {0xEF, 0x000000A0},
	{0xEF, 0x00000010}, {0x3B, 0x0000C0A8},
	{0x3B, 0x00010400}, {0xEF, 0x00000000},
	{0xEF, 0x00080000}, {0x30, 0x00010000},
	{0x31, 0x0000000F}, {0x32, 0x00007EFE},
	{0xEF, 0x00000000}, {0x00, 0x00010159},
	{0x18, 0x0000FC07}, {0xFE, 0x00000000},
	{0xFE, 0x00000000}, {0x1F, 0x00080003},
	{0xFE, 0x00000000}, {0xFE, 0x00000000},
	{0x1E, 0x00000001}, {0x1F, 0x00080000},
	{0x00, 0x00033D95},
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
	const u8 threshold = 0x16;
	bool do_notch, hw_ctrl, sw_ctrl, hw_ctrl_s1 = false, sw_ctrl_s1 = false;
	u32 val32, initial_gain, reg948;

	rtl8189ftv_phy_update32(rtl, REG_OFDM0_RX_D_SYNC_PATH, 0,
				GENMASK(28, 24));
	rtl8189ftv_phy_update32(rtl, REG_OFDM0_RX_D_SYNC_PATH, 0, BIT(9));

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

			if (do_notch) {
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
	u8 subchannel;
	u32 val32;
	int ret;

	val32 = rtl8189ftv_phy_rf_read(rtl, RF6052_REG_MODE_AG);
	val32 &= ~MODE_AG_CHANNEL_MASK;
	val32 |= channel;
	ret = rtl8189ftv_phy_rf_write(rtl, RF6052_REG_MODE_AG, val32);
	if (ret)
		return ret;

	rtl8189ftv_phy_spur_calibration(rtl, channel);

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
		if (sec_ch_above)
			channel += 2;
		else
			channel -= 2;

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

	val32 = channel;
	val32 |= ht40 ? MODE_AG_BW_40MHZ_8723B : MODE_AG_BW_20MHZ_8723B;
	ret = rtl8189ftv_phy_rf_write(rtl, RF6052_REG_MODE_AG, val32);
	if (ret)
		return ret;

	ret = rtl8189ftv_phy_rf_write(rtl, RF6052_REG_RXG_MIX_SWBW,
				      ht40 ? 0x00025 : 0x00065);
	if (ret)
		return ret;

	ret = rtl8189ftv_phy_rf_write(rtl, RF6052_REG_RX_BB2,
				      ht40 ? 0x01000 : 0x0);
	if (ret)
		return ret;

	ret = rtl8189ftv_phy_rf_write(rtl, RF6052_REG_GAIN_CCA, 0x00140);
	if (ret)
		return ret;

	ret = rtl8189ftv_phy_rf_write(rtl, RF6052_REG_RX_G2, 0x01c6c);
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
