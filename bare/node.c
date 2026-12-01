/* node, bare metal: the same program as sketches/node, with our own USB
 * serial instead of the Arduino core, so tools/link.py drives it unchanged.
 *
 * Always listening; answers PINGs, follows CFG, falls back to the defaults
 * to SF12 / 17 dBm after LF_REVERT_MS of silence on non-default settings
 * (see lf_proto.h). Commands, one per line:
 *   ping <count> <interval_ms> [len] | send <text> | cfg <sf> <bw> <cr> <dbm>
 *   rcfg <sf> <bw> <cr> <dbm> | info
 * Output lines are "<word> key=value ...". Formatting uses the C library's
 * snprintf (newlib-nano / avr-libc), without floats. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "board.h"
#include "usb_cdc.h"
#include "../lib/lf_radio/src/lf_radio.h"
#include "../lib/lf_radio/src/lf_hal.h"
#include "../lib/lf_radio/src/lf_proto.h"

#if defined(__arm__)
#define BOARD_NAME "m0"
#else
#define BOARD_NAME "32u4"
#endif

static const lf_lora_cfg cfg_default = LF_LORA_DEFAULT;
static lf_lora_cfg cfg = LF_LORA_DEFAULT;
static uint32_t last_heard;
static uint16_t vbat_mv;                        /* read every 10 s (32u4) */
static uint8_t seq, cfg_ack_seq;
static char line[72];
static uint8_t line_len;

/* ---------------------------------------------------------------- output */

static void out(const char *s) { usb_cdc_write(s); }

static void outf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
#include <stdarg.h>
static void outf(const char *fmt, ...)
{
    char b[96];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    out(b);
}

/* SNR in quarter dB as "9.25" / "-7.50" */
static const char *snr_str(int8_t q4, char *b)
{
    int v = q4 * 25;                            /* hundredths */
    snprintf(b, 10, "%s%d.%02d", v < 0 ? "-" : "", abs(v) / 100, abs(v) % 100);
    return b;
}

static int is_default(void)
{
    return cfg.sf == cfg_default.sf && cfg.bw == cfg_default.bw &&
           cfg.cr == cfg_default.cr && cfg.tx_dbm == cfg_default.tx_dbm;
}

static int is_fallback(void)
{
    return cfg.sf == LF_FALLBACK_SF && cfg.bw == cfg_default.bw &&
           cfg.cr == cfg_default.cr && cfg.tx_dbm == LF_FALLBACK_DBM;
}

static void print_cfg(void)
{
    outf("cfg board=" BOARD_NAME " id=%d frf=0x%lX sf=%u bw=%u cr=%u dbm=%d\n",
         LF_MY_ID, (unsigned long)lf_radio_frf(), cfg.sf, cfg.bw, cfg.cr, cfg.tx_dbm);
}

/* ---------------------------------------------------------------- radio */

static void apply(const lf_lora_cfg *c)
{
    cfg = *c;
    lf_radio_lora(&cfg);
    lf_radio_rx_start();
    print_cfg();
}

static uint32_t send_pkt(uint8_t type, uint8_t s, const uint8_t *pl, uint8_t n)
{
    uint8_t b[64];
    uint32_t air;
    if (n > sizeof b - LF_HDR) n = sizeof b - LF_HDR;
    b[0] = LF_PEER_ID; b[1] = LF_MY_ID; b[2] = s; b[3] = type;
    for (uint8_t i = 0; i < n; i++) b[LF_HDR + i] = pl[i];
    board_led(1);
    air = lf_radio_send(b, (uint8_t)(LF_HDR + n));
    board_led(0);
    lf_radio_rx_start();
    return air;
}

typedef struct { uint8_t type, seq; int16_t rssi, far_rssi; int8_t snr, far_snr; } rx_event;

/* Poll once; handle and print what arrived. Returns the packet type (0: none). */
static uint8_t poll_radio(rx_event *ev)
{
    uint8_t b[64];
    char s1[10], s2[10];
    lf_rx_info in;
    lf_radio_noise_poll();
    if (lf_radio_rx_poll(b, sizeof b, &in) < 0) return 0;
    if (!in.crc_ok || !in.crc_present) {
        outf("rx crc=bad len=%u rssi=%d\n", in.len, in.rssi_dbm);
        return 0;
    }
    if (in.len < LF_HDR || (b[0] != LF_MY_ID && b[0] != LF_BROADCAST)) {
        outf("rx foreign len=%u rssi=%d\n", in.len, in.rssi_dbm);
        return 0;
    }
    uint8_t type = b[3];
    uint32_t pong_air = 0;
    last_heard = lf_hal_millis();
    if (type == LF_PING) {                      /* answer first, print after */
        int16_t nf = lf_radio_noise();
        uint8_t pl[6] = { (uint8_t)in.rssi_dbm, (uint8_t)(in.rssi_dbm >> 8), (uint8_t)in.snr_q4,
                          (uint8_t)(nf ? -nf : 0), (uint8_t)vbat_mv, (uint8_t)(vbat_mv >> 8) };
        pong_air = send_pkt(LF_PONG, b[2], pl, 6);
    } else if (type == LF_CFG && in.len >= LF_HDR + 4) {
        send_pkt(LF_CFG_ACK, b[2], 0, 0);
    }
    outf("rx type=%u src=%u seq=%u len=%u rssi=%d snr=%s nf=%d", type, b[1], b[2], in.len,
         in.rssi_dbm, snr_str(in.snr_q4, s1), lf_radio_noise());
    if (type == LF_PING && in.len >= LF_HDR + 10 && b[LF_HDR + 4] == LF_STATE_MAGIC) {
        const uint8_t *st = b + LF_HDR + 5;
        outf(" h_rssi=%d h_snr=%s batt=%u mark=%u", (int16_t)(st[0] | (st[1] << 8)),
             snr_str((int8_t)st[2], s2), st[3], st[4]);
        if (in.len >= LF_HDR + 11 && st[5]) outf(" h_nf=%d", -(int)st[5]);
    }
    if (type == LF_DATA) {
        out(" text=");
        for (uint8_t i = LF_HDR; i < in.len; i++) usb_cdc_putc(b[i] >= 32 && b[i] < 127 ? b[i] : '.');
    }
    out("\n");
    if (type == LF_PING) {
        outf("tx type=2 seq=%u air=%lu\n", b[2], (unsigned long)pong_air);
    } else if (type == LF_CFG && in.len >= LF_HDR + 4) {
        lf_lora_cfg c = cfg;
        c.sf = b[4]; c.bw = b[5]; c.cr = b[6]; c.tx_dbm = (int8_t)b[7];
        if (c.sf >= 7 && c.sf <= 12 && c.bw <= LF_BW_500K && c.cr >= 1 && c.cr <= 4) {
            apply(&c);
            last_heard = lf_hal_millis();
        }
    } else if (type == LF_CFG_ACK) {
        cfg_ack_seq = b[2];
    } else if (type == LF_PONG && in.len >= LF_HDR + 3 && ev) {
        ev->seq = b[2];
        ev->rssi = in.rssi_dbm;
        ev->snr = in.snr_q4;
        ev->far_rssi = (int16_t)(b[4] | (b[5] << 8));
        ev->far_snr = (int8_t)b[6];
    }
    if (ev) ev->type = type;
    return type;
}

/* ---------------------------------------------------------------- commands */

static void do_ping(unsigned count, unsigned interval, unsigned len)
{
    uint8_t pl[60];
    unsigned got = 0;
    char s1[10], s2[10];
    if (len < LF_HDR + 4) len = LF_HDR + 4;
    if (len > LF_HDR + sizeof pl) len = LF_HDR + sizeof pl;
    for (uint8_t i = 0; i < sizeof pl; i++) pl[i] = i;

    for (unsigned k = 0; k < count; k++) {
        uint32_t t0 = lf_hal_millis(), air, timeout;
        uint8_t s = ++seq;
        pl[0] = (uint8_t)t0; pl[1] = (uint8_t)(t0 >> 8); pl[2] = (uint8_t)(t0 >> 16); pl[3] = (uint8_t)(t0 >> 24);
        air = send_pkt(LF_PING, s, pl, (uint8_t)(len - LF_HDR));
        timeout = 3 * air + 200;
        for (;;) {
            rx_event ev = { 0, 0, 0, 0, 0, 0 };
            if (poll_radio(&ev) == LF_PONG && ev.seq == s) {
                got++;
                outf("pong seq=%u rtt=%lu air=%lu rssi=%d snr=%s far_rssi=%d far_snr=%s\n",
                     s, (unsigned long)(lf_hal_millis() - t0), (unsigned long)air,
                     ev.rssi, snr_str(ev.snr, s1), ev.far_rssi, snr_str(ev.far_snr, s2));
                break;
            }
            if (lf_hal_millis() - t0 > air + timeout) {
                outf("lost seq=%u\n", s);
                break;
            }
        }
        while (lf_hal_millis() - t0 < interval) poll_radio(0);
    }
    outf("done sent=%u got=%u\n", count, got);
}

static int parse_cfg(const char *arg, lf_lora_cfg *c)
{
    int sf = c->sf, bw = c->bw, cr = c->cr, dbm = c->tx_dbm;
    sscanf(arg, "%d %d %d %d", &sf, &bw, &cr, &dbm);
    if (sf < 7 || sf > 12 || bw < 0 || bw > LF_BW_500K || cr < 1 || cr > 4) return -1;
    c->sf = (uint8_t)sf; c->bw = (uint8_t)bw; c->cr = (uint8_t)cr; c->tx_dbm = (int8_t)dbm;
    return 0;
}

static void command(char *c)
{
    char *arg = strchr(c, ' ');
    if (arg) *arg++ = 0; else arg = c + strlen(c);

    if (!strcmp(c, "ping")) {
        unsigned n = 10, iv = 1000, len = 16;
        sscanf(arg, "%u %u %u", &n, &iv, &len);
        do_ping(n, iv, len);
    } else if (!strcmp(c, "send")) {
        uint32_t air = send_pkt(LF_DATA, ++seq, (const uint8_t *)arg, (uint8_t)strlen(arg));
        outf("tx type=3 seq=%u air=%lu\n", seq, (unsigned long)air);
    } else if (!strcmp(c, "cfg")) {
        lf_lora_cfg n = cfg;
        if (parse_cfg(arg, &n)) { out("err bad cfg\n"); return; }
        apply(&n);
    } else if (!strcmp(c, "rcfg")) {
        lf_lora_cfg n = cfg;
        uint8_t pl[4], s;
        if (parse_cfg(arg, &n)) { out("err bad cfg\n"); return; }
        if (!++seq) ++seq;
        s = seq;
        pl[0] = n.sf; pl[1] = n.bw; pl[2] = n.cr; pl[3] = (uint8_t)n.tx_dbm;
        for (uint8_t tries = 0; tries < 3 && cfg_ack_seq != s; tries++) {
            uint32_t t0 = lf_hal_millis(), air = send_pkt(LF_CFG, s, pl, 4);
            while (cfg_ack_seq != s && lf_hal_millis() - t0 < 3 * air + 300) poll_radio(0);
        }
        if (cfg_ack_seq != s) { out("err rcfg no ack\n"); return; }
        apply(&n);
    } else if (!strcmp(c, "info") || !*c) {
        print_cfg();
        outf("info vbat=%u nf=%d\n", board_vbat_mv(), lf_radio_noise());
    } else {
        out("err commands: ping n ms [len] | send text | cfg|rcfg sf bw cr dbm | info\n");
    }
}

int main(void)
{
    uint32_t beat = 0;
    board_init();
    usb_init();
    if (lf_radio_begin() != SX1276_VERSION) {
        for (;;) {
            out("err radio not found\n");
            board_led(1); lf_hal_delay_ms(100); board_led(0); lf_hal_delay_ms(900);
        }
    }
    apply(&cfg_default);
    for (;;) {
        static uint32_t vbat_t;
        int ch;
        if (!vbat_t || lf_hal_millis() - vbat_t > 10000) {
            vbat_t = lf_hal_millis() | 1;
            vbat_mv = board_vbat_mv();
        }
        poll_radio(0);
        if (!is_default() && !is_fallback() && lf_hal_millis() - last_heard > LF_REVERT_MS) {
            lf_lora_cfg c = cfg_default;
            c.sf = LF_FALLBACK_SF; c.tx_dbm = LF_FALLBACK_DBM;
            out("note falling back to SF12 17 dBm (nothing heard)\n");
            apply(&c);
            last_heard = lf_hal_millis();
        }
        while ((ch = usb_cdc_getc()) >= 0) {
            if (ch == '\r' || ch == '\n') {
                if (line_len) { line[line_len] = 0; command(line); line_len = 0; }
            } else if (line_len < sizeof line - 1) {
                line[line_len++] = (char)ch;
            }
        }
        if (lf_hal_millis() - beat > 4000) {
            beat = lf_hal_millis();
            board_led(1); lf_hal_delay_ms(15); board_led(0);
        }
    }
}
