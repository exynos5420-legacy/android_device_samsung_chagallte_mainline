#
# SPDX-FileCopyrightText: The LineageOS Project
# SPDX-License-Identifier: Apache-2.0
#

DEVICE_PATH := device/samsung/chagalllte_mainline
PRODUCT_USE_DYNAMIC_PARTITIONS := true

# Bring-up
TARGET_SUPPORTS_SUSPEND := false

# Media: hardware codecs (s5p-mfc v7) through the V4L2 Codec2 HAL
TARGET_MEDIA_C2_HAL := v4l2_codec2
TARGET_V4L2_CODEC2_USE_EXAMPLE_CONFIGURATION := false

# Audio HAL: mainline AIDL (ALSA UCM); profiles installed below
TARGET_AUDIO_HAL := mainline
TARGET_AUDIO_MAINLINE_UCM_PROFILES := none

# Inherit from mainline/exynos542x-common
$(call inherit-product, device/mainline/exynos542x-common/mainline_exynos542x-common.mk)

# AAPT / display: 2560x1600, 10.5" tablet
PRODUCT_CHARACTERISTICS := tablet
PRODUCT_AAPT_CONFIG := normal large xlarge
PRODUCT_AAPT_PREF_CONFIG := xhdpi
TARGET_SCREEN_HEIGHT := 1600
TARGET_SCREEN_WIDTH := 2560

# Dalvik heap (3 GiB RAM)
$(call inherit-product, frameworks/native/build/tablet-10in-xhdpi-2048-dalvik-heap.mk)

# Fstab: first stage mount from the boot ramdisk (boot header v1)
PRODUCT_COPY_FILES += \
    $(DEVICE_PATH)/fstab/fstab.chagalllte:$(TARGET_COPY_OUT_VENDOR)/etc/fstab.chagalllte \
    $(DEVICE_PATH)/fstab/fstab.chagalllte:$(TARGET_COPY_OUT_RAMDISK)/fstab.chagalllte \
    $(DEVICE_PATH)/init/init.chagalllte.rc:$(TARGET_COPY_OUT_VENDOR)/etc/init/hw/init.chagalllte.rc \
    $(DEVICE_PATH)/init/ueventd.chagalllte.rc:$(TARGET_COPY_OUT_VENDOR)/etc/ueventd.chagalllte.rc

# Hardware keys: home, volume (gpio-keys)
DEVICE_PACKAGE_OVERLAYS += \
    $(DEVICE_PATH)/overlays/overlay

PRODUCT_COPY_FILES += \
    $(DEVICE_PATH)/keylayout/gpio-keys.kl:$(TARGET_COPY_OUT_VENDOR)/usr/keylayout/gpio-keys.kl \
    $(DEVICE_PATH)/modprobe/modules.options:$(TARGET_COPY_OUT_VENDOR)/lib/modules/modules.options

# MFC v7 firmware (linux-firmware). Without it s5p-mfc probe sits in the
# 60 s sysfs firmware fallback and blocks init (modules.load.normal).
PRODUCT_COPY_FILES += \
    $(DEVICE_PATH)/firmware/s5p-mfc-v7.fw:$(TARGET_COPY_OUT_VENDOR)/firmware/s5p-mfc-v7.fw

# Wi-Fi: upstream Cypress BCM4354 firmware + CLM (linux-firmware); board NVRAM
# (Chagall-LTE Rev0.4) and BT patch RAM (bcm4350_V0301.0591.hcd) from T805 stock
PRODUCT_PACKAGES += \
    linux_firmware_cypress-bcm4354
PRODUCT_COPY_FILES += \
    $(DEVICE_PATH)/firmware/brcm/brcmfmac4354-sdio.txt:$(TARGET_COPY_OUT_VENDOR)/firmware/brcm/brcmfmac4354-sdio.txt \
    $(DEVICE_PATH)/firmware/brcm/BCM4354.hcd:$(TARGET_COPY_OUT_VENDOR)/firmware/brcm/BCM4354.hcd \
    $(DEVICE_PATH)/firmware/brcm/BCM4354.hcd:$(TARGET_COPY_OUT_VENDOR)/firmware/brcm/BCM4354A2.hcd

# Codec2: MFC v7 codec list (AVC/VP8 up to 1080p)
PRODUCT_COPY_FILES += \
    $(DEVICE_PATH)/media/media_codecs_chagalllte.xml:$(TARGET_COPY_OUT_VENDOR)/etc/media_codecs_chagalllte.xml

# Permissions: tablet feature set (app widgets, touchscreen, ...)
PRODUCT_COPY_FILES += \
    frameworks/native/data/etc/tablet_core_hardware.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/tablet_core_hardware.xml

# APEX: ship uncompressed (no capex decompression to /data on first boot)
PRODUCT_COMPRESSED_APEX := false

# Kernel modules
PRODUCT_PACKAGES += \
    modules.load.normal

# Soong namespaces
PRODUCT_SOONG_NAMESPACES += \
    $(DEVICE_PATH) \
    kernel/mainline/configs

# Filesystem: fsck /metadata (HIDDEN) in first stage; without it the
# partition is never checked and unclean resets leave it corrupted
PRODUCT_PACKAGES += \
    e2fsck_ramdisk

# Recovery: mke2fs reads /system/etc/mke2fs.conf; without it it falls back to
# built-in defaults with orphan_file (see fstab notes)
PRODUCT_COPY_FILES += \
    system/extras/ext4_utils/mke2fs.conf:$(TARGET_COPY_OUT_RECOVERY)/root/system/etc/mke2fs.conf

# Freeform windows (multi-window on a 10.5" tablet)
PRODUCT_COPY_FILES += \
    frameworks/native/data/etc/android.software.freeform_window_management.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.software.freeform_window_management.xml

# Telephony: GSM/UMTS/LTE voice, SMS, data (XMM7160, Samsung IPC 4.1)
PRODUCT_COPY_FILES += \
    frameworks/native/data/etc/android.hardware.telephony.gsm.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.telephony.gsm.xml

PRODUCT_PACKAGES += \
    android.hardware.radio-service.samsung-ipc

# Fingerprint: VFS61xx swipe sensor via MobiCore (t-base) trustlets
PRODUCT_PACKAGES += \
    android.hardware.biometrics.fingerprint-service.chagall \
    libMcClient \
    libMcRegistry \
    mcDriverDaemon

PRODUCT_COPY_FILES += \
    frameworks/native/data/etc/android.hardware.fingerprint.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.fingerprint.xml

# MobiCore TEE images (stock trustlets: allowed prebuilt firmware)
PRODUCT_COPY_FILES += \
    $(call find-copy-subdir-files,*,$(DEVICE_PATH)/firmware/mcRegistry,$(TARGET_COPY_OUT_VENDOR)/app/mcRegistry)

# Voice calls: codec paths applied by the radio HAL; the audio HAL exposes
# the telephony devices and publishes the call route
PRODUCT_COPY_FILES += \
    $(DEVICE_PATH)/audio/voice_paths.conf:$(TARGET_COPY_OUT_VENDOR)/etc/voice_paths.conf

# Audio: mainline AIDL HAL (ALSA UCM), WM5102 card CHAGALL-WM5102
PRODUCT_PACKAGES += \
    alsa-ucm-conf-files-codecs_wm5102
PRODUCT_COPY_FILES += \
    $(DEVICE_PATH)/audio/ucm2/conf.d/CHAGALL-WM5102/CHAGALL-WM5102.conf:$(TARGET_COPY_OUT_VENDOR)/etc/alsa/ucm2/conf.d/CHAGALL-WM5102/CHAGALL-WM5102.conf \
    $(DEVICE_PATH)/audio/ucm2/Samsung/chagall-wm5102/HiFi.conf:$(TARGET_COPY_OUT_VENDOR)/etc/alsa/ucm2/Samsung/chagall-wm5102/HiFi.conf
