ifeq ($(CONFIG_PLATFORM_ARM_QCOM_C6490P), y)
# CONFIG_RTKM - n/m/y for not support / standalone / built-in
CONFIG_RTKM = m
ccflags-y += -DCONFIG_LITTLE_ENDIAN
ccflags-y += -DCONFIG_IOCTL_CFG80211 -DRTW_USE_CFG80211_STA_EVENT
ccflags-y += -DCONFIG_RADIO_WORK
ccflags-y += -DCONFIG_CONCURRENT_MODE
ifeq ($(shell test $(CONFIG_RTW_ANDROID) -ge 11; echo $$?), 0)
ccflags-y += -DCONFIG_IFACE_NUMBER=3
#ccflags-y += -DCONFIG_SEL_P2P_IFACE=1
#ccflags-y += -DCONFIG_PLATFORM_ROCKCHIPS
endif

ARCH := arm
CROSS_COMPILE :=/home/liyk/disk3/c6490p/turbox-c6490p-la3.0-vendor-dev/LINUX/android/prebuilts/gcc/linux-x86/arm/arm-eabi-4.8/bin/arm-eabi-
KSRC := /home/liyk/disk3/c6490p/turbox-c6490p-la3.0-vendor-dev/LINUX/android/kernel

ifeq ($(CONFIG_PCI_HCI), y)
CONFIG_RTL8852BE ?= m
USER_MODULE_NAME := 8852be
ccflags-y += -DCONFIG_PLATFORM_OPS
_PLATFORM_FILES := platform/platform_linux_pc_pci.o
OBJS += $(_PLATFORM_FILES)
# Core Config
CONFIG_MSG_NUM = 128
ccflags-y += -DCONFIG_MSG_NUM=$(CONFIG_MSG_NUM)
ccflags-y += -DCONFIG_RXBUF_NUM_1024
ccflags-y += -DCONFIG_TX_SKB_ORPHAN
CORE_NR_XMITFRAME = 512
ccflags-y += -DCORE_NR_XMITFRAME=$(CORE_NR_XMITFRAME)
CORE_MAX_TX_RING_NUM = 512
ccflags-y += -DCORE_MAX_TX_RING_NUM=$(CORE_MAX_TX_RING_NUM)
# PHL Config
ccflags-y += -DRTW_WKARD_98D_RXTAG
CORE_MAX_PHL_RING_ENTRY_NUM = 512
ccflags-y += -DCORE_MAX_PHL_RING_ENTRY_NUM=$(CORE_MAX_PHL_RING_ENTRY_NUM)
CORE_MAX_PHL_RING_RX_PKT_NUM = 1024
ccflags-y += -DCORE_MAX_PHL_RING_RX_PKT_NUM=$(CORE_MAX_PHL_RING_RX_PKT_NUM)
endif

endif
