/*
 * USB 模式：TinyUSB Vendor Bulk + WinUSB（自动绑定，免装驱动、无 COM 口）
 */
#ifndef USB_VENDOR_H
#define USB_VENDOR_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

bool usb_vendor_start(void);

#ifdef __cplusplus
}
#endif

#endif /* USB_VENDOR_H */
