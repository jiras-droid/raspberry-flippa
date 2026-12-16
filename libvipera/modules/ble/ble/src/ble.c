/* ble - Bluetooth LE scanner + GATT client on the Pi's onboard radio (hci0).
 *
 * No libbluetooth dependency: the few AF_BLUETOOTH structs and HCI/ATT
 * constants we use are declared here (stable kernel ABI).
 *
 * Scanning uses a raw HCI socket (LE Set Scan Parameters / Enable, then parses
 * LE Advertising Report meta-events). GATT uses an L2CAP socket on the ATT
 * channel (CID 4): the kernel does the LE link + L2CAP, we speak ATT PDUs.
 *
 * Needs exclusive use of hci0. If bluetoothd owns the adapter, connects/scan
 * may fight it - stop it (the appliance image should disable bluetoothd).
 *
 * Commands (channel "cmd", one line):
 *   scan [passive]        start scanning (active by default); streams "adv"
 *   scan stop             stop scanning
 *   advertise [uuid=<hex16>] <name>   broadcast THIS device as one named
 *                         connectable peripheral (beacon); appears in scanners
 *   advertise stop
 *   connect <AA:BB:..:FF> [random|public]
 *   services              discover primary services -> "svc"
 *   chars                 discover characteristics  -> "chr"
 *   read  <handle-hex>    ATT read            -> "val"
 *   write <handle-hex> <data-hex>    ATT write request
 *   writecmd <handle-hex> <data-hex> ATT write command (no response)
 *   notify <seconds>      listen for notifications -> "val"
 *   disconnect
 *   status
 */
#define _GNU_SOURCE
#include <errno.h>
#include <poll.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>
#include "vipera/module.h"

/* ---- Bluetooth ABI (subset, from the bluetooth/ headers) ---- */
#ifndef AF_BLUETOOTH
#define AF_BLUETOOTH 31
#endif
#define BTPROTO_L2CAP 0
#define BTPROTO_HCI   1
#define SOL_HCI       0
#define HCI_FILTER    2
#define HCI_CHANNEL_RAW  0
#define HCI_CHANNEL_USER 1       /* exclusive: detaches adapter from kernel mgmt */
#define HCI_COMMAND_PKT 0x01
#define HCI_EVENT_PKT   0x04
#define EVT_LE_META_EVENT 0x3E
#define LE_ADV_REPORT     0x02
#define OGF_HOST_CTL      0x03
#define OCF_RESET                  0x0003
#define OCF_SET_EVENT_MASK         0x0001
#define OGF_LE_CTL        0x08
#define OCF_LE_SET_EVENT_MASK      0x0001
#define OCF_LE_SET_SCAN_PARAMETERS 0x000B
#define OCF_LE_SET_SCAN_ENABLE     0x000C
#define OCF_LE_SET_ADV_PARAMETERS  0x0006
#define OCF_LE_SET_ADV_DATA        0x0008
#define OCF_LE_SET_ADV_ENABLE      0x000A
#define ATT_CID 4

#ifndef HCIDEVUP
#define HCIDEVUP   _IOW('H', 201, int)
#endif
#ifndef HCIDEVDOWN
#define HCIDEVDOWN _IOW('H', 202, int)
#endif

typedef struct { uint8_t b[6]; } __attribute__((packed)) bdaddr_t;

struct sockaddr_hci {
    unsigned short hci_family;
    unsigned short hci_dev;
    unsigned short hci_channel;
};
struct sockaddr_l2 {
    unsigned short l2_family;
    unsigned short l2_psm;
    bdaddr_t       l2_bdaddr;
    unsigned short l2_cid;
    uint8_t        l2_bdaddr_type;
};
struct hci_filter { uint32_t type_mask; uint32_t event_mask[2]; uint16_t opcode; };

/* ---- ATT opcodes ---- */
#define ATT_ERROR_RSP            0x01
#define ATT_EXCHANGE_MTU_REQ     0x02
#define ATT_EXCHANGE_MTU_RSP     0x03
#define ATT_READ_BY_TYPE_REQ     0x08
#define ATT_READ_BY_TYPE_RSP     0x09
#define ATT_READ_REQ             0x0A
#define ATT_READ_RSP             0x0B
#define ATT_READ_BY_GROUP_REQ    0x10
#define ATT_READ_BY_GROUP_RSP    0x11
#define ATT_WRITE_REQ            0x12
#define ATT_WRITE_RSP            0x13
#define ATT_WRITE_CMD            0x52
#define ATT_HANDLE_NOTIFY        0x1B
#define ATT_HANDLE_INDICATE      0x1D
#define ATT_HANDLE_CONFIRM       0x1E
#define GATT_PRIM_SVC_UUID       0x2800
#define GATT_CHARAC_UUID         0x2803

static inline uint16_t le16(uint16_t v) {
    uint8_t b[2] = { (uint8_t)(v & 0xff), (uint8_t)(v >> 8) };
    uint16_t r; memcpy(&r, b, 2); return r;
}
static inline uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }

typedef struct {
    atomic_int stop;
    int   hdev;          /* hci device index (hci0 -> 0) */
    int   hci;           /* raw HCI socket, -1 if none */
    int   att;           /* L2CAP ATT socket, -1 if not connected */
    int   scanning;
    int   advertising;
    uint8_t seen[256][6];   /* dedup table of addresses seen this scan */
    int   nseen;
    bdaddr_t peer;
    int   peer_type;
    char  st[48];
} ctx_t;
static ctx_t *C;

/* ---- helpers ---- */
static void pub_line(const char *ch, const char *fmt, ...)
{
    char buf[400];
    va_list ap; va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    if (n > 0) VP_PUBLISH(ch, buf, (size_t)(n < (int)sizeof buf ? n : (int)sizeof buf - 1));
}

static int parse_addr(const char *s, bdaddr_t *out)
{
    unsigned v[6];
    if (sscanf(s, "%x:%x:%x:%x:%x:%x", &v[0],&v[1],&v[2],&v[3],&v[4],&v[5]) != 6)
        return -1;
    for (int i = 0; i < 6; i++) out->b[5 - i] = (uint8_t)v[i];  /* addr is LSB-first on the wire */
    return 0;
}
static int parse_hex(const char *s, uint8_t *out, int max)
{
    int n = 0; unsigned byte;
    while (*s && n < max) {
        while (*s == ' ' || *s == ':') s++;
        if (!*s) break;
        if (sscanf(s, "%2x", &byte) != 1) return -1;
        out[n++] = (uint8_t)byte;
        s += 2;
    }
    return n;
}

/* ---- HCI scanning ---- */
static int hci_cmd(int fd, uint16_t ogf, uint16_t ocf, const uint8_t *p, uint8_t plen)
{
    uint8_t buf[4 + 255];
    uint16_t opcode = (uint16_t)((ogf << 10) | ocf);
    buf[0] = HCI_COMMAND_PKT;
    buf[1] = (uint8_t)(opcode & 0xff);
    buf[2] = (uint8_t)(opcode >> 8);
    buf[3] = plen;
    if (plen && p) memcpy(buf + 4, p, plen);
    return write(fd, buf, (size_t)4 + plen) < 0 ? -errno : 0;
}

/* Wait for the Command Complete event for `opcode` and return its status byte
 * (0 = success), or -1 on timeout. Needs the HCI filter to pass event 0x0E. */
static int hci_wait_status(int fd, uint16_t ogf, uint16_t ocf)
{
    uint16_t opcode = (uint16_t)((ogf << 10) | ocf);
    struct pollfd pf = { .fd = fd, .events = POLLIN };
    for (int i = 0; i < 6; i++) {
        if (poll(&pf, 1, 150) <= 0) continue;
        uint8_t e[260];
        int n = read(fd, e, sizeof e);
        if (n < 7 || e[0] != HCI_EVENT_PKT || e[1] != 0x0E) continue;  /* Command Complete */
        if ((uint16_t)(e[4] | (e[5] << 8)) == opcode) return e[6];
    }
    return -1;
}

static int scan_enable(int fd, int on, int active, int dedup)
{
    if (on) {
        uint8_t prm[7] = { (uint8_t)(active ? 1 : 0),
                           0x10, 0x00,    /* interval 16 * 0.625ms = 10ms */
                           0x10, 0x00,    /* window   16 * 0.625ms = 10ms */
                           0x00,          /* own addr type: public */
                           0x00 };        /* filter policy: accept all */
        hci_cmd(fd, OGF_LE_CTL, OCF_LE_SET_SCAN_PARAMETERS, prm, sizeof prm);
    }
    uint8_t en[2] = { (uint8_t)(on ? 1 : 0), (uint8_t)(dedup ? 1 : 0) };
    return hci_cmd(fd, OGF_LE_CTL, OCF_LE_SET_SCAN_ENABLE, en, sizeof en);
}

/* Open the adapter on an exclusive HCI User Channel. The kernel management
 * layer owns LE advertising on the shared (raw) channel and refuses direct
 * adv commands with 0x0C; User Channel detaches the adapter from mgmt so we
 * drive the controller directly. Requires root, and the device must be DOWN
 * (we down it first) and not held by bluetoothd (else bind returns EBUSY). */
static int hci_open(ctx_t *c)
{
    int ctl = socket(AF_BLUETOOTH, SOCK_RAW | SOCK_CLOEXEC, BTPROTO_HCI);
    if (ctl < 0) return -errno;
    ioctl(ctl, HCIDEVDOWN, c->hdev);     /* required before User Channel bind */
    close(ctl);

    int fd = socket(AF_BLUETOOTH, SOCK_RAW | SOCK_CLOEXEC, BTPROTO_HCI);
    if (fd < 0) return -errno;
    struct sockaddr_hci a = { .hci_family = AF_BLUETOOTH,
                              .hci_dev = (unsigned short)c->hdev,
                              .hci_channel = HCI_CHANNEL_USER };
    if (bind(fd, (struct sockaddr *)&a, sizeof a) < 0) { int e = errno; close(fd); return -e; }

    /* bring the controller to a known state and enable the events we read */
    hci_cmd(fd, OGF_HOST_CTL, OCF_RESET, NULL, 0);
    hci_wait_status(fd, OGF_HOST_CTL, OCF_RESET);
    uint8_t em[8]  = { 0xff,0xff,0xff,0xff,0xff,0xff,0xff,0x3f };  /* incl. LE Meta */
    hci_cmd(fd, OGF_HOST_CTL, OCF_SET_EVENT_MASK, em, 8);
    hci_wait_status(fd, OGF_HOST_CTL, OCF_SET_EVENT_MASK);
    uint8_t lem[8] = { 0x1f,0,0,0,0,0,0,0 };                      /* incl. adv report */
    hci_cmd(fd, OGF_LE_CTL, OCF_LE_SET_EVENT_MASK, lem, 8);
    hci_wait_status(fd, OGF_LE_CTL, OCF_LE_SET_EVENT_MASK);
    return fd;
}

/* Acquire the exclusive HCI channel on demand, with a clear reason on failure. */
static int ensure_hci(ctx_t *c)
{
    if (c->hci >= 0) return 0;
    int fd = hci_open(c);
    if (fd < 0) {
        if (fd == -EPERM || fd == -EACCES)
            pub_line("status", "need root - start vipera with sudo (CAP_NET_RAW)");
        else if (fd == -EBUSY)
            pub_line("status", "hci%d busy - stop/mask bluetoothd, it owns the adapter", c->hdev);
        else if (fd == -ENODEV || fd == -ENXIO)
            pub_line("status", "no hci%d adapter", c->hdev);
        else
            pub_line("status", "hci%d open failed: %s", c->hdev, strerror(-fd));
        return fd;
    }
    c->hci = fd;
    return 0;
}

static int seen_add(ctx_t *c, const uint8_t *addr)   /* 1 if new */
{
    for (int i = 0; i < c->nseen; i++)
        if (memcmp(c->seen[i], addr, 6) == 0) return 0;
    if (c->nseen < (int)(sizeof c->seen / 6)) { memcpy(c->seen[c->nseen++], addr, 6); }
    return 1;
}

/* Decode one LE Advertising Report event body (after [0x04][0x3E][len]). */
static void parse_adv(ctx_t *c, const uint8_t *p, int len)
{
    if (len < 2 || p[0] != LE_ADV_REPORT) return;
    int reports = p[1];
    const uint8_t *q = p + 2;
    const uint8_t *end = p + len;
    for (int i = 0; i < reports && q + 9 <= end; i++) {
        uint8_t evt_type = q[0];
        uint8_t addr_type = q[1];
        const uint8_t *addr = q + 2;
        uint8_t dlen = q[8];
        const uint8_t *data = q + 9;
        if (data + dlen + 1 > end) break;
        int8_t rssi = (int8_t)data[dlen];

        char name[32] = "", svc[80] = "", mfg[48] = "";
        const uint8_t *d = data, *dend = data + dlen;
        while (d + 2 <= dend) {
            uint8_t fl = d[0]; if (fl == 0 || d + 1 + fl > dend) break;
            uint8_t t = d[1]; const uint8_t *v = d + 2; int vl = fl - 1;
            if ((t == 0x08 || t == 0x09) && vl > 0) {    /* short/complete name */
                int n = vl < (int)sizeof name - 1 ? vl : (int)sizeof name - 1;
                memcpy(name, v, n); name[n] = 0;
                for (int k = 0; k < n; k++) if (name[k] < 32 || name[k] > 126) name[k] = '.';
            } else if ((t == 0x02 || t == 0x03) && vl >= 2) {   /* 16-bit svc UUIDs */
                for (int k = 0; k + 2 <= vl && strlen(svc) < sizeof svc - 6; k += 2)
                    snprintf(svc + strlen(svc), sizeof svc - strlen(svc), "%04x ", rd16(v + k));
            } else if (t == 0xFF && vl >= 2) {                  /* manufacturer data */
                unsigned cid = rd16(v);
                snprintf(mfg, sizeof mfg, "%04x", cid);
                const char *who = cid == 0x004C ? " Apple" : cid == 0x0006 ? " MS" :
                                  cid == 0x0075 ? " Samsung" : cid == 0x00E0 ? " Google" : "";
                strncat(mfg, who, sizeof mfg - strlen(mfg) - 1);
            }
            d += 1 + fl;
        }
        pub_line("adv", "%02X:%02X:%02X:%02X:%02X:%02X %s rssi=%d evt=%u name=%s svc=%s mfg=%s",
                 addr[5],addr[4],addr[3],addr[2],addr[1],addr[0],
                 addr_type ? "rnd" : "pub", rssi, evt_type,
                 name[0] ? name : "-", svc[0] ? svc : "-", mfg[0] ? mfg : "-");

        if (seen_add(c, addr)) {       /* first time this scan: log + update count */
            VP_LOGI("ble: + %02X:%02X:%02X:%02X:%02X:%02X %s %ddBm %s%s%s",
                    addr[5],addr[4],addr[3],addr[2],addr[1],addr[0],
                    addr_type ? "rnd" : "pub", rssi,
                    name[0] ? name : "(no name)",
                    mfg[0] ? " mfg=" : "", mfg);
            snprintf(c->st, sizeof c->st, "scanning: %d device%s",
                     c->nseen, c->nseen == 1 ? "" : "s");
        }
        q = data + dlen + 1;
    }
}

static void drain_adv(ctx_t *c, int budget_ms)
{
    struct pollfd pfd = { .fd = c->hci, .events = POLLIN };
    while (budget_ms > 0) {
        int pr = poll(&pfd, 1, 100);
        if (pr <= 0) { budget_ms -= 100; continue; }
        uint8_t buf[300];
        ssize_t n = read(c->hci, buf, sizeof buf);
        if (n < 4 || buf[0] != HCI_EVENT_PKT || buf[1] != EVT_LE_META_EVENT) { budget_ms -= 20; continue; }
        parse_adv(c, buf + 3, (int)n - 3);
        budget_ms -= 20;
    }
}

/* ---- ATT / GATT ---- */
static int att_connect(ctx_t *c, const bdaddr_t *peer, int type)
{
    /* GATT uses the kernel's managed L2CAP, which needs the adapter UP and NOT
     * held on our exclusive User Channel - so release it and bring hci up. */
    if (c->hci >= 0) { close(c->hci); c->hci = -1; c->scanning = 0; c->advertising = 0; }
    int ctl = socket(AF_BLUETOOTH, SOCK_RAW | SOCK_CLOEXEC, BTPROTO_HCI);
    if (ctl >= 0) { ioctl(ctl, HCIDEVUP, c->hdev); close(ctl); }

    int fd = socket(AF_BLUETOOTH, SOCK_SEQPACKET | SOCK_CLOEXEC, BTPROTO_L2CAP);
    if (fd < 0) return -errno;

    struct sockaddr_l2 src; memset(&src, 0, sizeof src);
    src.l2_family = AF_BLUETOOTH; src.l2_cid = le16(ATT_CID); src.l2_bdaddr_type = 0;
    if (bind(fd, (struct sockaddr *)&src, sizeof src) < 0) { int e = errno; close(fd); return -e; }

    struct sockaddr_l2 dst; memset(&dst, 0, sizeof dst);
    dst.l2_family = AF_BLUETOOTH; dst.l2_cid = le16(ATT_CID);
    dst.l2_bdaddr = *peer; dst.l2_bdaddr_type = (uint8_t)(type ? 1 : 0);
    if (connect(fd, (struct sockaddr *)&dst, sizeof dst) < 0) { int e = errno; close(fd); return -e; }

    /* best-effort MTU exchange; ignore result */
    uint8_t req[3] = { ATT_EXCHANGE_MTU_REQ, 0xA7, 0x00 };  /* 167 */
    uint8_t rsp[64];
    if (write(fd, req, sizeof req) > 0) {
        struct pollfd p = { .fd = fd, .events = POLLIN };
        if (poll(&p, 1, 1000) > 0) read(fd, rsp, sizeof rsp);
    }
    return fd;
}

static int att_txn(int fd, const uint8_t *req, int rlen, uint8_t *rsp, int rspmax)
{
    if (write(fd, req, (size_t)rlen) < 0) return -errno;
    struct pollfd p = { .fd = fd, .events = POLLIN };
    for (;;) {
        int pr = poll(&p, 1, 2000);
        if (pr <= 0) return pr < 0 ? -errno : -ETIMEDOUT;
        ssize_t n = read(fd, rsp, (size_t)rspmax);
        if (n <= 0) return -EIO;
        if (rsp[0] == ATT_HANDLE_NOTIFY || rsp[0] == ATT_HANDLE_INDICATE) {
            if (rsp[0] == ATT_HANDLE_INDICATE) { uint8_t cf = ATT_HANDLE_CONFIRM; write(fd, &cf, 1); }
            continue;   /* skip stray notifications while waiting for a response */
        }
        return (int)n;
    }
}

static void gatt_services(ctx_t *c)
{
    uint16_t start = 0x0001; int found = 0;
    while (start) {
        uint8_t req[7] = { ATT_READ_BY_GROUP_REQ,
                           (uint8_t)start, (uint8_t)(start >> 8), 0xFF, 0xFF, 0x00, 0x28 };
        uint8_t rsp[256];
        int n = att_txn(c->att, req, sizeof req, rsp, sizeof rsp);
        if (n < 2 || rsp[0] != ATT_READ_BY_GROUP_RSP) break;
        int elen = rsp[1];
        if (elen < 6) break;
        uint16_t last = 0;
        for (int i = 2; i + elen <= n; i += elen) {
            uint16_t h = rd16(rsp + i), eg = rd16(rsp + i + 2);
            char uuid[40];
            if (elen == 6) snprintf(uuid, sizeof uuid, "%04x", rd16(rsp + i + 4));
            else { uuid[0] = 0; for (int k = elen - 1; k >= 4; k--)
                   snprintf(uuid + strlen(uuid), sizeof uuid - strlen(uuid), "%02x", rsp[i + 4 + (k - 4)]); }
            pub_line("svc", "svc handle=%04x end=%04x uuid=%s", h, eg, uuid);
            last = eg; found++;
        }
        if (last == 0 || last == 0xFFFF) break;
        start = (uint16_t)(last + 1);
    }
    snprintf(c->st, sizeof c->st, "%d service(s)", found);
    pub_line("status", "%s", c->st);
}

static void gatt_chars(ctx_t *c)
{
    uint16_t start = 0x0001; int found = 0;
    while (start) {
        uint8_t req[7] = { ATT_READ_BY_TYPE_REQ,
                           (uint8_t)start, (uint8_t)(start >> 8), 0xFF, 0xFF, 0x03, 0x28 };
        uint8_t rsp[256];
        int n = att_txn(c->att, req, sizeof req, rsp, sizeof rsp);
        if (n < 2 || rsp[0] != ATT_READ_BY_TYPE_RSP) break;
        int elen = rsp[1];
        if (elen < 7) break;
        uint16_t last = 0;
        for (int i = 2; i + elen <= n; i += elen) {
            uint16_t h = rd16(rsp + i);
            uint8_t props = rsp[i + 2];
            uint16_t vh = rd16(rsp + i + 3);
            char uuid[40];
            if (elen == 7) snprintf(uuid, sizeof uuid, "%04x", rd16(rsp + i + 5));
            else { uuid[0] = 0; for (int k = 0; k < elen - 5; k++)
                   snprintf(uuid + strlen(uuid), sizeof uuid - strlen(uuid), "%02x", rsp[i + 5 + k]); }
            char pr[8]; int pi = 0;
            if (props & 0x02) pr[pi++] = 'r';
            if (props & 0x04) pr[pi++] = 'W';   /* write no rsp */
            if (props & 0x08) pr[pi++] = 'w';
            if (props & 0x10) pr[pi++] = 'n';
            if (props & 0x20) pr[pi++] = 'i';
            pr[pi] = 0;
            pub_line("chr", "chr vhandle=%04x props=%s uuid=%s", vh, pr, uuid);
            last = h; found++;
        }
        if (last == 0 || last == 0xFFFF) break;
        start = (uint16_t)(last + 1);
    }
    snprintf(c->st, sizeof c->st, "%d characteristic(s)", found);
    pub_line("status", "%s", c->st);
}

static void gatt_read(ctx_t *c, uint16_t handle)
{
    uint8_t req[3] = { ATT_READ_REQ, (uint8_t)handle, (uint8_t)(handle >> 8) };
    uint8_t rsp[256];
    int n = att_txn(c->att, req, sizeof req, rsp, sizeof rsp);
    if (n < 1) { pub_line("status", "read: timeout"); return; }
    if (rsp[0] == ATT_ERROR_RSP) { pub_line("status", "read: ATT error 0x%02x", n >= 5 ? rsp[4] : 0); return; }
    if (rsp[0] != ATT_READ_RSP) { pub_line("status", "read: unexpected 0x%02x", rsp[0]); return; }
    char hex[2 * 240 + 1]; int hl = 0;
    for (int i = 1; i < n && hl < (int)sizeof hex - 2; i++) hl += snprintf(hex + hl, sizeof hex - hl, "%02x", rsp[i]);
    pub_line("val", "read %04x = %s", handle, hex);
}

/* Read the GAP Device Name (characteristic UUID 0x2A00) and report it, so a
 * connect resolves a human name even when the device never advertised one. */
static void gatt_read_name(ctx_t *c)
{
    uint8_t req[7] = { ATT_READ_BY_TYPE_REQ, 0x01, 0x00, 0xFF, 0xFF, 0x00, 0x2A };
    uint8_t rsp[256];
    int n = att_txn(c->att, req, sizeof req, rsp, sizeof rsp);
    if (n < 2 || rsp[0] != ATT_READ_BY_TYPE_RSP) return;      /* no name exposed */
    int elen = rsp[1];
    if (elen <= 2 || 2 + elen > n) return;
    char name[64]; int nl = elen - 2;
    if (nl > (int)sizeof name - 1) nl = (int)sizeof name - 1;
    memcpy(name, rsp + 4, (size_t)nl); name[nl] = 0;
    for (int i = 0; i < nl; i++) if (name[i] < 32 || name[i] > 126) name[i] = '.';
    const uint8_t *a = c->peer.b;
    pub_line("name", "%02X:%02X:%02X:%02X:%02X:%02X %s",
             a[5], a[4], a[3], a[2], a[1], a[0], name);
    pub_line("status", "name = %s", name);
}

static void gatt_write(ctx_t *c, uint16_t handle, const uint8_t *val, int vlen, int cmd)
{
    uint8_t req[3 + 240];
    if (vlen > 240) vlen = 240;
    req[0] = cmd ? ATT_WRITE_CMD : ATT_WRITE_REQ;
    req[1] = (uint8_t)handle; req[2] = (uint8_t)(handle >> 8);
    memcpy(req + 3, val, (size_t)vlen);
    if (cmd) { write(c->att, req, (size_t)3 + vlen); pub_line("status", "write-cmd %04x sent", handle); return; }
    uint8_t rsp[32];
    int n = att_txn(c->att, req, 3 + vlen, rsp, sizeof rsp);
    if (n >= 1 && rsp[0] == ATT_WRITE_RSP) pub_line("status", "write %04x ok", handle);
    else if (n >= 5 && rsp[0] == ATT_ERROR_RSP) pub_line("status", "write %04x ATT error 0x%02x", handle, rsp[4]);
    else pub_line("status", "write %04x: no response", handle);
}

static void gatt_notify(ctx_t *c, int seconds)
{
    struct pollfd p = { .fd = c->att, .events = POLLIN };
    int budget = seconds * 1000; int got = 0;
    while (budget > 0 && !atomic_load(&c->stop)) {
        int pr = poll(&p, 1, 200); budget -= 200;
        if (pr <= 0) continue;
        uint8_t b[256];
        ssize_t n = read(c->att, b, sizeof b);
        if (n < 3) continue;
        if (b[0] == ATT_HANDLE_NOTIFY || b[0] == ATT_HANDLE_INDICATE) {
            uint16_t h = rd16(b + 1);
            char hex[2*200+1]; int hl = 0;
            for (ssize_t i = 3; i < n && hl < (int)sizeof hex - 2; i++) hl += snprintf(hex+hl, sizeof hex-hl, "%02x", b[i]);
            pub_line("val", "notify %04x = %s", h, hex);
            if (b[0] == ATT_HANDLE_INDICATE) { uint8_t cf = ATT_HANDLE_CONFIRM; write(c->att, &cf, 1); }
            got++;
        }
        VP_HEARTBEAT();
    }
    pub_line("status", "notify: %d event(s)", got);
}

static void do_disconnect(ctx_t *c)
{
    if (c->att >= 0) { close(c->att); c->att = -1; }
    pub_line("status", "disconnected");
}

/* ---- advertiser: broadcast THIS device as one named peripheral ----
 * One well-formed connectable advertisement (flags + complete local name,
 * optional 16-bit service UUID). This is the device announcing itself, the
 * way any beacon or BLE peripheral does - not a flood of fake devices. */
static int adv_enable(int fd, int on)
{
    uint8_t en = (uint8_t)(on ? 1 : 0);
    return hci_cmd(fd, OGF_LE_CTL, OCF_LE_SET_ADV_ENABLE, &en, 1);
}

static void adv_start(ctx_t *c, const char *name, int uuid16 /* <0 = none */)
{
    if (ensure_hci(c) != 0) return;

    adv_enable(c->hci, 0);   /* must be disabled before data/params change */

    /* ADV_IND, connectable undirected, 100 ms interval, all channels */
    uint8_t prm[15] = { 0xA0,0x00, 0xA0,0x00, 0x00, 0x00, 0x00,
                        0,0,0,0,0,0, 0x07, 0x00 };
    hci_cmd(c->hci, OGF_LE_CTL, OCF_LE_SET_ADV_PARAMETERS, prm, sizeof prm);

    /* build the 31-byte advertising data */
    uint8_t ad[31]; int n = 0;
    ad[n++] = 0x02; ad[n++] = 0x01; ad[n++] = 0x06;          /* Flags: LE General Disc */
    if (uuid16 >= 0 && n + 4 <= 31) {                         /* Complete 16-bit UUID list */
        ad[n++] = 0x03; ad[n++] = 0x03;
        ad[n++] = (uint8_t)(uuid16 & 0xff); ad[n++] = (uint8_t)(uuid16 >> 8);
    }
    const char *nm = (name && *name) ? name : "vipera";
    int nl = (int)strlen(nm);
    if (nl > 31 - n - 2) nl = 31 - n - 2;                     /* fit the name */
    ad[n++] = (uint8_t)(nl + 1); ad[n++] = 0x09;             /* Complete Local Name */
    memcpy(ad + n, nm, (size_t)nl); n += nl;

    uint8_t setdata[32]; setdata[0] = (uint8_t)n;
    memcpy(setdata + 1, ad, (size_t)n);
    hci_cmd(c->hci, OGF_LE_CTL, OCF_LE_SET_ADV_DATA, setdata, (uint8_t)(n + 1));

    int wr = adv_enable(c->hci, 1);
    if (wr == -EPERM) { pub_line("status", "advertise: permission denied - run vipera as root (CAP_NET_RAW)"); return; }
    if (wr != 0)      { pub_line("status", "advertise: send failed: %s", strerror(-wr)); return; }

    int st = hci_wait_status(c->hci, OGF_LE_CTL, OCF_LE_SET_ADV_ENABLE);
    if (st == 0) {
        c->advertising = 1;
        snprintf(c->st, sizeof c->st, "advertising '%.20s'", nm);
        pub_line("status", "%s (on air)", c->st);
    } else if (st < 0) {
        pub_line("status", "advertise: no controller reply (adapter down? bluetoothd holding it?)");
    } else if (st == 0x0C) {
        pub_line("status", "advertise: rejected 0x0C (command disallowed) - stop/mask bluetoothd, it owns hci%d", c->hdev);
    } else {
        pub_line("status", "advertise: controller rejected, hci status 0x%02x", st);
    }
}

static void adv_stop(ctx_t *c)
{
    if (c->hci >= 0) adv_enable(c->hci, 0);
    c->advertising = 0;
    pub_line("status", "advertising stopped");
}

/* ---- command dispatch ---- */
static void handle_cmd(ctx_t *c, char *line)
{
    while (*line == ' ') line++;
    if (!strncmp(line, "scan", 4)) {
        if (strstr(line, "stop")) {
            if (c->hci >= 0) scan_enable(c->hci, 0, 0, 0);
            c->scanning = 0;
            snprintf(c->st, sizeof c->st, "scan stopped: %d device%s", c->nseen, c->nseen == 1 ? "" : "s");
            pub_line("status", "%s", c->st);
        } else if (ensure_hci(c) == 0) {
            c->nseen = 0;
            scan_enable(c->hci, 1, strstr(line, "passive") ? 0 : 1, 1);
            c->scanning = 1;
            snprintf(c->st, sizeof c->st, "scanning: 0 devices");
            pub_line("status", "scanning (active) on hci%d", c->hdev);
            VP_LOGI("ble: scan started on hci%d (User Channel)", c->hdev);
        }
    } else if (!strncmp(line, "advertise", 9)) {
        const char *rest = line + 9;
        while (*rest == ' ') rest++;
        if (!strncmp(rest, "stop", 4)) { adv_stop(c); return; }
        /* optional "uuid=<hex16>" prefix, then the rest is the name */
        int uuid = -1; char name[31] = "";
        if (!strncmp(rest, "uuid=", 5)) { unsigned u; if (sscanf(rest + 5, "%x", &u) == 1) uuid = (int)(u & 0xffff);
            const char *sp = strchr(rest, ' '); rest = sp ? sp + 1 : rest + strlen(rest); while (*rest == ' ') rest++; }
        snprintf(name, sizeof name, "%s", rest);
        adv_start(c, name, uuid);
    } else if (!strncmp(line, "connect", 7)) {
        bdaddr_t a; int type = strstr(line, "random") ? 1 : 0;
        char addr[20] = "";
        if (sscanf(line + 7, " %19s", addr) != 1 || parse_addr(addr, &a) != 0) { pub_line("status", "connect: bad address"); return; }
        if (c->scanning) { scan_enable(c->hci, 0, 0, 0); c->scanning = 0; }
        if (c->att >= 0) do_disconnect(c);
        pub_line("status", "connecting %s...", addr);
        int fd = att_connect(c, &a, type);
        if (fd < 0) { pub_line("status", "connect failed: %s", strerror(-fd)); return; }
        c->att = fd; c->peer = a; c->peer_type = type;
        snprintf(c->st, sizeof c->st, "connected %s", addr);
        pub_line("status", "%s", c->st);
        gatt_read_name(c);          /* resolve a human name if the device exposes one */
    } else if (!strcmp(line, "services")) {
        if (c->att < 0) { pub_line("status", "connect first"); return; } gatt_services(c);
    } else if (!strcmp(line, "chars")) {
        if (c->att < 0) { pub_line("status", "connect first"); return; } gatt_chars(c);
    } else if (!strncmp(line, "read", 4)) {
        unsigned h; if (c->att < 0) { pub_line("status", "connect first"); return; }
        if (sscanf(line + 4, " %x", &h) == 1) gatt_read(c, (uint16_t)h); else pub_line("status", "read <handle-hex>");
    } else if (!strncmp(line, "writecmd", 8) || !strncmp(line, "write", 5)) {
        int cmd = !strncmp(line, "writecmd", 8);
        const char *rest = line + (cmd ? 8 : 5);
        unsigned h; char hexs[512] = "";
        if (c->att < 0) { pub_line("status", "connect first"); return; }
        if (sscanf(rest, " %x %511s", &h, hexs) >= 1) {
            uint8_t val[240]; int vl = hexs[0] ? parse_hex(hexs, val, sizeof val) : 0;
            if (vl < 0) { pub_line("status", "bad hex"); return; }
            gatt_write(c, (uint16_t)h, val, vl, cmd);
        } else pub_line("status", "write <handle-hex> <data-hex>");
    } else if (!strncmp(line, "notify", 6)) {
        int s = 5; sscanf(line + 6, " %d", &s);
        if (c->att < 0) { pub_line("status", "connect first"); return; }
        if (s < 1) s = 1;
        if (s > 60) s = 60;
        gatt_notify(c, s);
    } else if (!strcmp(line, "disconnect")) {
        do_disconnect(c);
    } else if (!strncmp(line, "status", 6)) {
        pub_line("status", "%s", c->st);
    } else {
        pub_line("status", "unknown cmd");
    }
}

/* ---- module entry points ---- */
static int module_init(const vp_host_api_t *host, void **out)
{
    ctx_t *c = calloc(1, sizeof *c);
    if (!c) return VP_ERR_NOMEM;
    c->att = -1; c->hci = -1;
    const char *dev = host->config_get ? host->config_get("hci_dev", "0") : "0";
    c->hdev = atoi(dev ? dev : "0");
    C = c;
    /* The adapter is acquired exclusively on first scan/advertise (it takes
     * hci down), so GATT can still use the managed stack if that comes first. */
    snprintf(c->st, sizeof c->st, "idle (hci%d)", c->hdev);
    VP_LOGI("ble: ready, target hci%d", c->hdev);
    *out = c;
    return VP_OK;
}

static int module_run(void *vc)
{
    ctx_t *c = vc;
    while (!atomic_load(&c->stop) && !VP_SHOULD_STOP()) {
        char ch[VP_CHANNEL_MAX], buf[600];
        int n = VP_RECV(ch, buf, sizeof buf - 1, c->scanning ? 0 : 200);
        if (n >= 0 && !strcmp(ch, "cmd")) { buf[n] = 0; handle_cmd(c, buf); }
        if (c->scanning && c->hci >= 0) drain_adv(c, 200);
        VP_HEARTBEAT();
    }
    if (c->scanning && c->hci >= 0) scan_enable(c->hci, 0, 0, 0);
    return VP_OK;
}

static int module_stop(void *vc) { atomic_store(&((ctx_t *)vc)->stop, 1); return VP_OK; }

static int module_status(void *vc, vp_status_t *o)
{
    ctx_t *c = vc; o->progress = -1;
    snprintf(o->text, sizeof o->text, "%s%s", c->st,
             c->scanning ? " (scan)" : c->advertising ? " (adv)" : "");
    return VP_OK;
}

static void module_cleanup(void *vc)
{
    ctx_t *c = vc;
    if (c->att >= 0) close(c->att);
    if (c->hci >= 0) {
        scan_enable(c->hci, 0, 0, 0); adv_enable(c->hci, 0); close(c->hci);
        /* we had the adapter on an exclusive channel and left it down; bring it
         * back up so normal Bluetooth works again after the module stops. */
        int ctl = socket(AF_BLUETOOTH, SOCK_RAW | SOCK_CLOEXEC, BTPROTO_HCI);
        if (ctl >= 0) { ioctl(ctl, HCIDEVUP, c->hdev); close(ctl); }
    }
    free(c);
}

VP_MODULE_DEFINE("ble", "0.1.0", module_init, module_run, module_stop, module_status, module_cleanup)
