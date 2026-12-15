/* USB OTG gadget HAL - STUB.
 * Pi 4 USB-C port supports device (OTG/peripheral) mode with dtoverlay=dwc2.
 * Implement with configfs: /sys/kernel/config/usb_gadget/<g>/functions/...
 * then write the UDC name to UDC. Remember: the USB-C port is also the power
 * input, so in gadget mode the Pi is powered by the host or via GPIO 5V. */
#include "hal_internal.h"
int hal_usb_gadget_enable(const char *function) { (void)function; return -ENOSYS; }
int hal_usb_hid_write(const uint8_t *report, size_t len) { (void)report; (void)len; return -ENOSYS; }
int hal_usb_gadget_disable(void) { return -ENOSYS; }
