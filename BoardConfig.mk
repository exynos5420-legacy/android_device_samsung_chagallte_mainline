#
# SPDX-FileCopyrightText: The LineageOS Project
# SPDX-License-Identifier: Apache-2.0
#
# Samsung Galaxy Tab S 10.5 LTE (SM-T805, chagalllte), mainline kernel.
# Bring-up skeleton cloned from v1awifi_mainline (same Exynos5420). The
# partition layout below is the v1awifi lk2nd-style GPT and must be
# checked against the T805 PIT before flashing.
#

DEVICE_PATH := device/samsung/chagalllte_mainline
TARGET_INITIAL_BRINGUP := true

# Inherit from mainline/exynos542x-common
include device/mainline/exynos542x-common/BoardConfigMainlineExynos542xCommon.mk

# A/B
AB_OTA_UPDATER := false

# Bootloader: stock sboot loads a plain boot image for now (no chagall lk2nd yet)
TARGET_BOOTLOADER_BOARD_NAME := chagalllte
TARGET_NO_RADIOIMAGE := true

# Boot parameters
BOARD_KERNEL_CMDLINE := \
    $(MAINLINE_COMMON_ANDROIDBOOT_PARAMS) \
    $(MAINLINE_COMMON_KERNEL_PARAMS) \
    $(MAINLINE_EXYNOS_KERNEL_PARAMS) \
    androidboot.hardware=chagalllte \
    androidboot.super_partition=SYSTEM \
    androidboot.verifiedbootstate=orange

# Display: 2560x1600, 10.5"
TARGET_SCREEN_DENSITY := 320

# Filesystem
TARGET_USERIMAGES_USE_EXT4 := true
TARGET_USERIMAGES_USE_F2FS := true
BOARD_FLASH_BLOCK_SIZE := 4096

# Kernel
TARGET_KERNEL_SOURCE := kernel/mainline/exynos5-mainline
BOARD_KERNEL_APPEND_DTBS := samsung/exynos5420-chagall-lte.dtb
TARGET_KERNEL_CONFIG_EXT += \
    $(DEVICE_PATH)/kconfigs/chagalllte.config

# Kernel modules: storage, display, touch, keys and USB are built in, so
# nothing has to load early.  The rest loads late from modules.load.normal;
# firmware-requesting drivers are blocklisted for ueventd.
BOARD_VENDOR_KERNEL_MODULES_LOAD := \
    $(strip $(shell cat $(DEVICE_PATH)/modprobe/modules.load.basic))
BOARD_RECOVERY_RAMDISK_KERNEL_MODULES_LOAD := \
    $(BOARD_VENDOR_KERNEL_MODULES_LOAD)
RECOVERY_KERNEL_MODULES := \
    $(strip $(shell cat $(DEVICE_PATH)/modprobe/modules.include_dep.basic)) \
    $(BOARD_RECOVERY_RAMDISK_KERNEL_MODULES_LOAD)
BOARD_VENDOR_KERNEL_MODULES_BLOCKLIST_FILE := $(DEVICE_PATH)/modprobe/modules.blocklist
TARGET_AUTO_COLLECT_KERNEL_MODULE_DEPS := true

# OTA
TARGET_OTA_ASSERT_DEVICE := chagalllte,SM-T805,chagalllte_mainline

# Partitions: custom GPT (the PIT is RSA-signed and stays stock; sboot
# only uses PARAM and BOOT, whose starts are unchanged)
#   boot      = BOOT (64 MiB): plain boot image
#   recovery  = RECOVERY (64 MiB)
#   misc      = MISC (4 MiB), metadata = METADATA (16 MiB)
#   super     = SYSTEM (6 GiB), single block device
#   userdata  = USERDATA (rest)
BOARD_BOOTIMAGE_PARTITION_SIZE := 67108864
BOARD_RECOVERYIMAGE_PARTITION_SIZE := 67108864

BOARD_SUPER_PARTITION_METADATA_DEVICE := SYSTEM
BOARD_SUPER_PARTITION_BLOCK_DEVICES := SYSTEM
BOARD_SUPER_PARTITION_SYSTEM_DEVICE_SIZE := 6442450944
BOARD_SUPER_PARTITION_SIZE := 6442450944
BOARD_SUPER_PARTITION_GROUPS := chagalllte_dynamic_partitions
BOARD_CHAGALLLTE_DYNAMIC_PARTITIONS_SIZE := 6438256640
BOARD_CHAGALLLTE_DYNAMIC_PARTITIONS_PARTITION_LIST := system vendor product system_ext

BOARD_USES_METADATA_PARTITION := true

# /efs: IMEI, modem NV data, MobiCore auth token (stock EFS partition, never formatted)
BOARD_ROOT_EXTRA_FOLDERS += efs

BOARD_SYSTEMIMAGE_FILE_SYSTEM_TYPE := ext4
BOARD_VENDORIMAGE_FILE_SYSTEM_TYPE := ext4
BOARD_PRODUCTIMAGE_FILE_SYSTEM_TYPE := ext4
BOARD_SYSTEM_EXTIMAGE_FILE_SYSTEM_TYPE := ext4
TARGET_COPY_OUT_VENDOR := vendor
TARGET_COPY_OUT_PRODUCT := product
TARGET_COPY_OUT_SYSTEM_EXT := system_ext

# Recovery
TARGET_RECOVERY_FSTAB := $(DEVICE_PATH)/fstab/fstab.chagalllte

# VINTF
DEVICE_MANIFEST_FILE := \
    $(DEVICE_PATH)/vintf/manifest.xml

# SELinux
BOARD_VENDOR_SEPOLICY_DIRS += $(DEVICE_PATH)/sepolicy/vendor

# Properties
TARGET_SYSTEM_PROP += $(DEVICE_PATH)/system.prop
TARGET_VENDOR_PROP += $(DEVICE_PATH)/vendor.prop
TARGET_PRODUCT_PROP += $(DEVICE_PATH)/product.prop
