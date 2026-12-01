/* responder: the first bare-metal program, portable across our boards.
 *
 * No Arduino, no USB: it answers PINGs with PONGs (with the RSSI/SNR it
 * heard), follows CFG settings changes from the peer and falls back to
 * SF12 / 17 dBm after LF_REVERT_MS of silence, exactly like `node`. So the other
 * board, running `node` on USB, can test it: tools/link.py ping --from 32u4.
 *
 * LED: a short blink every 4 s (alive), a flash per answer, and a fast
 * steady blink if the radio doesn't answer on SPI. */
#include <stdint.h>
#include "board.h"
#include "../lib/lf_radio/src/lf_radio.h"
#include "../lib/lf_radio/src/lf_hal.h"
#include "../lib/lf_radio/src/lf_proto.h"

static const lf_lora_cfg cfg_default = LF_LORA_DEFAULT;
static lf_lora_cfg cfg = LF_LORA_DEFAULT;
static uint32_t last_heard;
static uint16_t vbat_mv;

static void apply(const lf_lora_cfg *c)
{
    cfg = *c;
    lf_radio_lora(&cfg);
    lf_radio_rx_start();
}

static void reply(uint8_t type, uint8_t seq, const uint8_t *pl, uint8_t n)
{
    uint8_t b[LF_HDR + 8];
    b[0] = LF_PEER_ID; b[1] = LF_MY_ID; b[2] = seq; b[3] = type;
    for (uint8_t i = 0; i < n; i++) b[LF_HDR + i] = pl[i];
    board_led(1);
    lf_radio_send(b, (uint8_t)(LF_HDR + n));
    board_led(0);
    lf_radio_rx_start();
}

static void handle(const uint8_t *b, const lf_rx_info *in)
{
    if (!in->crc_ok || in->len < LF_HDR || (b[0] != LF_MY_ID && b[0] != LF_BROADCAST))
        return;
    last_heard = lf_hal_millis();
    if (b[3] == LF_PING) {
        int16_t nf = lf_radio_noise();
        uint8_t pl[6] = { (uint8_t)in->rssi_dbm, (uint8_t)(in->rssi_dbm >> 8), (uint8_t)in->snr_q4,
                          (uint8_t)(nf ? -nf : 0), (uint8_t)vbat_mv, (uint8_t)(vbat_mv >> 8) };
        reply(LF_PONG, b[2], pl, 6);
    } else if (b[3] == LF_CFG && in->len >= LF_HDR + 4) {
        lf_lora_cfg c = cfg;
        c.sf = b[4]; c.bw = b[5]; c.cr = b[6]; c.tx_dbm = (int8_t)b[7];
        if (c.sf < 7 || c.sf > 12 || c.bw > LF_BW_500K || c.cr < 1 || c.cr > 4) return;
        reply(LF_CFG_ACK, b[2], 0, 0);          /* with the old settings */
        apply(&c);
        last_heard = lf_hal_millis();
    }
}

int main(void)
{
    uint32_t beat = 0;
    board_init();
    if (lf_radio_begin() != SX1276_VERSION) {
        for (;;) { board_led(1); lf_hal_delay_ms(100); board_led(0); lf_hal_delay_ms(100); }
    }
    apply(&cfg_default);
    for (;;) {
        uint8_t b[64];
        lf_rx_info in;
        static uint32_t vbat_t;
        if (!vbat_t || lf_hal_millis() - vbat_t > 10000) {
            vbat_t = lf_hal_millis() | 1;
            vbat_mv = board_vbat_mv();
        }
        lf_radio_noise_poll();
        if (lf_radio_rx_poll(b, sizeof b, &in) >= 0) handle(b, &in);
        /* off the defaults and nothing heard: the strongest setting */
        if ((cfg.sf != cfg_default.sf || cfg.tx_dbm != cfg_default.tx_dbm) &&
            (cfg.sf != LF_FALLBACK_SF || cfg.tx_dbm != LF_FALLBACK_DBM) &&
            lf_hal_millis() - last_heard > LF_REVERT_MS) {
            lf_lora_cfg c = cfg_default;
            c.sf = LF_FALLBACK_SF; c.tx_dbm = LF_FALLBACK_DBM;
            apply(&c);
            last_heard = lf_hal_millis();
        }
        if (lf_hal_millis() - beat > 4000) {
            beat = lf_hal_millis();
            board_led(1); lf_hal_delay_ms(15); board_led(0);
        }
    }
}
