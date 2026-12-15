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

/* badusb - run a DuckyScript payload as a USB HID keyboard over the Pi 4's
 * USB-C (OTG) port. This is gated (OWN-DEVICES-ONLY): only use it on computers
 * you own or are authorized to test. The payload is sent from the phone on
 * channel "payload"; nothing runs until you send one.
 *
 * HAL gap: usb_gadget_enable/usb_hid_write need a real configfs HID gadget
 * (/dev/hidg0) and dwc2 in peripheral mode. Until then this loads and reports
 * that the gadget is unavailable.
 */
typedef struct { atomic_int stop; const vp_hal_api_t *hal; int hid; char st[48]; } ctx_t;

static uint8_t to_hid(char ch, uint8_t *mod)
{
    *mod = 0;
    if (ch>='a'&&ch<='z') return 0x04+(ch-'a');
    if (ch>='A'&&ch<='Z'){ *mod=0x02; return 0x04+(ch-'A'); }
    if (ch>='1'&&ch<='9') return 0x1E + (ch-'1');
    if (ch=='0') return 0x27;
    switch (ch){ case '\n':return 0x28; case '\t':return 0x2B; case ' ':return 0x2C;
        case '-':return 0x2D; case '_':*mod=0x02;return 0x2D; case '=':return 0x2E; case '+':*mod=0x02;return 0x2E;
        case '[':return 0x2F; case ']':return 0x30; case ';':return 0x33; case ':':*mod=0x02;return 0x33;
        case '/':return 0x38; case '?':*mod=0x02;return 0x38; case '.':return 0x37; case ',':return 0x36;
        case '\'':return 0x34; case '"':*mod=0x02;return 0x34; }
    return 0;
}
static void hid_report(ctx_t *c, uint8_t mod, uint8_t key)
{ uint8_t r[8]={mod,0,key,0,0,0,0,0}; if (c->hid) c->hal->usb_hid_write(r,8); }
static void type_str(ctx_t *c, const char *s)
{ for(;*s;s++){ uint8_t m,k=to_hid(*s,&m); if(!k)continue; hid_report(c,m,k); usleep(6000); hid_report(c,0,0); usleep(6000);} }

static void ducky_run(ctx_t *c, char *script)
{
    char *save, *line = strtok_r(script, "\n", &save);
    int count = 0;
    for (; line && !atomic_load(&c->stop); line = strtok_r(NULL, "\n", &save)) {
        while (*line==' ') line++;
        if (line[0]=='#' || !line[0]) continue;
        if (!strncasecmp(line,"STRING ",7)) type_str(c, line+7);
        else if (!strncasecmp(line,"DELAY ",6)) usleep((useconds_t)atoi(line+6)*1000);
        else if (!strcasecmp(line,"ENTER")) type_str(c, "\n");
        else if (!strcasecmp(line,"GUI r")||!strcasecmp(line,"WINDOWS r")){ hid_report(c,0x08,0x15); usleep(6000); hid_report(c,0,0); }
        count++;
    }
    VP_LOGI("badusb: ran %d lines", count);
    char m[48]; snprintf(m,sizeof m,"ran %d lines",count); VP_PUBLISH_STR("status", m);
}

static int module_init(const vp_host_api_t *host, void **out)
{
    ctx_t *c = calloc(1,sizeof *c); if(!c) return VP_ERR_NOMEM;
    c->hal=host->hal;
    int rc = c->hal->usb_gadget_enable("hid");
    c->hid = rc==0;
    snprintf(c->st,sizeof c->st, c->hid?"HID ready":"no USB gadget");
    if(!c->hid) VP_LOGW("badusb: HID gadget unavailable: %s (configfs HID / dwc2 needed)", strerror(-rc));
    else VP_LOGI("badusb: HID keyboard ready on USB-C");
    *out=c; return VP_OK;
}
static int module_run(void *vc)
{
    ctx_t *c=vc;
    char *script = malloc(8192); if(!script) return VP_ERR_NOMEM;
    while(!atomic_load(&c->stop) && !VP_SHOULD_STOP()){
        char ch[VP_CHANNEL_MAX];
        int n=VP_RECV(ch,script,8191,200);
        if(n>=0 && !strcmp(ch,"payload")){
            script[n]=0;
            if(!c->hid){ VP_PUBLISH_STR("status","no USB HID gadget (HAL gap)"); }
            else { VP_LOGI("badusb: running %d-byte payload", n); ducky_run(c, script); }
        } else if (n>=0 && !strcmp(ch,"cmd") && !strncmp(script,"status",6)) {
            script[n]=0; VP_PUBLISH_STR("status", c->st);
        }
        VP_HEARTBEAT();
    }
    free(script);
    return VP_OK;
}
static int module_stop(void *vc){ atomic_store(&((ctx_t*)vc)->stop,1); return VP_OK; }
static int module_status(void *vc,vp_status_t*o){ ctx_t*c=vc; o->progress=-1; snprintf(o->text,sizeof o->text,"%s",c->st); return VP_OK; }
static void module_cleanup(void *vc){ ctx_t*c=vc; if(c->hid) c->hal->usb_gadget_disable(); free(c); }
VP_MODULE_DEFINE("badusb","0.1.0",module_init,module_run,module_stop,module_status,module_cleanup)
