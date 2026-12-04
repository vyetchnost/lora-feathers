/* scan: the handheld as a 915 MHz listener. Feather M0 + OLED wing, no
 * transmitting at all. Button A steps through the views:
 *
 *   SPECTRUM   902.2-927.6 MHz in 200 kHz steps, one screen column each:
 *              the RSSI right now (line) and a slowly falling peak (dot).
 *              Anything transmitting shows, LoRa or not (smart meters hop
 *              across the whole band). B: clear the peaks.
 *   OURS       915.0 MHz SF7 125 kHz sync 0x12: our own link's packets.
 *   MESH LF    Meshtastic LongFast, US default slot: 906.875 MHz, SF11,
 *              250 kHz, CR 4/5, sync 0x2B, preamble 16.
 *   MESH LT    Meshtastic Long Turbo (newer US default): 908.750 MHz,
 *              SF11, 500 kHz, CR 4/8.
 *   MESH MF    Meshtastic MediumFast: 913.125 MHz, SF9, 250 kHz, CR 4/5.
 *   LORAWAN    US915 sub-band 2 uplinks (TTN, Helium): 903.9-905.3 MHz,
 *              125 kHz, SF7-10, sync 0x34. A single receiver on one
 *              channel would miss most of it, so it hunts: channel
 *              activity detection (CAD) on each of the 32 channel/SF pairs
 *              in turn, and only on a detection does it stop to receive.
 *
 * In the listening views, B clears the list and C pauses. Each packet is
 * decoded as far as its header is sent in the clear: Meshtastic's sender,
 * destination and hops; LoRaWAN's message type, device address and frame
 * counter (the payloads are encrypted); our own header. Every packet also
 * goes out over USB as one line with the raw bytes in hex. */
#include <stdint.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include "board.h"
#include "usb_cdc.h"
#include "../lib/lf_radio/src/lf_radio.h"
#include "../lib/lf_radio/src/lf_hal.h"
#include "../lib/lf_radio/src/lf_i2c.h"
#include "../lib/lf_radio/src/sh1107.h"
#include "../lib/lf_radio/src/samd21_regs.h"

#define BTN_A 7                                 /* PA07, PA20, PA15 */
#define BTN_B 20
#define BTN_C 15
#define OLED_ADDR 0x3C

enum { V_SPECTRUM, V_OURS, V_MESH_LF, V_MESH_LT, V_MESH_MF, V_LORAWAN, V_COUNT };
enum { P_OURS, P_MESH, P_LORAWAN };

typedef struct {
    const char *name;
    uint8_t proto;
    lf_lora_cfg cfg;
} view_t;

static const view_t views[V_COUNT] = {
    { "SPECTRUM",  P_OURS,    { 902200000UL, 7, LF_BW_250K, 1, 0x12, 8, 2 } },
    { "OURS",      P_OURS,    { 915000000UL, 7, LF_BW_125K, 1, 0x12, 8, 2 } },
    { "MESH LF",   P_MESH,    { 906875000UL, 11, LF_BW_250K, 1, 0x2B, 16, 2 } },
    { "MESH LT",   P_MESH,    { 908750000UL, 11, LF_BW_500K, 4, 0x2B, 16, 2 } },
    { "MESH MF",   P_MESH,    { 913125000UL, 9, LF_BW_250K, 1, 0x2B, 16, 2 } },
    { "LORAWAN",   P_LORAWAN, { 903900000UL, 7, LF_BW_125K, 1, 0x34, 8, 2 } },
};

static uint8_t view, paused, have_oled;

static void outf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void outf(const char *fmt, ...)
{
    char b[96];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    usb_cdc_write(b);
}

static const char *snr_str(int8_t q4, char *out)  /* "+9.2" */
{
    int t = q4 * 10 / 4, a = t < 0 ? -t : t;
    snprintf(out, 8, "%c%d.%d", t < 0 ? '-' : '+', a / 10, a % 10);
    return out;
}

/* ---------------------------------------------------------------- buttons */

static uint8_t btn_pin[3] = { BTN_A, BTN_B, BTN_C }, btn_down[3];
static uint32_t btn_t[3];

static void buttons_init(void)
{
    for (int i = 0; i < 3; i++) {
        PORT_DIRCLR(0) = 1u << btn_pin[i];
        PORT_OUTSET(0) = 1u << btn_pin[i];
        PORT_PINCFG(0, btn_pin[i]) = PINCFG_INEN | PINCFG_PULLEN;
    }
}

/* Returns 'A', 'B' or 'C' once per press, on release; 0 otherwise. */
static char buttons_poll(void)
{
    for (int i = 0; i < 3; i++) {
        int now = !((PORT_IN(0) >> btn_pin[i]) & 1);
        if (now && !btn_down[i]) { btn_down[i] = 1; btn_t[i] = lf_hal_millis(); }
        else if (!now && btn_down[i]) {
            btn_down[i] = 0;
            if (lf_hal_millis() - btn_t[i] >= 30) return (char)('A' + i);
        }
    }
    return 0;
}

/* ---------------------------------------------------------------- packets */

#define LINES 5
static char lines[LINES][22];
static uint16_t n_pkts, n_bad;
static uint32_t last_pkt_ms;
static char status[24];

static void add_line(const char *s)
{
    memmove(lines[1], lines[0], sizeof lines[0] * (LINES - 1));
    strncpy(lines[0], s, sizeof lines[0] - 1);
    lines[0][sizeof lines[0] - 1] = 0;
}

static uint32_t le32(const uint8_t *p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24); }

static void decode(uint8_t proto, const uint8_t *b, const lf_rx_info *in, const lf_lora_cfg *c)
{
    char s[40], sn[8];
    n_pkts++;
    last_pkt_ms = lf_hal_millis();
    if (!in->crc_ok) n_bad++;

    /* the USB line: everything, decoded or not */
    outf("pkt view=%s freq=%lu sf=%u bw=%u rssi=%d snr=%s crc=%u len=%u hex=",
         views[view].name, (unsigned long)c->freq_hz, c->sf, c->bw, in->rssi_dbm,
         snr_str(in->snr_q4, sn), in->crc_ok, in->len);
    for (uint8_t i = 0; i < in->len; i++) {
        static const char hx[] = "0123456789abcdef";
        usb_cdc_putc((uint8_t)hx[b[i] >> 4]);
        usb_cdc_putc((uint8_t)hx[b[i] & 15]);
    }
    usb_cdc_write("\n");

    if (!in->crc_ok) {
        snprintf(s, sizeof s, "bad crc len%u %d", in->len, in->rssi_dbm);
    } else if (proto == P_MESH && in->len >= 16) {
        /* to, from, id (LE32), flags (hop_limit 2:0, want_ack 3, via_mqtt 4,
         * hop_start 7:5), channel hash, next hop, relay node */
        uint32_t to = le32(b), from = le32(b + 4);
        uint8_t f = b[12], lim = f & 7, start = (f >> 5) & 7;
        char dst[8];
        if (to == 0xFFFFFFFFUL) strcpy(dst, "all");
        else snprintf(dst, sizeof dst, "%04lx", (unsigned long)(to & 0xFFFF));
        snprintf(s, sizeof s, "%06lx>%s %u/%u %d", (unsigned long)(from & 0xFFFFFF), dst,
                 start >= lim ? start - lim : 0, start, in->rssi_dbm);
        outf("mesh from=!%08lx to=!%08lx id=%08lx hops=%u/%u want_ack=%u mqtt=%u ch=%02x next=%02x relay=%02x\n",
             (unsigned long)from, (unsigned long)to, (unsigned long)le32(b + 8),
             start >= lim ? start - lim : 0, start, (f >> 3) & 1, (f >> 4) & 1, b[13], b[14], b[15]);
    } else if (proto == P_LORAWAN && in->len >= 1) {
        /* MHDR: MType 7:5, Major 1:0 (0 = LoRaWAN R1) */
        static const char *mt[8] = { "JR", "JA", "U", "D", "CU", "CD", "RJ", "P" };
        uint8_t m = b[0] >> 5;
        if ((b[0] & 3) != 0) {
            snprintf(s, sizeof s, "? %02x len%u %d", b[0], in->len, in->rssi_dbm);
        } else if (m == 0 && in->len >= 23) {          /* join request */
            snprintf(s, sizeof s, "JR dev..%02x%02x%02x %d", b[11], b[10], b[9], in->rssi_dbm);
            outf("lorawan join_request join_eui=%02x%02x%02x%02x%02x%02x%02x%02x "
                 "dev_eui=%02x%02x%02x%02x%02x%02x%02x%02x nonce=%04x\n",
                 b[8], b[7], b[6], b[5], b[4], b[3], b[2], b[1],
                 b[16], b[15], b[14], b[13], b[12], b[11], b[10], b[9], b[17] | (b[18] << 8));
        } else if ((m >= 2 && m <= 5) && in->len >= 12) { /* data: DevAddr FCtrl FCnt [FOpts] [FPort] */
            uint32_t addr = le32(b + 1);
            uint16_t fcnt = (uint16_t)(b[6] | (b[7] << 8));
            uint8_t fol = b[5] & 0x0F;
            int port = (8 + fol < in->len - 4) ? b[8 + fol] : -1;
            snprintf(s, sizeof s, "%s %08lx %u %d", mt[m], (unsigned long)addr, fcnt, in->rssi_dbm);
            outf("lorawan type=%s dev_addr=%08lx fcnt=%u fctrl=%02x fopts=%u port=%d\n",
                 mt[m], (unsigned long)addr, fcnt, b[5], fol, port);
        } else {
            snprintf(s, sizeof s, "%s len%u %d", mt[m], in->len, in->rssi_dbm);
        }
    } else if (proto == P_OURS && in->len >= 4) {
        static const char *ty[6] = { "?", "PING", "PONG", "DATA", "CFG", "ACK" };
        snprintf(s, sizeof s, "%u>%u %s #%u %d", b[1], b[0], b[3] < 6 ? ty[b[3]] : "?", b[2], in->rssi_dbm);
    } else {
        snprintf(s, sizeof s, "len%u %d", in->len, in->rssi_dbm);
    }
    add_line(s);
}

/* ---------------------------------------------------------------- spectrum */

#define NPTS 128
#define F0   902200000UL
#define STEP 200000UL
#define DB_TOP (-55)
#define DB_BOT (-125)
static int8_t cur[NPTS], peak[NPTS];

static void sweep(void)
{
    lf_lora_cfg c = views[V_SPECTRUM].cfg;
    for (int i = 0; i < NPTS; i++) {
        c.freq_hz = F0 + STEP * (uint32_t)i;
        lf_radio_retune(&c);                     /* standby, new frequency */
        lf_radio_write(REG_OP_MODE, MODE_LONG_RANGE | MODE_RX_CONTINUOUS);
        for (volatile uint32_t k = 0; k < 6000; k++) { }   /* ~1 ms to settle */
        int16_t r = lf_radio_rssi_now();
        if (r < -127) r = -127;
        if (r > 0) r = 0;
        cur[i] = (int8_t)r;
        if (r > peak[i]) peak[i] = (int8_t)r;
        else if (peak[i] > DB_BOT) peak[i]--;  /* the peak falls ~1 dB a sweep */
    }
}

static int y_of(int db)
{
    if (db > DB_TOP) db = DB_TOP;
    if (db < DB_BOT) db = DB_BOT;
    return 55 - (db - DB_BOT) * 46 / (DB_TOP - DB_BOT);
}

static void draw_spectrum(void)
{
    char s[24];
    int best = 0;
    for (int i = 1; i < NPTS; i++) if (peak[i] > peak[best]) best = i;
    uint32_t f = F0 + STEP * (uint32_t)best;
    oled_clear();
    snprintf(s, sizeof s, "pk %lu.%lu %d", (unsigned long)(f / 1000000), (unsigned long)(f / 100000 % 10), peak[best]);
    oled_text(0, 0, s, 1);
    if (paused) oled_text(110, 0, "||", 1);
    for (int x = 0; x < NPTS; x++) {
        int y = y_of(cur[x]);
        for (int yy = y; yy <= 55; yy++) oled_pixel(x, yy, 1);
        oled_pixel(x, y_of(peak[x]), 1);
    }
    for (int x = 4; x < NPTS; x += 25) oled_pixel(x, 56, 1);   /* 903, 908, ... MHz */
    oled_text(0, 57, "902", 1);
    oled_text(56, 57, "915", 1);
    oled_text(110, 57, "928", 1);
    oled_show();
}

/* ---------------------------------------------------------------- listening */

static uint8_t hunt;                            /* LoRaWAN: channel*4 + (sf-7) */
static uint16_t act[8];                         /* CAD detections per channel */

static void draw_listen(void)
{
    char s[24];
    const lf_lora_cfg *c = &views[view].cfg;
    oled_clear();
    if (view == V_LORAWAN)
        snprintf(s, sizeof s, "%s 903.9-905.3", views[view].name);
    else
        snprintf(s, sizeof s, "%s %lu.%03lu", views[view].name, (unsigned long)(c->freq_hz / 1000000),
                 (unsigned long)(c->freq_hz / 1000 % 1000));
    oled_text(0, 0, s, 1);
    if (view == V_LORAWAN) snprintf(s, sizeof s, "SF7-10 pk %u bad %u", n_pkts, n_bad);
    else snprintf(s, sizeof s, "SF%u pk %u bad %u", c->sf, n_pkts, n_bad);
    oled_text(0, 9, s, 1);
    oled_hline(0, 127, 18);
    for (int i = 0; i < LINES; i++) oled_text(0, 20 + 7 * i, lines[i], 1);
    if (paused) strcpy(status, "paused");
    else if (view == V_LORAWAN)
        snprintf(status, sizeof status, "%u %u %u %u %u %u %u %u", act[0] % 10, act[1] % 10, act[2] % 10,
                 act[3] % 10, act[4] % 10, act[5] % 10, act[6] % 10, act[7] % 10);
    else if (n_pkts) snprintf(status, sizeof status, "last %lus ago", (unsigned long)((lf_hal_millis() - last_pkt_ms) / 1000));
    else strcpy(status, "listening...");
    oled_text(0, 57, status, 1);
    oled_show();
}

static void enter(uint8_t v)
{
    view = v;
    paused = 0;
    memset(lines, 0, sizeof lines);
    n_pkts = n_bad = 0;
    memset(act, 0, sizeof act);
    memset(peak, DB_BOT, sizeof peak);
    hunt = 0;
    lf_radio_lora(&views[v].cfg);
    if (v != V_SPECTRUM && v != V_LORAWAN) lf_radio_rx_start();
    outf("view %s\n", views[v].name);
}

/* One LoRaWAN hunt step: CAD on the next channel/SF; on a detection,
 * receive there until a header turns up (or doesn't) and the packet ends. */
static void lorawan_step(void)
{
    static uint8_t buf[256];
    lf_lora_cfg c = views[V_LORAWAN].cfg;
    uint8_t ch = hunt >> 2;
    c.sf = (uint8_t)(7 + (hunt & 3));
    c.freq_hz = 903900000UL + 200000UL * ch;
    hunt = (uint8_t)((hunt + 1) & 31);
    lf_radio_retune(&c);
    if (lf_radio_cad() != 1) return;
    act[ch]++;
    lf_radio_rx_start();
    {
        uint32_t ts_us = (uint32_t)(1024u << (c.sf - 7));          /* 125 kHz */
        uint32_t t0 = lf_hal_millis(), hdr_ms = 24 * ts_us / 1000 + 5, all_ms = 300 * ts_us / 1000 + 50;
        lf_rx_info in;
        for (;;) {
            uint32_t dt = lf_hal_millis() - t0;
            uint8_t f = lf_radio_read(REG_IRQ_FLAGS);
            if (f & IRQ_RX_DONE) {
                if (lf_radio_rx_poll(buf, sizeof buf - 1, &in) >= 0) decode(P_LORAWAN, buf, &in, &c);
                return;
            }
            if (!(f & IRQ_VALID_HEADER) && dt > hdr_ms) return;     /* a false alarm */
            if (dt > all_ms) return;
        }
    }
}

int main(void)
{
    static uint8_t buf[256];
    uint32_t last_draw = 0;
    board_init();
    usb_init();
    buttons_init();
    lf_i2c_begin();
    have_oled = oled_init(OLED_ADDR) == 0;
    if (have_oled) {
        oled_text(0, 0, "lora-feathers", 1);
        oled_text(0, 12, "scan", 2);
        oled_text(0, 32, "listen only", 1);
        oled_text(0, 44, "A: next view", 1);
        oled_show();
    }
    if (lf_radio_begin() != SX1276_VERSION) {
        if (have_oled) { oled_clear(); oled_text(0, 0, "RADIO NOT FOUND", 1); oled_show(); }
        for (;;) { outf("err radio not found\n"); lf_hal_delay_ms(1000); }
    }
    lf_hal_delay_ms(1200);
    enter(V_SPECTRUM);

    for (;;) {
        char b = buttons_poll();
        if (b == 'A') { enter((uint8_t)((view + 1) % V_COUNT)); last_draw = 0; }
        else if (b == 'B') {
            if (view == V_SPECTRUM) memset(peak, DB_BOT, sizeof peak);
            else { memset(lines, 0, sizeof lines); n_pkts = n_bad = 0; memset(act, 0, sizeof act); }
            last_draw = 0;
        } else if (b == 'C') { paused = !paused; last_draw = 0; }

        if (view == V_SPECTRUM) {
            if (!paused) sweep();
            if (have_oled) draw_spectrum();
            continue;
        }
        if (!paused) {
            if (view == V_LORAWAN) {
                uint16_t before = n_pkts;
                lorawan_step();
                if (n_pkts != before) last_draw = 0;
            } else {
                lf_rx_info in;
                if (lf_radio_rx_poll(buf, sizeof buf - 1, &in) >= 0) {
                    decode(views[view].proto, buf, &in, &views[view].cfg);
                    last_draw = 0;
                }
            }
        }
        if (have_oled && (!last_draw || lf_hal_millis() - last_draw > 1000)) {
            draw_listen();
            last_draw = lf_hal_millis() | 1;
        }
    }
}
