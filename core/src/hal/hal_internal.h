/* Internal HAL glue: one function table per bus, assembled in hal.c. */
#ifndef FLIPPA_HAL_INTERNAL_H
#define FLIPPA_HAL_INTERNAL_H
#include <errno.h>
#include "flippa/hal.h"

/* Capability bits parsed from the manifest's [permissions].caps */
enum {
    FZ_CAP_GPIO       = 1u << 0,
    FZ_CAP_SPI        = 1u << 1,
    FZ_CAP_I2C        = 1u << 2,
    FZ_CAP_UART       = 1u << 3,
    FZ_CAP_DISPLAY    = 1u << 4,
    FZ_CAP_INPUT      = 1u << 5,
    FZ_CAP_USB_GADGET = 1u << 6,
    FZ_CAP_POWER      = 1u << 7,
};

unsigned hal_caps_parse(const char *csv);          /* "gpio,spi" -> bits */
const fz_hal_api_t *hal_build(unsigned caps);      /* table for a module */

/* Raw (unchecked) implementations, one set per file. */
int hal_gpio_request(unsigned line, fz_gpio_dir_t dir, fz_handle_t *out);
int hal_gpio_set(fz_handle_t h, int value);
int hal_gpio_get(fz_handle_t h);
int hal_gpio_release(fz_handle_t h);

int hal_spi_open(unsigned bus, unsigned cs, unsigned mode, uint32_t hz, fz_handle_t *out);
int hal_spi_transfer(fz_handle_t h, const uint8_t *tx, uint8_t *rx, size_t len);
int hal_spi_close(fz_handle_t h);

int hal_i2c_open(unsigned bus, fz_handle_t *out);
int hal_i2c_xfer(fz_handle_t h, uint16_t addr, const uint8_t *w, size_t wlen, uint8_t *r, size_t rlen);
int hal_i2c_close(fz_handle_t h);

int hal_uart_open(const char *dev, uint32_t baud, fz_handle_t *out);
int hal_uart_read(fz_handle_t h, uint8_t *buf, size_t len, int timeout_ms);
int hal_uart_write(fz_handle_t h, const uint8_t *buf, size_t len);
int hal_uart_close(fz_handle_t h);

int hal_display_acquire(fz_display_info_t *info);
int hal_display_blit(int x, int y, int w, int h, const void *pixels);
int hal_display_release(void);

int hal_input_wait(fz_key_t *key, int timeout_ms);

int hal_usb_gadget_enable(const char *function);
int hal_usb_hid_write(const uint8_t *report, size_t len);
int hal_usb_gadget_disable(void);

int hal_power_read(fz_power_t *out);
#endif
