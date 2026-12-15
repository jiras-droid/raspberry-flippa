/* HAL assembly + permission checks.
 * Each public entry checks the module's capability bits before calling the
 * raw implementation, so a module cannot touch a bus it did not declare. */
#include <string.h>
#include <strings.h>
#include "hal_internal.h"

static unsigned g_caps;

#define NEED(cap) do { if (!(g_caps & (cap))) return -EPERM; } while (0)

static int c_gpio_request(unsigned l, fz_gpio_dir_t d, fz_handle_t *o) { NEED(FZ_CAP_GPIO); return hal_gpio_request(l, d, o); }
static int c_gpio_set(fz_handle_t h, int v) { NEED(FZ_CAP_GPIO); return hal_gpio_set(h, v); }
static int c_gpio_get(fz_handle_t h) { NEED(FZ_CAP_GPIO); return hal_gpio_get(h); }
static int c_gpio_release(fz_handle_t h) { NEED(FZ_CAP_GPIO); return hal_gpio_release(h); }

static int c_spi_open(unsigned b, unsigned cs, unsigned m, uint32_t hz, fz_handle_t *o) { NEED(FZ_CAP_SPI); return hal_spi_open(b, cs, m, hz, o); }
static int c_spi_transfer(fz_handle_t h, const uint8_t *t, uint8_t *r, size_t n) { NEED(FZ_CAP_SPI); return hal_spi_transfer(h, t, r, n); }
static int c_spi_close(fz_handle_t h) { NEED(FZ_CAP_SPI); return hal_spi_close(h); }

static int c_i2c_open(unsigned b, fz_handle_t *o) { NEED(FZ_CAP_I2C); return hal_i2c_open(b, o); }
static int c_i2c_xfer(fz_handle_t h, uint16_t a, const uint8_t *w, size_t wl, uint8_t *r, size_t rl) { NEED(FZ_CAP_I2C); return hal_i2c_xfer(h, a, w, wl, r, rl); }
static int c_i2c_close(fz_handle_t h) { NEED(FZ_CAP_I2C); return hal_i2c_close(h); }

static int c_uart_open(const char *d, uint32_t b, fz_handle_t *o) { NEED(FZ_CAP_UART); return hal_uart_open(d, b, o); }
static int c_uart_read(fz_handle_t h, uint8_t *b, size_t n, int t) { NEED(FZ_CAP_UART); return hal_uart_read(h, b, n, t); }
static int c_uart_write(fz_handle_t h, const uint8_t *b, size_t n) { NEED(FZ_CAP_UART); return hal_uart_write(h, b, n); }
static int c_uart_close(fz_handle_t h) { NEED(FZ_CAP_UART); return hal_uart_close(h); }

static int c_display_acquire(fz_display_info_t *i) { NEED(FZ_CAP_DISPLAY); return hal_display_acquire(i); }
static int c_display_blit(int x, int y, int w, int h, const void *p) { NEED(FZ_CAP_DISPLAY); return hal_display_blit(x, y, w, h, p); }
static int c_display_release(void) { NEED(FZ_CAP_DISPLAY); return hal_display_release(); }

static int c_input_wait(fz_key_t *k, int t) { NEED(FZ_CAP_INPUT); return hal_input_wait(k, t); }

static int c_usb_enable(const char *f) { NEED(FZ_CAP_USB_GADGET); return hal_usb_gadget_enable(f); }
static int c_usb_hid_write(const uint8_t *r, size_t n) { NEED(FZ_CAP_USB_GADGET); return hal_usb_hid_write(r, n); }
static int c_usb_disable(void) { NEED(FZ_CAP_USB_GADGET); return hal_usb_gadget_disable(); }

static int c_power_read(fz_power_t *o) { NEED(FZ_CAP_POWER); return hal_power_read(o); }

static const fz_hal_api_t g_table = {
    .struct_size = sizeof(fz_hal_api_t),
    .gpio_request = c_gpio_request, .gpio_set = c_gpio_set,
    .gpio_get = c_gpio_get, .gpio_release = c_gpio_release,
    .spi_open = c_spi_open, .spi_transfer = c_spi_transfer, .spi_close = c_spi_close,
    .i2c_open = c_i2c_open, .i2c_xfer = c_i2c_xfer, .i2c_close = c_i2c_close,
    .uart_open = c_uart_open, .uart_read = c_uart_read,
    .uart_write = c_uart_write, .uart_close = c_uart_close,
    .display_acquire = c_display_acquire, .display_blit = c_display_blit,
    .display_release = c_display_release,
    .input_wait = c_input_wait,
    .usb_gadget_enable = c_usb_enable, .usb_hid_write = c_usb_hid_write,
    .usb_gadget_disable = c_usb_disable,
    .power_read = c_power_read,
};

unsigned hal_caps_parse(const char *csv)
{
    static const struct { const char *n; unsigned bit; } map[] = {
        {"gpio", FZ_CAP_GPIO}, {"spi", FZ_CAP_SPI}, {"i2c", FZ_CAP_I2C},
        {"uart", FZ_CAP_UART}, {"display", FZ_CAP_DISPLAY},
        {"input", FZ_CAP_INPUT}, {"usb_gadget", FZ_CAP_USB_GADGET},
        {"power", FZ_CAP_POWER},
    };
    unsigned caps = 0;
    if (!csv) return 0;
    const char *p = csv;
    while (*p) {
        while (*p == ',' || *p == ' ') p++;
        size_t n = strcspn(p, ", ");
        for (size_t i = 0; i < sizeof map / sizeof map[0]; i++)
            if (n && strlen(map[i].n) == n && strncasecmp(map[i].n, p, n) == 0)
                caps |= map[i].bit;
        p += n;
    }
    return caps;
}

const fz_hal_api_t *hal_build(unsigned caps)
{
    g_caps = caps;
    return &g_table;
}
