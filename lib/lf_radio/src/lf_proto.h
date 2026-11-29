/* lf_proto: our packet header on top of LoRa's own (length + CRC).
 *
 *   byte 0  dst    node id, 0xFF = everyone
 *   byte 1  src    node id
 *   byte 2  seq    sender's counter, echoed in replies
 *   byte 3  type   LF_PING / LF_PONG / LF_DATA
 *   4..     payload
 *
 * PING payload: uint32 sender millis (little-endian), then padding to the
 *               requested length; or, from the handheld, LF_STATE_MAGIC and
 *               its state: int16 RSSI + int8 SNR(q4) of the last PONG it
 *               heard, battery % (0xFF = unknown), marker number.
 * PONG payload: int16 RSSI and int8 SNR(quarter dB) of the PING as the
 *               responder heard it, so one exchange measures both directions.
 * DATA payload: text.
 * CFG payload:  sf, bw, cr, dbm. The receiver answers CFG_ACK (same seq)
 *               with the OLD settings, then switches. If it then hears
 *               nothing for LF_REVERT_MS it goes back to the defaults, so a
 *               board out of reach can always be found again.
 */
#ifndef LF_PROTO_H
#define LF_PROTO_H
#include <stdint.h>

#define LF_HDR        4
#define LF_BROADCAST  0xFF
enum { LF_PING = 1, LF_PONG = 2, LF_DATA = 3, LF_CFG = 4, LF_CFG_ACK = 5 };
#define LF_REVERT_MS 20000UL
#define LF_STATE_MAGIC 0xA5

/* Node ids: one per board type for now. */
#if defined(ARDUINO_AVR_FEATHER32U4) || defined(__AVR_ATmega32U4__)
#define LF_MY_ID   0x01
#define LF_PEER_ID 0x02
#else
#define LF_MY_ID   0x02
#define LF_PEER_ID 0x01
#endif

#endif
