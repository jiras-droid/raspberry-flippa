/*
 * vipera/hal.h - Hardware Abstraction Layer interface (ABI v1.0).
 *
 * The HAL is a table of function pointers handed to every module through
 * vp_host_api_t.hal. In the scaffold every function is a stub that returns
 * VP_ERR_NOSYS (-ENOSYS). When you implement a bus, replace the stub in
 * core/src/hal/<bus>.c; module code does not change.
 *
 * Ownership: a module may only use a bus or GPIO line that its manifest
 * lists in [hardware].buses / [hardware].gpio AND whose capability appears
 * in [permissions].caps. The core refuses to start two modules that claim
 * the same bus. Handles are released automatically when the module process
 * exits, but modules should still close them in module_cleanup().
 *
 * All functions return 0 / a non-negative value on success and a negative
 * errno on failure.
 */
#ifndef VIPERA_HAL_H
#define VIPERA_HAL_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef int vp_handle_t;   /* opaque, >= 0 when valid */

typedef enum { VP_GPIO_IN = 0, VP_GPIO_OUT = 1 } vp_gpio_dir_t;

typedef struct {
    int32_t  battery_mv;     /* -1 if unknown */
    int32_t  battery_pct;    /* -1 if unknown */
    int32_t  charging;       /* 0/1, -1 if unknown */
    int32_t  cpu_temp_mc;    /* milli-Celsius, -1 if unknown */
    int32_t  undervoltage;   /* 1 if the Pi reports under-voltage now */
} vp_power_t;

typedef struct {
    int32_t width, height;   /* pixels */
    int32_t bpp;             /* bits per pixel, e.g. 16 for RGB565 */
} vp_display_info_t;

typedef enum {
    VP_KEY_NONE = 0, VP_KEY_UP, VP_KEY_DOWN, VP_KEY_LEFT, VP_KEY_RIGHT,
    VP_KEY_OK, VP_KEY_BACK, VP_KEY_AUX1, VP_KEY_AUX2, VP_KEY_AUX3,
} vp_key_t;

typedef struct vp_hal_api {
    uint32_t struct_size;

    /* GPIO (libgpiod v2 character device, /dev/gpiochip0 on Pi 4) */
    int (*gpio_request)(unsigned line, vp_gpio_dir_t dir, vp_handle_t *out);
    int (*gpio_set)(vp_handle_t h, int value);
    int (*gpio_get)(vp_handle_t h);
    int (*gpio_release)(vp_handle_t h);

    /* SPI (spidev: /dev/spidev<bus>.<cs>) */
    int (*spi_open)(unsigned bus, unsigned cs, unsigned mode, uint32_t hz, vp_handle_t *out);
    int (*spi_transfer)(vp_handle_t h, const uint8_t *tx, uint8_t *rx, size_t len);
    int (*spi_close)(vp_handle_t h);

    /* I2C (/dev/i2c-<bus>) */
    int (*i2c_open)(unsigned bus, vp_handle_t *out);
    int (*i2c_xfer)(vp_handle_t h, uint16_t addr,
                    const uint8_t *w, size_t wlen, uint8_t *r, size_t rlen);
    int (*i2c_close)(vp_handle_t h);

    /* UART (/dev/serial0, /dev/ttyAMA*, /dev/ttyUSB*) */
    int (*uart_open)(const char *dev, uint32_t baud, vp_handle_t *out);
    int (*uart_read)(vp_handle_t h, uint8_t *buf, size_t len, int timeout_ms);
    int (*uart_write)(vp_handle_t h, const uint8_t *buf, size_t len);
    int (*uart_close)(vp_handle_t h);

    /* Display (module-owned drawing; the core UI is paused while a module
     * holds the display) */
    int (*display_acquire)(vp_display_info_t *info);
    int (*display_blit)(int x, int y, int w, int h, const void *pixels);
    int (*display_release)(void);

    /* Input: buttons / joystick. Blocks up to timeout_ms. */
    int (*input_wait)(vp_key_t *key, int timeout_ms);

    /* USB OTG gadget (configfs, dwc2). function: "hid", "acm", "ecm"... */
    int (*usb_gadget_enable)(const char *function);
    int (*usb_hid_write)(const uint8_t *report, size_t len);
    int (*usb_gadget_disable)(void);

    /* Power / battery / thermal telemetry */
    int (*power_read)(vp_power_t *out);

    /* --- append new fields below this line, bump VP_ABI_MINOR --- */
} vp_hal_api_t;

#ifdef __cplusplus
}
#endif
#endif /* VIPERA_HAL_H */
