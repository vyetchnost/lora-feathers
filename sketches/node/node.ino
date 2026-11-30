/* Milestone 3: a node the host drives over USB serial.
 *
 * Always listening. Answers every PING addressed to it with a PONG, prints
 * every packet it hears. Commands, one per line:
 *
 *   ping <count> <interval_ms> [len]   send PINGs to the peer, report each PONG
 *   send <text>                        one DATA packet to the peer
 *   cfg <sf> <bw> <cr> <dbm>           change this board's modem settings
 *   rcfg <sf> <bw> <cr> <dbm>          change the peer's over the air, then ours
 *   info                               current settings
 *
 * Runs with no host attached (USB charger): output is simply dropped.
 * Off the defaults, LF_REVERT_MS without hearing a packet moves a board
 * to the strongest setting, SF12 / 17 dBm (on both boards, so they meet
 * again there; see lf_proto.h).
 *
 * Every output line is "<word> key=value ...", for tools/link.py. */
#include <SPI.h>
#include <lf_radio.h>
#include <lf_hal.h>
#include <lf_proto.h>
#include <lf_board.h>

static const lf_lora_cfg cfg_default = LF_LORA_DEFAULT;
static lf_lora_cfg cfg = LF_LORA_DEFAULT;
static uint32_t last_heard;                     /* millis of the last packet for us */
static uint8_t cfg_ack_seq;                     /* seq of the last CFG_ACK heard     */
static uint8_t seq;
static char line[72];
static uint8_t line_len;

static void print_snr(int8_t q4)
{
    Serial.print(q4 / 4.0f, 2);
}

static void print_cfg(void)
{
    Serial.print(F("cfg board=" BOARD_NAME " id=")); Serial.print(LF_MY_ID);
    Serial.print(F(" frf=0x")); Serial.print(lf_radio_frf(), HEX);
    Serial.print(F(" sf=")); Serial.print(cfg.sf);
    Serial.print(F(" bw=")); Serial.print(cfg.bw);
    Serial.print(F(" cr=")); Serial.print(cfg.cr);
    Serial.print(F(" dbm=")); Serial.println(cfg.tx_dbm);
}

static void apply_cfg(const lf_lora_cfg *c)
{
    cfg = *c;
    lf_radio_lora(&cfg);
    lf_radio_rx_start();
    print_cfg();
}

static int cfg_is_default(void)
{
    return cfg.sf == cfg_default.sf && cfg.bw == cfg_default.bw &&
           cfg.cr == cfg_default.cr && cfg.tx_dbm == cfg_default.tx_dbm;
}

static int cfg_is_fallback(void)
{
    return cfg.sf == LF_FALLBACK_SF && cfg.bw == cfg_default.bw &&
           cfg.cr == cfg_default.cr && cfg.tx_dbm == LF_FALLBACK_DBM;
}

static uint32_t send_pkt(uint8_t type, uint8_t s, const uint8_t *pl, uint8_t n)
{
    uint8_t buf[64];
    uint32_t air;
    if (n > sizeof buf - LF_HDR) n = sizeof buf - LF_HDR;
    buf[0] = LF_PEER_ID; buf[1] = LF_MY_ID; buf[2] = s; buf[3] = type;
    for (uint8_t i = 0; i < n; i++) buf[LF_HDR + i] = pl[i];
    digitalWrite(LED_BUILTIN, HIGH);
    air = lf_radio_send(buf, LF_HDR + n);
    digitalWrite(LED_BUILTIN, LOW);
    lf_radio_rx_start();
    return air;
}

/* Handle one received packet. Returns its type (0 if ignored), and for a
 * PONG fills the echoed seq and the far end's view of our PING. */
static uint8_t handle_rx(const uint8_t *b, const lf_rx_info *in, uint8_t *pong_seq,
                         int16_t *far_rssi, int8_t *far_snr)
{
    if (!in->crc_ok || !in->crc_present) {
        Serial.print(F("rx crc=bad len=")); Serial.print(in->len);
        Serial.print(F(" rssi=")); Serial.println(in->rssi_dbm);
        return 0;
    }
    if (in->len < LF_HDR || (b[0] != LF_MY_ID && b[0] != LF_BROADCAST)) {
        Serial.print(F("rx foreign len=")); Serial.print(in->len);
        Serial.print(F(" rssi=")); Serial.println(in->rssi_dbm);
        return 0;
    }
    uint8_t type = b[3];
    uint32_t pong_air = 0;
    last_heard = millis();
    if (type == LF_PING) {                      /* answer first, print after */
        uint8_t pl[3];
        pl[0] = (uint8_t)in->rssi_dbm; pl[1] = (uint8_t)(in->rssi_dbm >> 8); pl[2] = (uint8_t)in->snr_q4;
        pong_air = send_pkt(LF_PONG, b[2], pl, 3);
    } else if (type == LF_CFG && in->len >= LF_HDR + 4) {
        send_pkt(LF_CFG_ACK, b[2], 0, 0);       /* with the old settings */
    }
    Serial.print(F("rx type=")); Serial.print(type);
    Serial.print(F(" src=")); Serial.print(b[1]);
    Serial.print(F(" seq=")); Serial.print(b[2]);
    Serial.print(F(" len=")); Serial.print(in->len);
    Serial.print(F(" rssi=")); Serial.print(in->rssi_dbm);
    Serial.print(F(" snr=")); print_snr(in->snr_q4);
    Serial.print(F(" nf=")); Serial.print(lf_radio_noise());
    if (type == LF_PING && in->len >= LF_HDR + 10 && b[LF_HDR + 4] == LF_STATE_MAGIC) {
        /* the handheld's own view, for the walk log */
        const uint8_t *st = b + LF_HDR + 5;
        Serial.print(F(" h_rssi=")); Serial.print((int16_t)(st[0] | (st[1] << 8)));
        Serial.print(F(" h_snr=")); print_snr((int8_t)st[2]);
        Serial.print(F(" batt=")); Serial.print(st[3]);
        Serial.print(F(" mark=")); Serial.print(st[4]);
        if (in->len >= LF_HDR + 11 && st[5]) { Serial.print(F(" h_nf=")); Serial.print(-(int)st[5]); }
    }
    if (type == LF_DATA) {
        Serial.print(F(" text="));
        for (uint8_t i = LF_HDR; i < in->len; i++) Serial.write(b[i] >= 32 && b[i] < 127 ? b[i] : '.');
    }
    Serial.println();

    if (type == LF_PING) {
        Serial.print(F("tx type=2 seq=")); Serial.print(b[2]);
        Serial.print(F(" air=")); Serial.println(pong_air);
    } else if (type == LF_CFG && in->len >= LF_HDR + 4) {
        lf_lora_cfg c = cfg;
        c.sf = b[4]; c.bw = b[5]; c.cr = b[6]; c.tx_dbm = (int8_t)b[7];
        if (c.sf >= 7 && c.sf <= 12 && c.bw <= LF_BW_500K && c.cr >= 1 && c.cr <= 4) {
            apply_cfg(&c);
            last_heard = millis();
        }
    } else if (type == LF_CFG_ACK) {
        cfg_ack_seq = b[2];
    } else if (type == LF_PONG && in->len >= LF_HDR + 3 && pong_seq) {
        *pong_seq = b[2];
        *far_rssi = (int16_t)(b[4] | (b[5] << 8));
        *far_snr = (int8_t)b[6];
    }
    return type;
}

/* Poll the radio once; returns the packet type handled, 0 if none. */
static uint8_t poll_radio(uint8_t *pong_seq, int16_t *far_rssi, int8_t *far_snr,
                          int16_t *rssi, int8_t *snr)
{
    uint8_t b[64];
    lf_rx_info in;
    lf_radio_noise_poll();
    if (lf_radio_rx_poll(b, sizeof b, &in) < 0) return 0;
    if (rssi) *rssi = in.rssi_dbm;
    if (snr) *snr = in.snr_q4;
    return handle_rx(b, &in, pong_seq, far_rssi, far_snr);
}

static void do_ping(uint16_t count, uint16_t interval, uint8_t len)
{
    uint8_t pl[60];
    uint16_t got = 0;
    if (len < LF_HDR + 4) len = LF_HDR + 4;
    if (len > LF_HDR + sizeof pl) len = LF_HDR + sizeof pl;
    for (uint8_t i = 0; i < sizeof pl; i++) pl[i] = (uint8_t)i;

    for (uint16_t k = 0; k < count; k++) {
        uint32_t t0 = millis(), air, timeout;
        uint8_t s = ++seq;
        pl[0] = (uint8_t)t0; pl[1] = (uint8_t)(t0 >> 8); pl[2] = (uint8_t)(t0 >> 16); pl[3] = (uint8_t)(t0 >> 24);
        air = send_pkt(LF_PING, s, pl, len - LF_HDR);
        timeout = 3 * air + 200;                /* pong is shorter than the ping */
        for (;;) {
            uint8_t ps = 0; int16_t fr = 0, r = 0; int8_t fs = 0, sn = 0;
            if (poll_radio(&ps, &fr, &fs, &r, &sn) == LF_PONG && ps == s) {
                got++;
                Serial.print(F("pong seq=")); Serial.print(s);
                Serial.print(F(" rtt=")); Serial.print(millis() - t0);
                Serial.print(F(" air=")); Serial.print(air);
                Serial.print(F(" rssi=")); Serial.print(r);
                Serial.print(F(" snr=")); print_snr(sn);
                Serial.print(F(" far_rssi=")); Serial.print(fr);
                Serial.print(F(" far_snr=")); print_snr(fs);
                Serial.println();
                break;
            }
            if (millis() - t0 > air + timeout) {
                Serial.print(F("lost seq=")); Serial.println(s);
                break;
            }
        }
        while (millis() - t0 < interval) poll_radio(0, 0, 0, 0, 0);
    }
    Serial.print(F("done sent=")); Serial.print(count);
    Serial.print(F(" got=")); Serial.println(got);
}

static void command(char *c)
{
    char *arg = strchr(c, ' ');
    if (arg) *arg++ = 0; else arg = c + strlen(c);
    if (!strcmp(c, "ping")) {
        unsigned long n = 10, iv = 1000, len = 16;
        sscanf(arg, "%lu %lu %lu", &n, &iv, &len);
        do_ping((uint16_t)n, (uint16_t)iv, (uint8_t)len);
    } else if (!strcmp(c, "send")) {
        uint32_t air = send_pkt(LF_DATA, ++seq, (const uint8_t *)arg, (uint8_t)strlen(arg));
        Serial.print(F("tx type=3 seq=")); Serial.print(seq);
        Serial.print(F(" air=")); Serial.println(air);
    } else if (!strcmp(c, "cfg")) {
        unsigned int sf = cfg.sf, bw = cfg.bw, cr = cfg.cr; int dbm = cfg.tx_dbm;
        sscanf(arg, "%u %u %u %d", &sf, &bw, &cr, &dbm);
        if (sf < 7 || sf > 12 || bw > LF_BW_500K || cr < 1 || cr > 4) {
            Serial.println(F("err bad cfg"));
            return;
        }
        lf_lora_cfg c = cfg;
        c.sf = sf; c.bw = bw; c.cr = cr; c.tx_dbm = dbm;
        apply_cfg(&c);
    } else if (!strcmp(c, "rcfg")) {
        unsigned int sf = cfg.sf, bw = cfg.bw, cr = cfg.cr; int dbm = cfg.tx_dbm;
        uint8_t pl[4], s;
        if (!++seq) ++seq;                      /* 0 means "no ack yet" */
        s = seq;
        sscanf(arg, "%u %u %u %d", &sf, &bw, &cr, &dbm);
        if (sf < 7 || sf > 12 || bw > LF_BW_500K || cr < 1 || cr > 4) {
            Serial.println(F("err bad cfg"));
            return;
        }
        pl[0] = sf; pl[1] = bw; pl[2] = cr; pl[3] = (uint8_t)dbm;
        for (uint8_t tries = 0; tries < 3 && cfg_ack_seq != s; tries++) {
            uint32_t t0 = millis(), air = send_pkt(LF_CFG, s, pl, 4);
            while (cfg_ack_seq != s && millis() - t0 < 3 * air + 300)
                poll_radio(0, 0, 0, 0, 0);
        }
        if (cfg_ack_seq != s) {
            Serial.println(F("err rcfg no ack"));
            return;
        }
        lf_lora_cfg c = cfg;
        c.sf = sf; c.bw = bw; c.cr = cr; c.tx_dbm = dbm;
        apply_cfg(&c);
    } else if (!strcmp(c, "info") || !*c) {
        print_cfg();
    } else {
        Serial.println(F("err commands: ping n ms [len] | send text | cfg|rcfg sf bw cr dbm | info"));
    }
}

void setup()
{
    pinMode(LED_BUILTIN, OUTPUT);
    Serial.begin(115200);
    while (!Serial && millis() < 3000) { }
    if (lf_radio_begin() != SX1276_VERSION) {
        Serial.println(F("err radio not found"));
        for (;;) { digitalWrite(LED_BUILTIN, !digitalRead(LED_BUILTIN)); delay(1000); }
    }
    lf_radio_lora(&cfg);
    lf_radio_rx_start();
    print_cfg();
}

void loop()
{
    static uint32_t beat;
    poll_radio(0, 0, 0, 0, 0);
    if (millis() - beat > 4000) {               /* heartbeat: alive and looping */
        beat = millis();
        digitalWrite(LED_BUILTIN, HIGH); delay(15); digitalWrite(LED_BUILTIN, LOW);
    }
    if (!cfg_is_default() && !cfg_is_fallback() && millis() - last_heard > LF_REVERT_MS) {
        lf_lora_cfg c = cfg_default;
        c.sf = LF_FALLBACK_SF; c.tx_dbm = LF_FALLBACK_DBM;
        Serial.println(F("note falling back to SF12 17 dBm (nothing heard)"));
        apply_cfg(&c);
        last_heard = millis();
    }
    while (Serial.available()) {
        char ch = (char)Serial.read();
        if (ch == '\r' || ch == '\n') {
            if (line_len) { line[line_len] = 0; command(line); line_len = 0; }
        } else if (line_len < sizeof line - 1) {
            line[line_len++] = ch;
        }
    }
}
