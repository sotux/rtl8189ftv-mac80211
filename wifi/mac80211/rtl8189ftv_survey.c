// SPDX-License-Identifier: GPL-2.0
#include <linux/delay.h>
#include <linux/kernel.h>
#include <linux/ktime.h>
#include <linux/module.h>
#include <linux/timekeeping.h>
#include <net/mac80211.h>

#include "rtl8189ftv.h"
#include "rtl8189ftv_sdio.h"
#include "rtl8189ftv_survey.h"

/*
 * RTL8188F/RTL8189F channel load monitor (CLM), derived from the
 * Realtek phydm driver (hal/phydm/phydm_ccx.c, GPL-2.0):
 *   0x0890 bit0      CLM trigger
 *   0x0894 bits15:0  CLM period in 4 us units
 *   0x08b4 bit16     CLM report ready
 *   0x08d0 bits15:0  busy time in 4 us units
 */
#define RTL8189FTV_REG_CCX_CTRL		0x0890
#define RTL8189FTV_REG_CCX_PERIOD	0x0894
#define RTL8189FTV_REG_CCX_REPORT	0x08b4
#define RTL8189FTV_REG_CLM_RESULT	0x08d0

#define RTL8189FTV_CCX_CLM_TRIGGER	BIT(0)
#define RTL8189FTV_CCX_CLM_READY	BIT(16)

#define RTL8189FTV_CLM_PERIOD_MS	16
#define RTL8189FTV_CLM_LEAVE_WAIT_MS	20
#define RTL8189FTV_MS_TO_4US		250

/*
 * In-band noise floor sampling from Realtek phydm_noisemonitor.c (N-series):
 * 0x080c bit25 stops the idle-time power report update; 0x08f8 reports the
 * noise floor; 0x0c50 byte0 is the current OFDM AGC gain (IGI).
 */
#define RTL8189FTV_REG_FPGA0_TX_GAIN_STAGE	0x080c
#define RTL8189FTV_REG_NOISE_FLOOR_REPORT	0x08f8
#define RTL8189FTV_REG_OFDM0_XA_AGC_CORE1	0x0c50
#define RTL8189FTV_NOISE_SAMPLES		5

static int rtl8189ftv_survey_update32(struct rtl8189ftv_dev *rtl, u32 addr,
				      u32 clear, u32 set)
{
	u32 val;
	int ret;

	ret = rtl8189ftv_sdio_read32(rtl, addr, &val);
	if (ret)
		return ret;
	val &= ~clear;
	val |= set;
	return rtl8189ftv_sdio_write32(rtl, addr, val);
}

static void rtl8189ftv_survey_measure_noise(struct rtl8189ftv_dev *rtl,
					    u8 channel)
{
	struct rtl8189ftv_survey_entry *entry;
	u32 val;
	s32 noise_sum = 0;
	u8 igi;
	int i, ret;

	if (channel == 0 || channel >= RTL8189FTV_SURVEY_CHANNELS)
		return;

	for (i = 0; i < RTL8189FTV_NOISE_SAMPLES; i++) {
		ret = rtl8189ftv_survey_update32(rtl,
						 RTL8189FTV_REG_FPGA0_TX_GAIN_STAGE,
						 BIT(25), BIT(25));
		if (ret)
			return;
		ret = rtl8189ftv_sdio_read32(rtl,
					     RTL8189FTV_REG_NOISE_FLOOR_REPORT,
					     &val);
		if (ret) {
			rtl8189ftv_survey_update32(rtl,
						   RTL8189FTV_REG_FPGA0_TX_GAIN_STAGE,
						   BIT(25), 0);
			return;
		}
		ret = rtl8189ftv_survey_update32(rtl,
						 RTL8189FTV_REG_FPGA0_TX_GAIN_STAGE,
						 BIT(25), 0);
		if (ret)
			return;
		noise_sum += (s8)(val & 0xff) / 2;
		udelay(5);
	}

	ret = rtl8189ftv_sdio_read32(rtl,
				     RTL8189FTV_REG_OFDM0_XA_AGC_CORE1, &val);
	if (ret)
		return;

	igi = val & 0xff;
	igi &= ~BIT(7);
	entry = &rtl->survey[channel];
	entry->noise = (s8)(-110 + igi + noise_sum / RTL8189FTV_NOISE_SAMPLES);
	entry->noise_valid = true;
}

static void rtl8189ftv_survey_account(struct rtl8189ftv_dev *rtl)
{
	u64 now = ktime_get_boottime_ns();
	u8 ch = rtl->survey_channel;

	if (ch && ch < RTL8189FTV_SURVEY_CHANNELS)
		rtl->survey[ch].time_ns += now - rtl->survey_channel_start_ns;
	rtl->survey_channel_start_ns = now;
}

static void rtl8189ftv_survey_finish_clm(struct rtl8189ftv_dev *rtl,
					 u32 wait_ms)
{
	u32 val, result;
	u64 deadline = 0;
	bool ready = false;
	int ret;

	if (!rtl->survey_clm_active)
		return;

	if (wait_ms) {
		deadline = ktime_get_boottime_ns() +
			   (u64)wait_ms * NSEC_PER_MSEC;
		do {
			ret = rtl8189ftv_sdio_read32(rtl,
						     RTL8189FTV_REG_CCX_REPORT,
						     &val);
			if (!ret && (val & RTL8189FTV_CCX_CLM_READY)) {
				ready = true;
				break;
			}
			if (ktime_get_boottime_ns() >= deadline)
				break;
			usleep_range(1000, 1500);
		} while (true);
	}

	ret = rtl8189ftv_survey_update32(rtl, RTL8189FTV_REG_CCX_CTRL,
					 RTL8189FTV_CCX_CLM_TRIGGER, 0);
	if (!ret && !ready) {
		ret = rtl8189ftv_sdio_read32(rtl, RTL8189FTV_REG_CCX_REPORT,
					     &val);
		ready = !ret && (val & RTL8189FTV_CCX_CLM_READY);
	}

	rtl->survey_clm_active = false;

	if (rtl8189ftv_debug & RTL8189FTV_DEBUG_SURVEY) {
		u32 ctrl = 0, rpt = 0;

		rtl8189ftv_sdio_read32(rtl, RTL8189FTV_REG_CCX_CTRL, &ctrl);
		rtl8189ftv_sdio_read32(rtl, RTL8189FTV_REG_CCX_REPORT, &rpt);
		dev_info(rtl->dev,
			 "survey clm finish ch=%u ready=%d ctrl=0x%08x report=0x%08x\n",
			 rtl->survey_clm_channel, ready, ctrl, rpt);
	}

	if (!ready)
		return;

	ret = rtl8189ftv_sdio_read32(rtl, RTL8189FTV_REG_CLM_RESULT, &val);
	if (ret)
		return;

	result = val & GENMASK(15, 0);
	if (result > rtl->survey_clm_period)
		result = rtl->survey_clm_period;
	if (!rtl->survey_clm_period)
		return;

	if (rtl->survey_clm_channel < RTL8189FTV_SURVEY_CHANNELS) {
		struct rtl8189ftv_survey_entry *entry =
			&rtl->survey[rtl->survey_clm_channel];

		entry->busy_ns += (u64)result * 4000ULL;
		entry->busy_valid = true;
		if (rtl8189ftv_debug & RTL8189FTV_DEBUG_SURVEY) {
			u8 busy_pct = min_t(u8, DIV_ROUND_CLOSEST(result * 100,
							 rtl->survey_clm_period),
					    100);

			dev_info(rtl->dev,
				 "survey clm result ch=%u result=%u/%u busy=%u%%\n",
				 rtl->survey_clm_channel, result,
				 rtl->survey_clm_period, busy_pct);
		}
	}
}

static void rtl8189ftv_survey_start_clm(struct rtl8189ftv_dev *rtl,
					u8 channel)
{
	u32 period = RTL8189FTV_CLM_PERIOD_MS * RTL8189FTV_MS_TO_4US;
	int ret;

	if (!rtl->survey_enabled || !channel ||
	    channel >= RTL8189FTV_SURVEY_CHANNELS)
		return;

	/* Restart the CCX block (NHM/CLM/FAHM) as phydm does on init. */
	ret = rtl8189ftv_survey_update32(rtl, RTL8189FTV_REG_CCX_CTRL,
					 GENMASK(2, 0), 0);
	if (ret)
		return;
	ret = rtl8189ftv_survey_update32(rtl, RTL8189FTV_REG_CCX_CTRL,
					 BIT(8), 0);
	if (ret)
		return;
	ret = rtl8189ftv_survey_update32(rtl, RTL8189FTV_REG_CCX_CTRL,
					 BIT(8), BIT(8));
	if (ret)
		return;
	ret = rtl8189ftv_survey_update32(rtl, RTL8189FTV_REG_CCX_PERIOD,
					 GENMASK(15, 0), period);
	if (ret)
		return;
	ret = rtl8189ftv_survey_update32(rtl, RTL8189FTV_REG_CCX_CTRL,
					 RTL8189FTV_CCX_CLM_TRIGGER, 0);
	if (ret)
		return;
	ret = rtl8189ftv_survey_update32(rtl, RTL8189FTV_REG_CCX_CTRL,
					 RTL8189FTV_CCX_CLM_TRIGGER,
					 RTL8189FTV_CCX_CLM_TRIGGER);
	if (ret)
		return;

	rtl->survey_clm_channel = channel;
	rtl->survey_clm_period = period;
	rtl->survey_clm_active = true;

	if (rtl8189ftv_debug & RTL8189FTV_DEBUG_SURVEY) {
		u32 ctrl = 0, per = 0, rpt = 0;

		rtl8189ftv_sdio_read32(rtl, RTL8189FTV_REG_CCX_CTRL, &ctrl);
		rtl8189ftv_sdio_read32(rtl, RTL8189FTV_REG_CCX_PERIOD, &per);
		rtl8189ftv_sdio_read32(rtl, RTL8189FTV_REG_CCX_REPORT, &rpt);
		dev_info(rtl->dev,
			 "survey clm start ch=%u ctrl=0x%08x period=0x%08x report=0x%08x\n",
			 channel, ctrl, per, rpt);
	}
}

void rtl8189ftv_survey_init(struct rtl8189ftv_dev *rtl)
{
	memset(rtl->survey, 0, sizeof(rtl->survey));
	rtl->survey_channel = 0;
	rtl->survey_channel_start_ns = 0;
	rtl->survey_clm_channel = 0;
	rtl->survey_clm_period = 0;
	rtl->survey_clm_active = false;
	rtl->survey_enabled = false;
}

void rtl8189ftv_survey_enable(struct rtl8189ftv_dev *rtl)
{
	rtl->survey_enabled = true;
	rtl->survey_channel = 0;
	rtl->survey_channel_start_ns = ktime_get_boottime_ns();
}

void rtl8189ftv_survey_disable(struct rtl8189ftv_dev *rtl)
{
	if (!rtl->survey_enabled)
		return;

	rtl8189ftv_survey_channel_leave(rtl);
	rtl->survey_enabled = false;
}

void rtl8189ftv_survey_channel_leave(struct rtl8189ftv_dev *rtl)
{
	if (!rtl->survey_enabled)
		return;

	rtl8189ftv_survey_account(rtl);
	rtl8189ftv_survey_finish_clm(rtl, RTL8189FTV_CLM_LEAVE_WAIT_MS);
	if (rtl->survey_channel)
		rtl8189ftv_survey_measure_noise(rtl, rtl->survey_channel);
	rtl->survey_channel = 0;
}

void rtl8189ftv_survey_channel_enter(struct rtl8189ftv_dev *rtl, u8 channel)
{
	if (!rtl->survey_enabled || !channel ||
	    channel >= RTL8189FTV_SURVEY_CHANNELS)
		return;

	rtl->survey_channel = channel;
	rtl->survey_clm_channel = 0;
	rtl->survey_clm_active = false;
	rtl->survey_channel_start_ns = ktime_get_boottime_ns();
	rtl8189ftv_survey_start_clm(rtl, channel);
}

int rtl8189ftv_survey_get(struct ieee80211_hw *hw, int idx,
			  struct survey_info *survey)
{
	struct rtl8189ftv_dev *rtl = hw->priv;
	struct ieee80211_supported_band *band;
	struct ieee80211_channel *chan;
	struct rtl8189ftv_survey_entry *entry;
	u8 ch;

	if (idx < 0)
		return -EINVAL;

	band = hw->wiphy->bands[NL80211_BAND_2GHZ];
	if (!band || idx >= band->n_channels)
		return -ENOENT;

	if (!READ_ONCE(rtl->survey_enabled))
		return -EIO;

	if (idx == 0) {
		rtl8189ftv_survey_account(rtl);
		if (rtl->survey_channel) {
			rtl8189ftv_survey_finish_clm(rtl, 0);
			if (!rtl->survey_clm_active)
				rtl8189ftv_survey_start_clm(rtl,
							   rtl->survey_channel);
			rtl8189ftv_survey_measure_noise(rtl,
							rtl->survey_channel);
		}
	}

	chan = &band->channels[idx];
	ch = chan->hw_value;
	memset(survey, 0, sizeof(*survey));
	survey->channel = chan;

	if (ch < RTL8189FTV_SURVEY_CHANNELS) {
		entry = &rtl->survey[ch];
		survey->filled = SURVEY_INFO_TIME;
		survey->time = div_u64(entry->time_ns, NSEC_PER_MSEC);
		if (entry->busy_valid) {
			survey->filled |= SURVEY_INFO_TIME_BUSY;
			survey->time_busy = div_u64(entry->busy_ns,
						   NSEC_PER_MSEC);
			if (survey->time_busy > survey->time)
				survey->time_busy = survey->time;
		}
		if (entry->noise_valid) {
			survey->filled |= SURVEY_INFO_NOISE_DBM;
			survey->noise = entry->noise;
		}
	}

	if (ch == rtl->current_channel &&
	    !(hw->conf.flags & IEEE80211_CONF_OFFCHANNEL))
		survey->filled |= SURVEY_INFO_IN_USE;

	return 0;
}
