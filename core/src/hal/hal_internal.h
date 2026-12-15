/* Internal HAL glue: one function table per bus, assembled in hal.c. */
#ifndef VIPERA_HAL_INTERNAL_H
#define VIPERA_HAL_INTERNAL_H
#include <errno.h>
#include "vipera/hal.h"

/* Capability bits parsed from the manifest's [permissions].caps */
enum {
    VP_CAP_GPIO       = 1u << 0,
    VP_CAP_SPI        = 1u << 1,
    VP_CAP_I2C        = 1u << 2,
    VP_CAP_UART       = 1u << 3,
    VP_CAP_DISPLAY    = 1u << 4,
    VP_CAP_INPUT      = 1u << 5,
    VP_CAP_USB_GADGET = 1u << 6,
    VP_CAP_POWER      = 1u << 7,
};

unsigned hal_caps_parse(const char *csv);          /* "gpio,spi" -> bits */
const vp_hal_api_t *hal_build(unsigned caps);      /* table for a module */

/* Raw (unchecked) implementations, one set per file. */
int hal_gpio_request(unsigned line, vp_gpio_dir_t dir, vp_handle_t *out);
int hal_gpio_set(vp_handle_t h, int value);
int hal_gpio_get(vp_handle_t h);
int hal_gpio_release(vp_handle_t h);

int hal_spi_open(unsigned bus, unsigned cs, unsigned mode, uint32_t hz, vp_handle_t *out);
int hal_spi_transfer(vp_handle_t h, const uint8_t *tx, uint8_t *rx, size_t len);
int hal_spi_close(vp_handle_t h);

int hal_i2c_open(unsigned bus, vp_handle_t *out);
int hal_i2c_xfer(vp_handle_t h, uint16_t addr, const uint8_t *w, size_t wlen, uint8_t *r, size_t rlen);
int hal_i2c_close(vp_handle_t h);

int hal_uart_open(const char *dev, uint32_t baud, vp_handle_t *out);
int hal_uart_read(vp_handle_t h, uint8_t *buf, size_t len, int timeout_ms);
int hal_uart_write(vp_handle_t h, const uint8_t *buf, size_t len);
int hal_uart_close(vp_handle_t h);

int hal_display_acquire(vp_display_info_t *info);
int hal_display_blit(int x, int y, int w, int h, const void *pixels);
int hal_display_release(void);

int hal_input_wait(vp_key_t *key, int timeout_ms);

int hal_usb_gadget_enable(const char *function);
int hal_usb_hid_write(const uint8_t *report, size_t len);
int hal_usb_gadget_disable(void);

int hal_power_read(vp_power_t *out);
#endif
