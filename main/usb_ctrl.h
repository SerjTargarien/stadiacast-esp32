/* USB control channel for host tools (e.g. a Decky Loader plugin): vendor
 * requests on the default control endpoint. Protocol layout: usb_ctrl.c. */
#ifndef USB_CTRL_H
#define USB_CTRL_H

#include <stdbool.h>
#include <stdint.h>
#include "tusb.h"

#define USB_CTRL_REQ_FIRST 0xA0
#define USB_CTRL_REQ_LAST  0xA3

/* Call before USB is started. */
void usb_ctrl_init(void);

/* Vendor request with bRequest USB_CTRL_REQ_FIRST..LAST, any stage. Runs in the
 * TinyUSB task: never blocks. Returns false to STALL. */
bool usb_ctrl_xfer_cb(uint8_t rhport, uint8_t stage, tusb_control_request_t const *request);

#endif /* USB_CTRL_H */
