#ifndef VIPERA_HAL_H
#define VIPERA_HAL_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef int vp_handle_t;

typedef enum { VP_GPIO_IN = 0, VP_GPIO_OUT = 1 } vp_gpio_dir_t;

typedef struct {
    int32_t  battery_mv;
    int32_t  battery_pct;
    int32_t  charging;
    int32_t  cpu_temp_mc;
    int32_t  undervoltage;
} vp_power_t;

typedef struct {
    int32_t width, height;
    int32_t bpp;
} vp_display_info_t;

typedef enum {
    VP_KEY_NONE = 0, VP_KEY_UP, VP_KEY_DOWN, VP_KEY_LEFT, VP_KEY_RIGHT,
    VP_KEY_OK, VP_KEY_BACK, VP_KEY_AUX1, VP_KEY_AUX2, VP_KEY_AUX3,
} vp_key_t;

typedef struct vp_hal_api {
    uint32_t struct_size;

    int (*gpio_request)(unsigned line, vp_gpio_dir_t dir, vp_handle_t *out);
    int (*gpio_set)(vp_handle_t h, int value);
    int (*gpio_get)(vp_handle_t h);
    int (*gpio_release)(vp_handle_t h);

    int (*spi_open)(unsigned bus, unsigned cs, unsigned mode, uint32_t hz, vp_handle_t *out);
    int (*spi_transfer)(vp_handle_t h, const uint8_t *tx, uint8_t *rx, size_t len);
    int (*spi_close)(vp_handle_t h);

    int (*i2c_open)(unsigned bus, vp_handle_t *out);
    int (*i2c_xfer)(vp_handle_t h, uint16_t addr,
                    const uint8_t *w, size_t wlen, uint8_t *r, size_t rlen);
    int (*i2c_close)(vp_handle_t h);

    int (*uart_open)(const char *dev, uint32_t baud, vp_handle_t *out);
    int (*uart_read)(vp_handle_t h, uint8_t *buf, size_t len, int timeout_ms);
    int (*uart_write)(vp_handle_t h, const uint8_t *buf, size_t len);
    int (*uart_close)(vp_handle_t h);

    int (*display_acquire)(vp_display_info_t *info);
    int (*display_blit)(int x, int y, int w, int h, const void *pixels);
    int (*display_release)(void);

    int (*input_wait)(vp_key_t *key, int timeout_ms);

    int (*usb_gadget_enable)(const char *function);
    int (*usb_hid_write)(const uint8_t *report, size_t len);
    int (*usb_gadget_disable)(void);

    int (*power_read)(vp_power_t *out);

} vp_hal_api_t;

#ifdef __cplusplus
}
#endif
#endif
