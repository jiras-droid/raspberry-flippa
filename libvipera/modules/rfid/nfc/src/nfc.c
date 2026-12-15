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

/* nfc - 13.56 MHz read/dump with an MFRC522 on SPI0. Reads a card UID and
 * (for MIFARE Classic) can dump blocks; write/emulate is why it is gated.
 * The dump and the tag library live on the phone.
 * MFRC522 register access over spidev (kernel handles CS).
 */
#define SPI_BUS 0
#define SPI_CS  0
#define SPI_HZ  1000000u

typedef struct { atomic_int stop; const vp_hal_api_t *hal; vp_handle_t spi; int hw; char st[48]; } ctx_t;

static int xfer(ctx_t*c,const uint8_t*tx,uint8_t*rx,size_t n){ return c->hw?c->hal->spi_transfer(c->spi,tx,rx,n):VP_ERR_NODEV; }
static uint8_t rd(ctx_t*c,uint8_t a){ uint8_t t[2]={(uint8_t)(((a<<1)&0x7E)|0x80),0},r[2]={0,0}; xfer(c,t,r,2); return r[1]; }
static void   wr(ctx_t*c,uint8_t a,uint8_t v){ uint8_t t[2]={(uint8_t)((a<<1)&0x7E),v},r[2]; xfer(c,t,r,2); }
static void   setb(ctx_t*c,uint8_t a,uint8_t m){ wr(c,a,rd(c,a)|m); }

static int mfrc_open(ctx_t *c)
{
    int rc = c->hal->spi_open(SPI_BUS, SPI_CS, 0, SPI_HZ, &c->spi);
    if (rc != 0) return rc;
    c->hw = 1;
    wr(c,0x01,0x0F); usleep(1000);              /* soft reset */
    wr(c,0x2A,0x8D); wr(c,0x2B,0x3E); wr(c,0x2D,30); wr(c,0x2C,0);
    wr(c,0x15,0x40); wr(c,0x11,0x3D);
    setb(c,0x14,0x03);                          /* antenna on */
    uint8_t ver = rd(c,0x37);
    VP_LOGI("nfc: MFRC522 version=0x%02x", ver);
    return 0;
}

/* REQA + anticollision -> UID. Returns UID length or <0. */
static int mfrc_uid(ctx_t *c, uint8_t uid[10])
{
    wr(c,0x0D,0x07); wr(c,0x01,0x00);
    wr(c,0x04,0x7F); setb(c,0x0A,0x80);         /* flush FIFO */
    uint8_t reqa=0x26; wr(c,0x09,reqa);
    wr(c,0x01,0x0C); setb(c,0x0D,0x80);         /* transceive + start */
    for (int i=0;i<40 && !(rd(c,0x04)&0x30);i++) usleep(1000);
    if (rd(c,0x06)&0x1B) return -1;
    /* anticollision */
    wr(c,0x0D,0x00); setb(c,0x0A,0x80);
    uint8_t ac[2]={0x93,0x20}; wr(c,0x09,ac[0]); wr(c,0x09,ac[1]);
    wr(c,0x01,0x0C); setb(c,0x0D,0x80);
    for (int i=0;i<40 && !(rd(c,0x04)&0x30);i++) usleep(1000);
    uint8_t n = rd(c,0x0A); if (n<4) return -1; if (n>10) n=10;
    for (uint8_t i=0;i<n;i++) uid[i]=rd(c,0x09);
    return n;
}

static ctx_t *NFC;
static int module_init(const vp_host_api_t *host, void **out)
{
    ctx_t *c = calloc(1,sizeof *c); if(!c) return VP_ERR_NOMEM;
    c->hal=host->hal; c->spi=-1; NFC=c;
    int rc = mfrc_open(c);
    snprintf(c->st,sizeof c->st, c->hw?"MFRC522 ready":"no reader");
    if(!c->hw) VP_LOGW("nfc: MFRC522 not available: %s", strerror(-rc));
    *out=c; return VP_OK;
}
static void do_scan(ctx_t *c, int sec)
{
    if(!c->hw){ VP_PUBLISH_STR("status","no reader connected"); return; }
    for (int t=0;t<sec*4 && !atomic_load(&c->stop) && !VP_SHOULD_STOP();t++){
        uint8_t uid[10]={0}; int n=mfrc_uid(c,uid);
        if (n>0){ VP_PUBLISH("uid", uid, (size_t)n);
            char hex[32]; for(int i=0;i<n;i++) snprintf(hex+i*2,3,"%02X",uid[i]);
            snprintf(c->st,sizeof c->st,"uid %s",hex);
            VP_LOGI("nfc: card uid %s", hex); }
        usleep(250000);
    }
}
static int module_run(void *vc)
{
    ctx_t *c=vc;
    while(!atomic_load(&c->stop) && !VP_SHOULD_STOP()){
        char ch[VP_CHANNEL_MAX], buf[128];
        int n=VP_RECV(ch,buf,sizeof buf-1,200);
        if(n>=0 && !strcmp(ch,"cmd")){ buf[n]=0;
            int sec=5;
            if(!strncmp(buf,"scan",4)){ sscanf(buf,"scan %d",&sec); do_scan(c,sec); }
            else if(!strncmp(buf,"status",6)) VP_PUBLISH_STR("status", c->st);
        }
        VP_HEARTBEAT();
    }
    return VP_OK;
}
static int module_stop(void *vc){ atomic_store(&((ctx_t*)vc)->stop,1); return VP_OK; }
static int module_status(void *vc,vp_status_t*o){ ctx_t*c=vc; o->progress=-1; snprintf(o->text,sizeof o->text,"%s",c->st); return VP_OK; }
static void module_cleanup(void *vc){ ctx_t*c=vc; if(c->hw) c->hal->spi_close(c->spi); free(c); }
VP_MODULE_DEFINE("nfc","0.1.0",module_init,module_run,module_stop,module_status,module_cleanup)
