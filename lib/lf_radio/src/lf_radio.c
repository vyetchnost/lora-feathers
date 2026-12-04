#include "lf_radio.h"
#include "lf_hal.h"

/* SPI frame: first byte is the address, bit 7 set for a write. */
uint8_t lf_radio_read(uint8_t reg)
{
    uint8_t v;
    lf_hal_select(1);
    lf_hal_xfer(reg & 0x7F);
    v = lf_hal_xfer(0x00);
    lf_hal_select(0);
    return v;
}

void lf_radio_write(uint8_t reg, uint8_t val)
{
    lf_hal_select(1);
    lf_hal_xfer(reg | 0x80);
    lf_hal_xfer(val);
    lf_hal_select(0);
}

/* Datasheet 7.2.2: pull NRESET low for > 100 us, release, wait 5 ms. */
void lf_radio_reset(void)
{
    lf_hal_reset_pin(0);
    lf_hal_delay_ms(1);
    lf_hal_reset_pin(1);
    lf_hal_delay_ms(10);
}

uint8_t lf_radio_begin(void)
{
    lf_hal_init();
    lf_radio_reset();
    return lf_radio_read(REG_VERSION);
}


/* ---------------------------------------------------------------- LoRa */

static void set_mode(uint8_t mode)
{
    lf_radio_write(REG_OP_MODE, MODE_LONG_RANGE | mode);
}

void lf_radio_lora(const lf_lora_cfg *c)
{
    uint32_t frf;
    uint8_t mc3 = 0x04;                         /* AGC on                       */
    int8_t p = c->tx_dbm;

    /* The LoRa bit can only change in SLEEP. */
    lf_radio_write(REG_OP_MODE, MODE_SLEEP);
    lf_radio_write(REG_OP_MODE, MODE_LONG_RANGE | MODE_SLEEP);
    lf_hal_delay_ms(10);

    /* Frf = f * 2^19 / 32 MHz (61.035 Hz steps). Above 779 MHz, the high
     * frequency port: clear LowFrequencyModeOn by writing OpMode without it. */
    frf = (uint32_t)(((uint64_t)c->freq_hz << 19) / SX127X_FXOSC);
    lf_radio_write(REG_FRF_MSB, (uint8_t)(frf >> 16));
    lf_radio_write(REG_FRF_MID, (uint8_t)(frf >> 8));
    lf_radio_write(REG_FRF_LSB, (uint8_t)frf);

    lf_radio_write(REG_FIFO_TX_BASE_ADDR, 0x00);    /* whole 256-byte FIFO each way */
    lf_radio_write(REG_FIFO_RX_BASE_ADDR, 0x00);
    lf_radio_write(REG_LNA, lf_radio_read(REG_LNA) | 0x03);   /* LNA boost, HF port */

    /* ModemConfig1: Bw[7:4] CodingRate[3:1] ImplicitHeader[0]=0 (explicit). */
    lf_radio_write(REG_MODEM_CONFIG_1, (uint8_t)((c->bw << 4) | (c->cr << 1)));
    /* ModemConfig2: SpreadingFactor[7:4] RxPayloadCrcOn[2]. */
    lf_radio_write(REG_MODEM_CONFIG_2, (uint8_t)((c->sf << 4) | 0x04));
    /* LowDataRateOptimize is required when a symbol lasts over 16 ms:
     * Ts = 2^SF / BW, i.e. SF11-12 at 125 kHz, SF10+ at 62.5 kHz... */
    {
        static const uint32_t bw_hz[] = { 7800, 10400, 15600, 20800, 31250,
                                          41700, 62500, 125000, 250000, 500000 };
        uint32_t ts_us = (uint32_t)(((uint64_t)1000000 << c->sf) / bw_hz[c->bw]);
        if (ts_us > 16000) mc3 |= 0x08;
    }
    lf_radio_write(REG_MODEM_CONFIG_3, mc3);
    if (c->sf == 6) {                           /* SF6 needs its own detection */
        lf_radio_write(REG_DETECTION_OPTIMIZE, 0xC5);
        lf_radio_write(REG_DETECTION_THRESHOLD, 0x0C);
    } else {
        lf_radio_write(REG_DETECTION_OPTIMIZE, 0xC3);
        lf_radio_write(REG_DETECTION_THRESHOLD, 0x0A);
    }

    lf_radio_write(REG_PREAMBLE_MSB, (uint8_t)(c->preamble >> 8));
    lf_radio_write(REG_PREAMBLE_LSB, (uint8_t)c->preamble);
    lf_radio_write(REG_SYNC_WORD, c->sync_word);

    /* PA_BOOST: Pout = 2 + OutputPower dBm (2..17). MaxPower bits don't
     * apply to PA_BOOST. Over-current trip at 100 mA. */
    if (p < 2) p = 2;
    if (p > 17) p = 17;
    lf_radio_write(REG_PA_DAC, 0x84);           /* default: no +20 dBm mode */
    lf_radio_write(REG_PA_CONFIG, (uint8_t)(0x80 | 0x70 | (p - 2)));
    lf_radio_write(REG_OCP, 0x20 | 0x0B);       /* OcpOn, 100 mA            */

    set_mode(MODE_STDBY);
}

uint32_t lf_radio_frf(void)
{
    return ((uint32_t)lf_radio_read(REG_FRF_MSB) << 16) |
           ((uint32_t)lf_radio_read(REG_FRF_MID) << 8) |
            lf_radio_read(REG_FRF_LSB);
}

uint32_t lf_radio_send(const uint8_t *buf, uint8_t len)
{
    uint32_t t0;
    uint8_t i;

    set_mode(MODE_STDBY);
    lf_radio_write(REG_FIFO_ADDR_PTR, 0x00);
    lf_hal_select(1);                           /* burst write into the FIFO */
    lf_hal_xfer(REG_FIFO | 0x80);
    for (i = 0; i < len; i++) lf_hal_xfer(buf[i]);
    lf_hal_select(0);
    lf_radio_write(REG_PAYLOAD_LENGTH, len);

    lf_radio_write(REG_IRQ_FLAGS, 0xFF);        /* clear all                 */
    lf_radio_write(REG_DIO_MAPPING_1, 0x40);    /* DIO0 = TxDone             */
    t0 = lf_hal_millis();
    set_mode(MODE_TX);
    while (!(lf_radio_read(REG_IRQ_FLAGS) & IRQ_TX_DONE)) {
        if (lf_hal_millis() - t0 > 5000) break; /* SF12 at 125 kHz: ~2.5 s max */
    }
    lf_radio_write(REG_IRQ_FLAGS, IRQ_TX_DONE);
    /* back to STDBY by itself after TxDone */
    return lf_hal_millis() - t0;
}

void lf_radio_rx_start(void)
{
    set_mode(MODE_STDBY);
    lf_radio_write(REG_IRQ_FLAGS, 0xFF);
    lf_radio_write(REG_DIO_MAPPING_1, 0x00);    /* DIO0 = RxDone             */
    lf_radio_write(REG_FIFO_ADDR_PTR, 0x00);
    set_mode(MODE_RX_CONTINUOUS);
}

int lf_radio_rx_poll(uint8_t *buf, uint8_t max, lf_rx_info *info)
{
    uint8_t flags = lf_radio_read(REG_IRQ_FLAGS);
    uint8_t n, i;

    if (!(flags & IRQ_RX_DONE)) return -1;
    lf_radio_write(REG_IRQ_FLAGS, 0xFF);

    n = lf_radio_read(REG_RX_NB_BYTES);
    lf_radio_write(REG_FIFO_ADDR_PTR, lf_radio_read(REG_FIFO_RX_CURRENT_ADDR));
    lf_hal_select(1);                           /* burst read from the FIFO  */
    lf_hal_xfer(REG_FIFO & 0x7F);
    for (i = 0; i < n; i++) {
        uint8_t b = lf_hal_xfer(0x00);
        if (i < max) buf[i] = b;
    }
    lf_hal_select(0);
    lf_radio_write(REG_FIFO_ADDR_PTR, 0x00);    /* SPI pointer only; RX keeps its own */

    info->len = n < max ? n : max;
    info->snr_q4 = (int8_t)lf_radio_read(REG_PKT_SNR_VALUE);
    /* HF port: RSSI = -157 + PacketRssi; below 0 dB SNR add SNR/4 (5.5.5). */
    info->rssi_dbm = (int16_t)(-157 + lf_radio_read(REG_PKT_RSSI_VALUE));
    if (info->snr_q4 < 0) info->rssi_dbm += info->snr_q4 / 4;
    info->crc_ok = !(flags & IRQ_PAYLOAD_CRC_ERROR);
    info->crc_present = (lf_radio_read(REG_HOP_CHANNEL) & 0x40) != 0;
    return info->len;
}

/* ---------------------------------------------------------------- noise */

static int16_t noise_q4;                        /* dBm x 16, 0: no samples yet */
static uint32_t noise_t;

void lf_radio_noise_poll(void)
{
    int16_t v;
    if (lf_hal_millis() - noise_t < 20) return;
    noise_t = lf_hal_millis();
    if ((lf_radio_read(REG_OP_MODE) & 0x07) != MODE_RX_CONTINUOUS) return;
    if (lf_radio_read(REG_MODEM_STAT) & 0x0B) return;   /* a packet is arriving */
    v = (int16_t)(-157 + lf_radio_read(REG_RSSI_VALUE));    /* HF port (915 MHz) */
    if (!noise_q4) noise_q4 = (int16_t)(v * 16);
    else noise_q4 = (int16_t)(noise_q4 + (v * 16 - noise_q4) / 16);   /* ~0.3 s */
}

int16_t lf_radio_noise(void)
{
    return (int16_t)((noise_q4 - 8) / 16);      /* round (negative values) */
}

/* ---------------------------------------------------------------- scanning */

void lf_radio_retune(const lf_lora_cfg *c)
{
    static const uint32_t bw_hz[] = { 7800, 10400, 15600, 20800, 31250,
                                      41700, 62500, 125000, 250000, 500000 };
    uint32_t frf = (uint32_t)(((uint64_t)c->freq_hz << 19) / SX127X_FXOSC);
    uint32_t ts_us = (uint32_t)(((uint64_t)1000000 << c->sf) / bw_hz[c->bw]);
    set_mode(MODE_STDBY);
    lf_radio_write(REG_FRF_MSB, (uint8_t)(frf >> 16));
    lf_radio_write(REG_FRF_MID, (uint8_t)(frf >> 8));
    lf_radio_write(REG_FRF_LSB, (uint8_t)frf);
    lf_radio_write(REG_MODEM_CONFIG_1, (uint8_t)((c->bw << 4) | (c->cr << 1)));
    lf_radio_write(REG_MODEM_CONFIG_2, (uint8_t)((c->sf << 4) | 0x04));
    lf_radio_write(REG_MODEM_CONFIG_3, (uint8_t)(0x04 | (ts_us > 16000 ? 0x08 : 0)));
    lf_radio_write(REG_PREAMBLE_MSB, (uint8_t)(c->preamble >> 8));
    lf_radio_write(REG_PREAMBLE_LSB, (uint8_t)c->preamble);
    lf_radio_write(REG_SYNC_WORD, c->sync_word);
}

int16_t lf_radio_rssi_now(void)
{
    return (int16_t)(-157 + lf_radio_read(REG_RSSI_VALUE));    /* HF port */
}

int lf_radio_cad(void)
{
    uint32_t t0;
    uint8_t f;
    set_mode(MODE_STDBY);
    lf_radio_write(REG_IRQ_FLAGS, 0xFF);
    set_mode(MODE_CAD);
    t0 = lf_hal_millis();
    while (!((f = lf_radio_read(REG_IRQ_FLAGS)) & IRQ_CAD_DONE))
        if (lf_hal_millis() - t0 > 50) { set_mode(MODE_STDBY); return -1; }
    lf_radio_write(REG_IRQ_FLAGS, 0xFF);
    return (f & IRQ_CAD_DETECTED) ? 1 : 0;
}
