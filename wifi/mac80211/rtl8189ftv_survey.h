/* SPDX-License-Identifier: GPL-2.0 */
#ifndef _RTL8189FTV_SURVEY_H
#define _RTL8189FTV_SURVEY_H

#include <net/mac80211.h>

struct rtl8189ftv_dev;

void rtl8189ftv_survey_init(struct rtl8189ftv_dev *rtl);
void rtl8189ftv_survey_enable(struct rtl8189ftv_dev *rtl);
void rtl8189ftv_survey_disable(struct rtl8189ftv_dev *rtl);
void rtl8189ftv_survey_channel_leave(struct rtl8189ftv_dev *rtl);
void rtl8189ftv_survey_channel_enter(struct rtl8189ftv_dev *rtl, u8 channel);
int rtl8189ftv_survey_get(struct ieee80211_hw *hw, int idx,
			  struct survey_info *survey);

#endif /* _RTL8189FTV_SURVEY_H */
