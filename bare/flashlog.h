/* flashlog: the handheld's walk log, kept in the M0's own flash so a walk
 * needs no Pi. One 16-byte record per ping, appended; downloaded over USB
 * with `tools/link.py dump`.
 *
 * The region is the top 128 KB of flash (0x20000-0x3FFFF), a ring of
 * about 8180 records (one 16-record row is always kept erased): the last
 * 2.3 hours or so at SF7 (a ping a second), 9 at SF12. When it wraps, the
 * oldest records go, 16 at a time. `log clear` (or `tools/link.py dump
 * --clear`) empties it.
 * Reflashing the M0 also empties it: the bootloader erases everything from
 * 0x2000 up, so download first. */
#ifndef FLASHLOG_H
#define FLASHLOG_H
#include <stdint.h>

typedef struct {
    uint32_t t_ms;          /* since this session's start                  */
    uint8_t  seq;           /* the PING's seq; for a session record: number */
    uint8_t  flags;         /* bit0 PONG heard, bit1 session start, 7:4 SF  */
    int8_t   dbm;           /* transmit power                               */
    uint8_t  hand_rssi;     /* -dBm the handheld heard the PONG at          */
    int8_t   hand_snr;      /* quarter dB                                   */
    uint8_t  base_rssi;     /* -dBm the base heard the PING at              */
    int8_t   base_snr;      /* quarter dB                                   */
    uint8_t  hand_nf;       /* -dBm, 0 unknown                              */
    uint8_t  base_nf;       /* -dBm, 0 unknown                              */
    uint8_t  batt;          /* handheld battery %, 0xFF unknown             */
    uint8_t  mark;
    uint8_t  base_v20;      /* base battery in 20 mV steps, 0 unknown       */
} flog_rec;                 /* 16 bytes; flags 0xFF marks erased flash      */

#define FLOG_OK      0x01
#define FLOG_SESSION 0x02

void     flog_init(void);               /* find the end, start a session  */
int      flog_add(const flog_rec *r);   /* 0 (a ring: it never fills up)   */
void     flog_flush(void);              /* write a partly filled page out */
uint16_t flog_count(void);              /* records, sessions included     */
uint16_t flog_capacity(void);           /* at least this many are kept     */
const flog_rec *flog_get(uint16_t i);   /* from the oldest; includes the unwritten tail */
void     flog_clear(void);              /* erase the region (~3 s)        */
#endif
