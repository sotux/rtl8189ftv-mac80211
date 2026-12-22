ccflags-y += -I$(src)/core -I$(src)/transport/sdio -I$(src)/firmware -I$(src)/platform -I$(src)/wifi/mac80211

obj-m := rtl8189ftv.o
rtl8189ftv-y := core/rtl8189ftv_core.o \
		transport/sdio/rtl8189ftv_sdio.o \
		firmware/rtl8189ftv_fw.o \
		platform/rtl8189ftv_pwrseq.o \
		platform/rtl8189ftv_efuse.o \
		platform/rtl8189ftv_mac.o \
		platform/rtl8189ftv_phy.o \
		wifi/mac80211/rtl8189ftv_ops.o \
		wifi/mac80211/rtl8189ftv_rx.o \
		wifi/mac80211/rtl8189ftv_tx.o \
		wifi/mac80211/rtl8189ftv_crypto.o \
		wifi/mac80211/rtl8189ftv_survey.o
