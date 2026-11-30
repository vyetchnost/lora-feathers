/* The handheld: Feather M0 + 128x64 OLED FeatherWing (SH1107) + LC709203F
 * fuel gauge on STEMMA QT, on its LiPo. It pings the base station (the
 * 32u4 running `node`, plugged into the Pi) and shows the link and the
 * battery, so you can walk until the link gives out.
 *
 *   A (pin 9)  spreading factor up: 7, 9, 11, 12; hold A to go back down
 *   B (pin 6)  power up: 2, 5, 10, 17 dBm; hold B to go back down
 *   C (pin 5)  drop a numbered marker (shows in the base station's log)
 *
 * A and B stop at the ends instead of wrapping, so a press at SF12 or
 * 17 dBm never drops you to the weakest setting mid-walk. Buttons are
 * also watched while waiting for a PONG, so a press during a long SF12
 * exchange isn't lost; the change happens right after it.
 *
 * Each PING carries this board's view: the RSSI/SNR of the last PONG, the
 * battery %, and the marker, so `tools/link.py watch` on the Pi logs the walk.
 * If the base goes quiet for 20 s, both sides fall back to the strongest
 * setting, SF12 / 17 dBm (see lf_proto.h), and you step down from there. */
#include <SPI.h>
#include <lf_radio.h>
#include <lf_hal.h>
#include <lf_proto.h>
#include <lf_i2c.h>
#include <sh1107.h>
#include <lc709203f.h>

#if !defined(__SAMD21G18A__) && !defined(ARDUINO_SAMD_FEATHER_M0)
#error "handheld is for the Feather M0 (needs the RAM for the 1 KB framebuffer)"
#endif

#define BTN_A 9
#define BTN_B 6
#define BTN_C 5
#define OLED_ADDR 0x3C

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
static uint32_t last_rtt, last_air;
static uint8_t ok_bits[20], ok_pos, ok_n;       /* rolling window of results */

/* battery */
static uint16_t batt_mv, batt_pm;               /* mV, 0.1 % */
static uint32_t est_t0; static uint16_t est_pm0;/* start of the discharge estimate */
static char status[26] = "starting";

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
        est_t0 = millis();
        est_pm0 = batt_pm;
    }
}

/* Minutes left from the discharge rate since est_t0, -1 until there's
 * at least 10 minutes and 1 % of data. */
static long minutes_left(void)
{
    uint32_t dt = millis() - est_t0;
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
    snprintf(s, sizeof s, "base %d dBm %s", there_rssi, snr_str(there_snr, sn));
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
    oled_text(0, 56, status, 1);
    oled_show();
}

static uint32_t send_pkt(uint8_t type, uint8_t s, const uint8_t *pl, uint8_t n)
{
    uint8_t buf[32];
    uint32_t air;
    buf[0] = LF_PEER_ID; buf[1] = LF_MY_ID; buf[2] = s; buf[3] = type;
    memcpy(buf + LF_HDR, pl, n);
    digitalWrite(LED_BUILTIN, HIGH);
    air = lf_radio_send(buf, (uint8_t)(LF_HDR + n));
    digitalWrite(LED_BUILTIN, LOW);
    lf_radio_rx_start();
    return air;
}

/* Wait for a reply of `type` with seq `s`; copies its payload. -1 on timeout. */
static int wait_reply(uint8_t type, uint8_t s, uint32_t timeout, uint8_t *pl, lf_rx_info *info)
{
    uint32_t t0 = millis();
    uint8_t b[32];
    while (millis() - t0 < timeout) {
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
            last_pong_ms = millis();
            snprintf(status, sizeof status, "SF%u %ddBm set", sf, dbm);
            Serial.print(F("cfg sf=")); Serial.print(sf); Serial.print(F(" dbm=")); Serial.println(dbm);
            return;
        }
    }
    set_status("base didn't answer");
}

static void ping_once(void)
{
    uint8_t pl[16], reply[8];
    lf_rx_info info;
    uint32_t t0 = millis(), air;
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
    if (wait_reply(LF_PONG, seq, 3 * air + 200, reply, &info) >= 3) {
        last_rtt = millis() - t0;
        here_rssi = info.rssi_dbm;
        here_snr = info.snr_q4;
        there_rssi = (int16_t)(reply[0] | (reply[1] << 8));
        there_snr = (int8_t)reply[2];
        last_pong_ms = millis();
        trying_default = 0;
        record(1);
        if (!strncmp(status, "no reply", 8) || !strncmp(status, "starting", 8)) set_status("");
        Serial.print(F("pong seq=")); Serial.print(seq);
        Serial.print(F(" rtt=")); Serial.print(last_rtt);
        Serial.print(F(" rssi=")); Serial.print(here_rssi);
        Serial.print(F(" far_rssi=")); Serial.println(there_rssi);
    } else {
        record(0);
        set_status("no reply");
        Serial.print(F("lost seq=")); Serial.println(seq);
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
        int now = digitalRead(b->pin) == LOW;
        if (now && !b->down) {
            b->down = 1; b->long_fired = 0; b->t = millis();
        } else if (now && b->down && !b->long_fired && millis() - b->t >= LONG_MS) {
            b->long_fired = 1;
            if (!pending) pending = b->long_act;
        } else if (!now && b->down) {
            b->down = 0;
            if (!b->long_fired && millis() - b->t >= 30 && !pending) pending = b->short_act;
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
        Serial.print(F("mark ")); Serial.println(mark);
        break;
    }
    draw();
}

void setup()
{
    pinMode(LED_BUILTIN, OUTPUT);
    pinMode(BTN_A, INPUT_PULLUP);
    pinMode(BTN_B, INPUT_PULLUP);
    pinMode(BTN_C, INPUT_PULLUP);
    Serial.begin(115200);
    while (!Serial && millis() < 2000) { }

    lf_i2c_begin();
    have_oled = oled_init(OLED_ADDR) == 0;
    gauge_rc = (int8_t)gauge_init(GAUGE_APA_2500MAH);
    gauge_err = lf_i2c_err;
    have_gauge = gauge_rc == 0;
    Serial.print(F("handheld oled=")); Serial.print(have_oled);
    Serial.print(F(" gauge=")); Serial.println(have_gauge);
    if (have_oled) {
        oled_text(0, 0, "lora-feathers", 1);
        oled_text(0, 12, "handheld", 2);
        oled_text(0, 40, have_gauge ? "fuel gauge ok" : "no fuel gauge", 1);
        oled_show();
    }
    if (lf_radio_begin() != SX1276_VERSION) {
        set_status("RADIO NOT FOUND");
        draw();
        for (;;) { }
    }
    apply(&cfg_default);
    read_battery();
    last_pong_ms = millis();
    delay(800);
}

void loop()
{
    static uint32_t last_ping, last_batt;
    uint32_t interval = 1000;
    buttons_poll();
    lf_radio_noise_poll();
    if (pending) {
        uint8_t act = pending;
        pending = 0;
        do_action(act);
    }
    if (last_air && 3 * last_air + 300 > interval) interval = 3 * last_air + 300;
    if (millis() - last_ping >= interval) {
        last_ping = millis();
        ping_once();
        draw();
    }
    if (millis() - last_batt > 10000) {
        last_batt = millis();
        read_battery();
    }
    /* Lost: 20 s without a PONG off the strongest setting moves both ends
     * there (the base follows the same rule), SF12 / 17 dBm. After 40 s
     * of silence there, a 15 s turn on the defaults, in case the base was
     * restarted, then back. */
    {
        uint32_t quiet = millis() - last_pong_ms;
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
            last_pong_ms = millis();
            draw();
        }
    }
}
