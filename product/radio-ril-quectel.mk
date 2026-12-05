# Include this file from the device product makefile:
#     $(call inherit-product, vendor/valentinliu0/radio-ril-quectel/product/radio-ril-quectel.mk)
#
# The SELinux directory has to be added to the board policy in BoardConfig.mk
# (product makefiles are evaluated after the board configuration):
#     BOARD_SEPOLICY_DIRS += vendor/valentinliu0/radio-ril-quectel/sepolicy

PRODUCT_SOONG_NAMESPACES += vendor/valentinliu0/radio-ril-quectel

PRODUCT_PACKAGES += \
    android.hardware.radio-service.quectel \
    radio-ril-quectel.conf \
    ImsStack

# Keep the AIDL NDK libraries on the vendor image.  The service links them
# directly, but listing them also covers a vendor image that only ships the
# binary through a product package list.
PRODUCT_PACKAGES += \
    android.hardware.radio-V5-ndk.vendor \
    android.hardware.radio.config-V5-ndk.vendor \
    android.hardware.radio.data-V5-ndk.vendor \
    android.hardware.radio.messaging-V5-ndk.vendor \
    android.hardware.radio.modem-V5-ndk.vendor \
    android.hardware.radio.network-V5-ndk.vendor \
    android.hardware.radio.sim-V5-ndk.vendor \
    android.hardware.radio.voice-V5-ndk.vendor

# Do not start the legacy rild HIDL service: this HAL is the only radio
# implementation on the device.
PRODUCT_VENDOR_PROPERTIES += \
    ro.vendor.radio.backend=quectel
