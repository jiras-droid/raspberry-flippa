#define _GNU_SOURCE
#include <errno.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "vipera/module.h"

/* subghz - Sub-GHz capture / frequency scan / replay with a CC1101 on SPI0.
 * RX and scanning are the common case; replay (TX) is why this module is
 * gated (the core asks for confirmation before it starts). Decoding and the
 * signal library live on the phone.
 *
 * The CC1101 register init below is a real 433.92 MHz / 2-FSK setup. SPI chip
 * select is handled by the kernel (spidev), so no manual CS bit-bang.
 */
#define SPI_BUS 0
#define SPI_CS  0
#define SPI_HZ  4000000u

/* CC1101 strobes / registers */
enum { SRES=0x30, SRX=0x34, STX=0x35, SIDLE=0x36, SFRX=0x3A, SFTX=0x3B };

typedef struct { atomic_int stop; const vp_hal_api_t *hal; vp_handle_t spi; int hw; char st[48]; } ctx_t;
static ctx_t *C;

static int xfer(ctx_t *c, const uint8_t *tx, uint8_t *rx, size_t n)
{ return c->hw ? c->hal->spi_transfer(c->spi, tx, rx, n) : VP_ERR_NODEV; }

static void strobe(ctx_t *c, uint8_t s){ uint8_t t=s,r; xfer(c,&t,&r,1); }
static void wreg(ctx_t *c, uint8_t a, uint8_t v){ uint8_t t[2]={a,v},r[2]; xfer(c,t,r,2); }
static uint8_t rreg(ctx_t *c, uint8_t a){ uint8_t t[2]={(uint8_t)(a|0x80),0},r[2]={0,0}; xfer(c,t,r,2); return r[1]; }

static int cc_rssi_dbm(ctx_t *c){ unsigned raw=rreg(c,0xF4); return (raw>=128)?((int)raw-256)/2-74:(int)raw/2-74; }

static const uint8_t CC_INIT[][2] = {
    {0x00,0x0D},{0x02,0x0D},{0x03,0x47},{0x04,0xD3},{0x05,0x91},{0x06,0xFF},
    {0x08,0x32},{0x0B,0x06},{0x0D,0x10},{0x0E,0xB0},{0x0F,0x71},  /* 433.92 MHz */
    {0x10,0x7A},{0x11,0x83},{0x12,0x13},{0x15,0x34},{0x18,0x18},{0x19,0x16},
    {0x1B,0x43},{0x20,0xFB},{0x22,0x11},{0x23,0xE9},{0x24,0x2A},{0x25,0x00},{0x26,0x1F},
};

static int cc_open(ctx_t *c)
{
    int rc = c->hal->spi_open(SPI_BUS, SPI_CS, 0, SPI_HZ, &c->spi);
    if (rc != 0) return rc;
    c->hw = 1;
    strobe(c, SRES); usleep(1000);
    for (size_t i=0;i<sizeof CC_INIT/sizeof CC_INIT[0];i++) wreg(c, CC_INIT[i][0], CC_INIT[i][1]);
    strobe(c, SIDLE);
    uint8_t part = rreg(c, 0xF0);               /* PARTNUM, expect 0x00 */
    VP_LOGI("subghz: CC1101 partnum=0x%02x version=0x%02x", part, rreg(c, 0xF1));
    return 0;
}

static int module_init(const vp_host_api_t *host, void **out)
{
    ctx_t *c = calloc(1, sizeof *c); if (!c) return VP_ERR_NOMEM;
    c->hal = host->hal; c->spi = -1; C = c;
    int rc = cc_open(c);
    snprintf(c->st, sizeof c->st, c->hw ? "CC1101 ready" : "no CC1101");
    if (!c->hw) VP_LOGW("subghz: CC1101 not available: %s (SPI HAL stub or no module)", strerror(-rc));
    *out = c;
    return VP_OK;
}

static void do_scan(ctx_t *c)
{
    if (!c->hw) { VP_PUBLISH_STR("status", "no CC1101 connected"); return; }
    strobe(c, SRX);
    for (int i=0;i<40 && !atomic_load(&c->stop) && !VP_SHOULD_STOP();i++) {
        int rssi = cc_rssi_dbm(c);
        VP_PUBLISH("rssi", &rssi, sizeof rssi);
        uint8_t nbytes = rreg(c, 0xFB) & 0x7F;      /* RXBYTES */
        if (nbytes) {
            uint8_t tx[65] = {0xFF}, rx[65];        /* RXFIFO burst read */
            if (nbytes > 64) nbytes = 64;
            xfer(c, tx, rx, nbytes + 1);
            VP_PUBLISH("raw", rx + 1, nbytes);
            strobe(c, SFRX);
        }
        usleep(50000);
    }
    strobe(c, SIDLE);
    snprintf(c->st, sizeof c->st, "scan done");
}

static void do_replay(ctx_t *c, const uint8_t *payload, int len)
{
    if (!c->hw) { VP_PUBLISH_STR("status", "no CC1101 connected"); return; }
    if (len <= 0 || len > 60) { VP_PUBLISH_STR("status", "no payload (send one on 'tx')"); return; }
    strobe(c, SIDLE); strobe(c, SFTX);
    uint8_t tx[65] = {0x7F};                        /* TXFIFO burst write */
    memcpy(tx + 1, payload, (size_t)len);
    uint8_t rx[65];
    xfer(c, tx, rx, (size_t)len + 1);
    strobe(c, STX);
    usleep(20000);
    strobe(c, SIDLE);
    VP_LOGI("subghz: transmitted %d bytes", len);
    VP_PUBLISH_STR("status", "transmitted");
}

static int module_run(void *vc)
{
    ctx_t *c = vc;
    uint8_t txbuf[64]; int txlen = 0;
    while (!atomic_load(&c->stop) && !VP_SHOULD_STOP()) {
        char ch[VP_CHANNEL_MAX], buf[256];
        int n = VP_RECV(ch, buf, sizeof buf - 1, 200);
        if (n >= 0 && !strcmp(ch, "cmd")) {
            buf[n] = 0;
            if (!strncmp(buf, "scan", 4)) do_scan(c);
            else if (!strncmp(buf, "replay", 6)) do_replay(c, txbuf, txlen);
            else if (!strncmp(buf, "status", 6)) VP_PUBLISH_STR("status", c->st);
        } else if (n >= 0 && !strcmp(ch, "tx")) {
            txlen = n > (int)sizeof txbuf ? (int)sizeof txbuf : n;
            memcpy(txbuf, buf, (size_t)txlen);
        }
        VP_HEARTBEAT();
    }
    return VP_OK;
}
static int module_stop(void *vc){ atomic_store(&((ctx_t*)vc)->stop,1); return VP_OK; }
static int module_status(void *vc, vp_status_t *o){ ctx_t*c=vc; o->progress=-1;
    snprintf(o->text,sizeof o->text, c->hw ? "%s (%d dBm)" : "%s", c->st, c->hw?cc_rssi_dbm(c):0); return VP_OK; }
static void module_cleanup(void *vc){ ctx_t*c=vc; if(c->hw){ strobe(c,SIDLE); c->hal->spi_close(c->spi);} free(c); }
VP_MODULE_DEFINE("subghz","0.1.0",module_init,module_run,module_stop,module_status,module_cleanup)
