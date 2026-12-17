#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Platform-supplied USB devices.
 *
 * libuuu normally finds boards with libusb_get_device_list() and opens them with
 * libusb_open(). That is impossible for an Android app: /dev/bus/usb is closed
 * to apps, and the only way in is android.hardware.usb.UsbManager, which hands
 * out a file descriptor after the user grants permission.
 *
 * The app therefore opens the device itself and registers the descriptor here.
 * libuuu wraps it with libusb_wrap_sys_device() and keeps using its normal
 * usbfs transport, and the device takes part in enumeration, filtering by
 * serial number and the "wait for the next device" logic exactly like a locally
 * discovered one.
 *
 * Register every attach and remove it on detach: a board re-enumerates between
 * flashing phases (SDP -> fastboot), which is a new fd and a new permission.
 *
 * Return values: 0 on success, negative libusb error code on failure.
 */
int uuu_platform_add_device(const char *path,
                            const char *serial,
                            uint16_t vid,
                            uint16_t pid,
                            uint16_t bcd,
                            int fd);

/* Drops the device with this path (closing libuuu's handle, not the fd). */
int uuu_platform_remove_device(const char *path);

/* Drops every registered platform device. */
int uuu_platform_clear_devices(void);

/* Number of currently registered platform devices (0 = desktop mode). */
int uuu_platform_device_count(void);

#ifdef __cplusplus
}
#endif
