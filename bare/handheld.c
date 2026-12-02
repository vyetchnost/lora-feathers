/* The handheld, bare metal: sketches/handheld without the Arduino core.
 * Feather M0 + 128x64 OLED FeatherWing (SH1107) + LC709203F fuel gauge,
 * on its LiPo, pinging the base station (the 32u4 running `node`).
 *
 *   A  spreading factor up: 7, 9, 11, 12; hold A to go back down
 *   B  power up: 2, 5, 10, 17 dBm; hold B to go back down
 *   C  drop a numbered marker (shows in the base station's log)
 *
 * Same behaviour and the same packets as the sketch; the layers under it
 * are ours: clocks and the tick (m0/board.c), SPI (lf_hal_samd21.c), I2C
 * on SERCOM3 (lf_hal_i2c_samd21.c), the buttons straight from PORT, and
 * the USB serial port (m0/usb_samd21.c), which prints the same debug lines
 * when plugged in and keeps `make flash` hands-off. On battery nobody
 * reads the port and the lines are dropped.
 *
 * Every ping is logged to the M0's flash (m0/flashlog.c) with both ends'
 * view of the link, both noise floors and both batteries, so a walk needs
 * no Pi: `tools/link.py dump` downloads it afterwards. Over USB the
 * handheld takes `log info`, `log dump` and `log clear`. */
#include <stdint.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include "board.h"
#include "usb_cdc.h"
#include "../lib/lf_radio/src/lf_radio.h"
#include "../lib/lf_radio/src/lf_hal.h"
#include "../lib/lf_radio/src/lf_proto.h"
#include "../lib/lf_radio/src/lf_i2c.h"
#include "../lib/lf_radio/src/sh1107.h"
#include "../lib/lf_radio/src/lc709203f.h"
#include "../lib/lf_radio/src/samd21_regs.h"
#include "flashlog.h"

#if !defined(__arm__)
#error "handheld is for the Feather M0 (needs the RAM for the 1 KB framebuffer)"
#endif

/* FeatherWing buttons: A = D9 = PA07, B = D6 = PA20, C = D5 = PA15 */
#define BTN_A 7
#define BTN_B 20
#define BTN_C 15
#define OLED_ADDR 0x3C

static void outf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void outf(const char *fmt, ...)
{
    char b[80];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    usb_cdc_write(b);
}

static void buttons_init(void)
{
    static const uint8_t pins[3] = { BTN_A, BTN_B, BTN_C };
    for (int i = 0; i < 3; i++) {
        PORT_DIRCLR(0) = 1u << pins[i];
        PORT_OUTSET(0) = 1u << pins[i];         /* with PULLEN: pull-up */
        PORT_PINCFG(0, pins[i]) = PINCFG_INEN | PINCFG_PULLEN;
    }
}

static const lf_lora_cfg cfg_default = LF_LORA_DEFAULT;
static lf_lora_cfg cfg = LF_LORA_DEFAULT;
static const uint8_t sf_steps[] = { 7, 9, 11, 12 };
static const int8_t dbm_steps[] = { 2, 5, 10, 17 };   /* 5: the default */

static uint8_t seq, mark, have_oled, have_gauge;
static int8_t gauge_rc; static uint8_t gauge_err;    /* why the gauge failed */
static uint32_t last_pong_ms;
static uint8_t trying_default;                  /* lost: a turn on the defaults */

/* last result */
static int16_t here_rssi = 0, there_rssi = 0;
static int8_t here_snr = 0, there_snr = 0;
static uint8_t base_nf;                         /* -dBm, from the PONG; 0 unknown */
static uint16_t base_mv;                        /* base battery, mV; 0 unknown */
static uint32_t last_rtt, last_air;
static uint8_t ok_bits[20], ok_pos, ok_n;       /* rolling window of results */

/* battery */
static uint16_t batt_mv, batt_pm;               /* mV, 0.1 % */
static uint32_t est_t0; static uint16_t est_pm0;/* start of the discharge estimate */
static char status[26] = "starting";
#define STATUS_MS 5000

/* SNR in quarter dB as "+9.2" (no float printf in the M0's newlib-nano). */
static const char *snr_str(int8_t q4, char *out)
{
    int t = q4 * 10 / 4;                        /* tenths of a dB */
    snprintf(out, 8, "%c%d.%d", t < 0 ? '-' : '+', (t < 0 ? -t : t) / 10, (t < 0 ? -t : t) % 10);
    return out;
}

static void buttons_poll(void);

static void set_status(const char *s) { strncpy(status, s, sizeof status - 1); }

static int window_ok(void)
{
    int n = 0;
    for (int i = 0; i < ok_n; i++) n += ok_bits[i];
    return n;
}

static void record(int ok)
{
    ok_bits[ok_pos] = (uint8_t)ok;
    ok_pos = (uint8_t)((ok_pos + 1) % 20);
    if (ok_n < 20) ok_n++;
}

static void read_battery(void)
{
    if (!have_gauge) return;
    gauge_mv(&batt_mv);
    gauge_permille(&batt_pm);
    if (est_t0 == 0 || batt_pm > est_pm0) {    /* (re)start when charging or first time */
        est_t0 = lf_hal_millis();
        est_pm0 = batt_pm;
    }
}

/* Minutes left from the discharge rate since est_t0, -1 until there's
 * at least 10 minutes and 1 % of data. */
static long minutes_left(void)
{
    uint32_t dt = lf_hal_millis() - est_t0;
    if (dt < 600000UL || est_pm0 < batt_pm + 10) return -1;
    return (long)((uint64_t)batt_pm * dt / (est_pm0 - batt_pm) / 60000UL);
}

static void draw(void)
{
    char s[32];
    if (!have_oled) return;
    oled_clear();
    /* big: what this board hears */
    if (ok_n && ok_bits[(ok_pos + 19) % 20]) snprintf(s, sizeof s, "%d", here_rssi);
    else snprintf(s, sizeof s, "---");
    int x = oled_text(0, 0, s, 2);
    oled_text(x + 2, 8, "dBm", 1);
    snprintf(s, sizeof s, "SF%u", cfg.sf);  oled_text(98, 0, s, 1);
    snprintf(s, sizeof s, "%ddB", cfg.tx_dbm); oled_text(98, 8, s, 1);

    char sn[8];
    snprintf(s, sizeof s, "snr %s  ok %d/%d", snr_str(here_snr, sn), window_ok(), ok_n);
    oled_text(0, 18, s, 1);
    if (base_mv) snprintf(s, sizeof s, "base %d %s %u.%02uV", there_rssi, snr_str(there_snr, sn),
                          base_mv / 1000, (base_mv % 1000) / 10);
    else snprintf(s, sizeof s, "base %d dBm %s", there_rssi, snr_str(there_snr, sn));
    oled_text(0, 27, s, 1);
    snprintf(s, sizeof s, "rtt %lu nf %d #%u", (unsigned long)last_rtt, lf_radio_noise(), seq);
    oled_text(0, 36, s, 1);
    oled_hline(0, 127, 45);
    if (have_gauge) {
        long m = minutes_left();
        if (m < 0) snprintf(s, sizeof s, "bat %u.%u%% %u.%02uV", batt_pm / 10, batt_pm % 10,
                            batt_mv / 1000, (batt_mv % 1000) / 10);
        else snprintf(s, sizeof s, "bat %u%% %u.%02uV %ldh%02ld", batt_pm / 10, batt_mv / 1000,
                      (batt_mv % 1000) / 10, m / 60, m % 60);
    } else {
        snprintf(s, sizeof s, "no gauge: step %d err %u", -gauge_rc, gauge_err);
    }
    oled_text(0, 47, s, 1);
    /* A message shows for STATUS_MS, then the log count is back; "lost"
     * and "no reply" stay until a PONG clears them. Messages written
     * straight into status[] are caught by comparing with the last one. */
    {
        static char shown[sizeof status];
        static uint32_t since;
        if (strcmp(shown, status)) { strcpy(shown, status); since = lf_hal_millis(); }
        if (status[0] && strncmp(status, "lost", 4) && strncmp(status, "no reply", 8) &&
            lf_hal_millis() - since > STATUS_MS)
            status[0] = shown[0] = 0;
    }
    if (status[0]) oled_text(0, 56, status, 1);
    else {
        if (flog_count() >= flog_capacity()) snprintf(s, sizeof s, "log rolling %u", flog_count());
        else snprintf(s, sizeof s, "log %u/%u", flog_count(), flog_capacity());
        oled_text(0, 56, s, 1);
    }
    oled_show();
}

static uint32_t send_pkt(uint8_t type, uint8_t s, const uint8_t *pl, uint8_t n)
{
    uint8_t buf[32];
    uint32_t air;
    buf[0] = LF_PEER_ID; buf[1] = LF_MY_ID; buf[2] = s; buf[3] = type;
    memcpy(buf + LF_HDR, pl, n);
    board_led(1);
    air = lf_radio_send(buf, (uint8_t)(LF_HDR + n));
    board_led(0);
    lf_radio_rx_start();
    return air;
}

/* Wait for a reply of `type` with seq `s`; copies its payload. -1 on timeout. */
static int wait_reply(uint8_t type, uint8_t s, uint32_t timeout, uint8_t *pl, lf_rx_info *info)
{
    uint32_t t0 = lf_hal_millis();
    uint8_t b[32];
    while (lf_hal_millis() - t0 < timeout) {
        buttons_poll();
        lf_radio_noise_poll();
        if (lf_radio_rx_poll(b, sizeof b, info) < 0) continue;
        if (!info->crc_ok || info->len < LF_HDR || b[0] != LF_MY_ID) continue;
        if (b[3] == type && b[2] == s) {
            memcpy(pl, b + LF_HDR, info->len - LF_HDR);
            return info->len - LF_HDR;
        }
    }
    return -1;
}

static void apply(const lf_lora_cfg *c)
{
    cfg = *c;
    lf_radio_lora(&cfg);
    lf_radio_rx_start();
}

/* Change both ends: CFG to the base with the old settings, then ours. */
static void change_cfg(uint8_t sf, int8_t dbm)
{
    uint8_t pl[4] = { sf, cfg.bw, cfg.cr, (uint8_t)dbm }, ack[8];
    lf_rx_info info;
    if (!++seq) ++seq;
    set_status("setting base...");
    draw();
    for (int tries = 0; tries < 3; tries++) {
        uint32_t air = send_pkt(LF_CFG, seq, pl, 4);
        if (wait_reply(LF_CFG_ACK, seq, 3 * air + 300, ack, &info) >= 0) {
            lf_lora_cfg c = cfg;
            c.sf = sf; c.tx_dbm = dbm;
            apply(&c);
            ok_n = ok_pos = 0;                  /* fresh window per setting */
            last_pong_ms = lf_hal_millis();
            snprintf(status, sizeof status, "SF%u %ddBm set", sf, dbm);
            outf("cfg sf=%u dbm=%d\n", sf, dbm);
            return;
        }
    }
    set_status("base didn't answer");
}

static void log_ping(uint8_t s, int ok)
{
    flog_rec r;
    memset(&r, 0, sizeof r);
    r.t_ms = lf_hal_millis();
    r.seq = s;
    r.flags = (uint8_t)((ok ? FLOG_OK : 0) | (cfg.sf << 4));
    r.dbm = cfg.tx_dbm;
    if (ok) {
        r.hand_rssi = (uint8_t)-here_rssi;
        r.hand_snr = here_snr;
        r.base_rssi = (uint8_t)-there_rssi;
        r.base_snr = there_snr;
        r.base_nf = base_nf;
        r.base_v20 = (uint8_t)(base_mv / 20);
    }
    r.hand_nf = (uint8_t)(lf_radio_noise() ? -lf_radio_noise() : 0);
    r.batt = (uint8_t)(have_gauge ? batt_pm / 10 : 0xFF);
    r.mark = mark;
    flog_add(&r);
}

static void ping_once(void)
{
    uint8_t pl[16], reply[8];
    lf_rx_info info;
    uint32_t t0 = lf_hal_millis(), air;
    int n;
    if (!++seq) ++seq;
    pl[0] = (uint8_t)t0; pl[1] = (uint8_t)(t0 >> 8); pl[2] = (uint8_t)(t0 >> 16); pl[3] = (uint8_t)(t0 >> 24);
    pl[4] = LF_STATE_MAGIC;
    pl[5] = (uint8_t)here_rssi; pl[6] = (uint8_t)(here_rssi >> 8);
    pl[7] = (uint8_t)here_snr;
    pl[8] = (uint8_t)(have_gauge ? batt_pm / 10 : 0xFF);
    pl[9] = mark;
    pl[10] = (uint8_t)(lf_radio_noise() ? -lf_radio_noise() : 0);
    air = send_pkt(LF_PING, seq, pl, 11);
    last_air = air;
    n = wait_reply(LF_PONG, seq, 3 * air + 200, reply, &info);
    if (n >= 3) {
        last_rtt = lf_hal_millis() - t0;
        here_rssi = info.rssi_dbm;
        here_snr = info.snr_q4;
        there_rssi = (int16_t)(reply[0] | (reply[1] << 8));
        there_snr = (int8_t)reply[2];
        if (n >= 6) {                           /* the base's noise floor and battery */
            base_nf = reply[3];
            base_mv = (uint16_t)(reply[4] | (reply[5] << 8));
        }
        last_pong_ms = lf_hal_millis();
        trying_default = 0;
        record(1);
        log_ping(seq, 1);
        if (!strncmp(status, "no reply", 8) || !strncmp(status, "starting", 8) ||
            !strncmp(status, "lost", 4)) set_status("");
        outf("pong seq=%u rtt=%lu rssi=%d far_rssi=%d\n", seq,
             (unsigned long)last_rtt, here_rssi, there_rssi);
    } else {
        record(0);
        log_ping(seq, 0);
        set_status("no reply");
        outf("lost seq=%u\n", seq);
    }
}

/* Commands over USB, one per line: log info | log dump | log clear.
 * A dump is one line per record, raw values in flog_rec order after the
 * record's index (tools/link.py dump turns them into a CSV):
 *   r <i> <t_ms> <seq> <flags> <dbm> <hand_rssi> <hand_snr> <base_rssi>
 *     <base_snr> <hand_nf> <base_nf> <batt> <mark> <base_v20>
 * then "log end n=<records> now=<ms>" (now lets the host put clock times
 * on the running session). */
static void command(const char *c)
{
    if (!strcmp(c, "log info")) {
        outf("log n=%u cap=%u rolling=%u\n", flog_count(), flog_capacity(),
             flog_count() >= flog_capacity());
    } else if (!strcmp(c, "log dump")) {
        uint16_t n = flog_count(), got = 0;
        flog_flush();
        for (uint16_t i = 0; i < n; i++) {
            const flog_rec *r = flog_get(i);
            if (!r || r->flags == 0xFF) continue;
            outf("r %u %lu %u %u %d %u %d %u %d %u %u %u %u %u\n", i, (unsigned long)r->t_ms,
                 r->seq, r->flags, r->dbm, r->hand_rssi, r->hand_snr, r->base_rssi,
                 r->base_snr, r->hand_nf, r->base_nf, r->batt, r->mark, r->base_v20);
            got++;
        }
        outf("log end n=%u now=%lu\n", got, (unsigned long)lf_hal_millis());
    } else if (!strcmp(c, "log clear")) {
        set_status("clearing log...");
        draw();
        flog_clear();
        set_status("log cleared");
        outf("log cleared n=%u\n", flog_count());
    } else {
        outf("err commands: log info | log dump | log clear\n");
    }
}

static void usb_poll(void)
{
    static char line[24];
    static uint8_t len;
    int ch;
    while ((ch = usb_cdc_getc()) >= 0) {
        if (ch == '\r' || ch == '\n') {
            if (len) { line[len] = 0; command(line); len = 0; }
        } else if (len < sizeof line - 1) {
            line[len++] = (char)ch;
        }
    }
}

enum { ACT_NONE, ACT_SF_UP, ACT_SF_DOWN, ACT_DBM_UP, ACT_DBM_DOWN, ACT_MARK };
#define LONG_MS 700

typedef struct {
    uint8_t pin, short_act, long_act;
    uint8_t down, long_fired;
    uint32_t t;
} button;

static button btns[3] = {
    { BTN_A, ACT_SF_UP,  ACT_SF_DOWN,  0, 0, 0 },
    { BTN_B, ACT_DBM_UP, ACT_DBM_DOWN, 0, 0, 0 },
    { BTN_C, ACT_MARK,   ACT_MARK,     0, 0, 0 },
};
static uint8_t pending;                         /* one queued action */

/* Short press: action on release. Long press: action once, at LONG_MS,
 * while still held. Called from the main loop and from every wait. */
static void buttons_poll(void)
{
    for (uint8_t i = 0; i < 3; i++) {
        button *b = &btns[i];
        int now = !((PORT_IN(0) >> b->pin) & 1);
        if (now && !b->down) {
            b->down = 1; b->long_fired = 0; b->t = lf_hal_millis();
        } else if (now && b->down && !b->long_fired && lf_hal_millis() - b->t >= LONG_MS) {
            b->long_fired = 1;
            if (!pending) pending = b->long_act;
        } else if (!now && b->down) {
            b->down = 0;
            if (!b->long_fired && lf_hal_millis() - b->t >= 30 && !pending) pending = b->short_act;
        }
    }
}

static int step_index(const uint8_t *v, uint8_t n, uint8_t x)
{
    for (uint8_t i = 0; i < n; i++) if (v[i] == x) return i;
    return 0;
}

static void do_action(uint8_t act)
{
    int i;
    switch (act) {
    case ACT_SF_UP:
    case ACT_SF_DOWN:
        i = step_index(sf_steps, sizeof sf_steps, cfg.sf) + (act == ACT_SF_UP ? 1 : -1);
        if (i < 0) set_status("SF7 is the lowest");
        else if (i >= (int)sizeof sf_steps) set_status("SF12 max; hold A: down");
        else change_cfg(sf_steps[i], cfg.tx_dbm);
        break;
    case ACT_DBM_UP:
    case ACT_DBM_DOWN: {
        int j = 0;
        while (j < (int)sizeof dbm_steps && dbm_steps[j] != cfg.tx_dbm) j++;
        if (j == (int)sizeof dbm_steps) j = 0;
        j += (act == ACT_DBM_UP ? 1 : -1);
        if (j < 0) set_status("2 dBm is the lowest");
        else if (j >= (int)sizeof dbm_steps) set_status("17 dBm max; hold B: down");
        else change_cfg(cfg.sf, dbm_steps[j]);
        break;
    }
    case ACT_MARK:
        mark++;
        snprintf(status, sizeof status, "marker %u", mark);
        outf("mark %u\n", mark);
        break;
    }
    draw();
}

int main(void)
{
    uint32_t last_ping = 0, last_batt = 0;
    board_init();
    usb_init();
    buttons_init();
    flog_init();

    lf_i2c_begin();
    have_oled = oled_init(OLED_ADDR) == 0;
    gauge_rc = (int8_t)gauge_init(GAUGE_APA_2500MAH);
    gauge_err = lf_i2c_err;
    have_gauge = gauge_rc == 0;
    if (have_oled) {
        oled_text(0, 0, "lora-feathers", 1);
        oled_text(0, 12, "handheld", 2);
        oled_text(0, 30, "bare metal", 1);
        oled_text(0, 40, have_gauge ? "fuel gauge ok" : "no fuel gauge", 1);
        oled_show();
    }
    if (lf_radio_begin() != SX1276_VERSION) {
        set_status("RADIO NOT FOUND");
        draw();
        for (;;) {
            outf("err radio not found\n");
            lf_hal_delay_ms(1000);
        }
    }
    apply(&cfg_default);
    read_battery();
    last_pong_ms = lf_hal_millis();
    lf_hal_delay_ms(1500);                      /* splash; the host enumerates */
    outf("handheld bare oled=%u gauge=%u\n", have_oled, have_gauge);

    for (;;) {
        uint32_t interval = 1000;
        buttons_poll();
        lf_radio_noise_poll();
        usb_poll();
        if (pending) {
            uint8_t act = pending;
            pending = 0;
            do_action(act);
        }
        if (last_air && 3 * last_air + 300 > interval) interval = 3 * last_air + 300;
        if (lf_hal_millis() - last_ping >= interval) {
            last_ping = lf_hal_millis();
            ping_once();
            draw();
        }
        if (lf_hal_millis() - last_batt > 10000) {
            last_batt = lf_hal_millis();
            read_battery();
        }
        /* Lost: 20 s without a PONG off the strongest setting moves both ends
         * there (the base follows the same rule), SF12 / 17 dBm. After 40 s
         * of silence there, a 15 s turn on the defaults, in case the base was
         * restarted, then back. */
        {
            uint32_t quiet = lf_hal_millis() - last_pong_ms;
            int fallback = cfg.sf == LF_FALLBACK_SF && cfg.tx_dbm == LF_FALLBACK_DBM;
            lf_lora_cfg c = cfg_default;
            if (trying_default ? quiet > 15000 :
                fallback ? quiet > 2 * LF_REVERT_MS : quiet > LF_REVERT_MS) {
                if (!fallback || trying_default) {
                    c.sf = LF_FALLBACK_SF; c.tx_dbm = LF_FALLBACK_DBM;
                    set_status("lost: SF12 17dBm");
                    trying_default = 0;
                } else {
                    set_status("lost: trying SF7");
                    trying_default = 1;
                }
                apply(&c);
                ok_n = ok_pos = 0;
                last_pong_ms = lf_hal_millis();
                draw();
            }
        }
    }
}
