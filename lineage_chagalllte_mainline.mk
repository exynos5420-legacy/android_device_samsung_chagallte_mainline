#
# SPDX-FileCopyrightText: The LineageOS Project
# SPDX-License-Identifier: Apache-2.0
#

# Galaxy Tab S 10.5 LTE (Exynos5420, 3 GiB RAM, 32-bit userspace).
# LTE (Intel XMM7160 over HSIC): open Samsung IPC radio HAL, telephony product
$(call inherit-product, $(SRC_TARGET_DIR)/product/full_base_telephony.mk)
$(call inherit-product, vendor/lineage/config/common_full_tablet.mk)

# Inherit from device
$(call inherit-product, device/samsung/chagalllte_mainline/device.mk)

PRODUCT_NAME := lineage_chagalllte_mainline
PRODUCT_DEVICE := chagalllte_mainline
PRODUCT_BRAND := samsung
PRODUCT_MANUFACTURER := samsung
PRODUCT_MODEL := SM-T805
PRODUCT_CHARACTERISTICS := tablet
