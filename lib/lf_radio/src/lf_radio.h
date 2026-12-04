/* lf_radio: our SX1276 driver, plain C over lf_hal. */
#ifndef LF_RADIO_H
#define LF_RADIO_H
#include <stdint.h>
#include "sx1276_regs.h"
#ifdef __cplusplus
extern "C" {
#endif

uint8_t lf_radio_read(uint8_t reg);
void    lf_radio_write(uint8_t reg, uint8_t val);
void    lf_radio_reset(void);               /* pulse RESET, wait for the chip  */
uint8_t lf_radio_begin(void);               /* hal init + reset; returns RegVersion */

/* LoRa modem settings. Both ends must agree on all but tx_dbm. */
typedef struct {
    uint32_t freq_hz;       /* 902-928 MHz in the US                       */
    uint8_t  sf;            /* spreading factor 6..12                       */
    uint8_t  bw;            /* LF_BW_* below                                */
    uint8_t  cr;            /* coding rate 4/(4+cr): 1..4 = 4/5..4/8        */
    uint8_t  sync_word;     /* 0x12 private networks, 0x34 LoRaWAN          */
    uint16_t preamble;      /* symbols, 8 is usual                          */
    int8_t   tx_dbm;        /* 2..17 on PA_BOOST (the RFM95's PA)           */
} lf_lora_cfg;

enum { LF_BW_7K8, LF_BW_10K4, LF_BW_15K6, LF_BW_20K8, LF_BW_31K25,
       LF_BW_41K7, LF_BW_62K5, LF_BW_125K, LF_BW_250K, LF_BW_500K };

/* 915 MHz, SF7, 125 kHz, CR 4/5, sync 0x12, preamble 8, CRC on: the same
 * as RadioHead's default, so a stock Arduino example can hear us. */
#define LF_LORA_DEFAULT { 915000000UL, 7, LF_BW_125K, 1, 0x12, 8, 5 }

typedef struct {
    uint8_t len;
    int16_t rssi_dbm;       /* packet RSSI                                  */
    int8_t  snr_q4;         /* SNR in quarter dB                            */
    uint8_t crc_ok;         /* 1 good, 0 bad                                */
    uint8_t crc_present;    /* the sender's header said it included a CRC   */
} lf_rx_info;

void     lf_radio_lora(const lf_lora_cfg *cfg);     /* sleep -> LoRa, configure, standby */
uint32_t lf_radio_frf(void);                        /* carrier register, for checks      */
uint32_t lf_radio_send(const uint8_t *buf, uint8_t len); /* blocks; returns ms on air    */
void     lf_radio_rx_start(void);                   /* continuous receive               */
int      lf_radio_rx_poll(uint8_t *buf, uint8_t max, lf_rx_info *info); /* -1: none     */

/* Noise floor: call lf_radio_noise_poll() often while receiving; every
 * 20 ms, when no packet is arriving, it samples the channel's RSSI into a
 * running average. lf_radio_noise() gives that average in dBm, 0 before
 * the first sample. */
void     lf_radio_noise_poll(void);
int16_t  lf_radio_noise(void);

/* For scanning. lf_radio_retune changes frequency and modem settings in
 * standby, without lf_radio_lora's sleep and 10 ms wait (the chip must be
 * in LoRa mode already, i.e. after one lf_radio_lora); start receiving
 * again afterwards. lf_radio_rssi_now: the channel's RSSI this moment, in
 * dBm, while receiving. lf_radio_cad: one channel activity detection
 * (about 2^SF+32 chips) on the current settings; 1 a LoRa preamble is
 * there, 0 not, -1 the chip didn't finish; leaves the chip in standby. */
void     lf_radio_retune(const lf_lora_cfg *cfg);
int16_t  lf_radio_rssi_now(void);
int      lf_radio_cad(void);

#ifdef __cplusplus
}
#endif
#endif
