ccflags-y += -I$(src)/core -I$(src)/transport/sdio -I$(src)/firmware -I$(src)/platform

obj-m := rtl8189ftv.o
rtl8189ftv-y := core/rtl8189ftv_core.o \
		transport/sdio/rtl8189ftv_sdio.o \
		firmware/rtl8189ftv_fw.o \
		platform/rtl8189ftv_pwrseq.o
