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
 *               heard, battery % (0xFF = unknown), marker number, and its
 *               noise floor as -dBm (0 = unknown).
 * PONG payload: int16 RSSI and int8 SNR(quarter dB) of the PING as the
 *               responder heard it, so one exchange measures both directions;
 *               then (bare node and responder) the responder's noise floor
 *               as -dBm (0 = unknown) and its battery as uint16 mV (0 =
 *               unknown). Readers take the first 3 bytes from any PONG.
 * DATA payload: text.
 * CFG payload:  sf, bw, cr, dbm. The receiver answers CFG_ACK (same seq)
 *               with the OLD settings, then switches.
 *
 * Fallback: a board on non-default settings that hears nothing for
 * LF_REVERT_MS switches to the strongest setting, SF12 at 17 dBm, and
 * stays there until told otherwise. Two boards that lose each other meet
 * where the link reaches farthest. (Going back to the defaults, SF7 at
 * 5 dBm, put them on the weakest setting just when the link was weakest:
 * see the third walk in docs/journey.md.) The handheld also tries the
 * defaults now and then while lost, in case the base was restarted.
 */
#ifndef LF_PROTO_H
#define LF_PROTO_H
#include <stdint.h>

#define LF_HDR        4
#define LF_BROADCAST  0xFF
enum { LF_PING = 1, LF_PONG = 2, LF_DATA = 3, LF_CFG = 4, LF_CFG_ACK = 5 };
#define LF_REVERT_MS 20000UL
#define LF_FALLBACK_SF  12
#define LF_FALLBACK_DBM 17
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
