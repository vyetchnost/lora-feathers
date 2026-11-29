/* lc709203f: our driver for the LC709203F fuel gauge (I2C 0x0B, SMBus,
 * CRC-8 on every word). It models the cell from voltage alone: no current
 * sense, so "time left" has to come from how fast the percentage falls. */
#ifndef LC709203F_H
#define LC709203F_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

#define GAUGE_ADDR 0x0B

/* APA (adjustment pack application) values from the datasheet table:
 * 100 mAh 0x08, 200 0x0B, 500 0x10, 1000 0x19, 2000 0x2D, 3000 0x36.
 * 2500 mAh sits halfway between the last two. */
#define GAUGE_APA_2500MAH 0x32

int gauge_init(uint8_t apa);                    /* 0 ok                          */
int gauge_mv(uint16_t *mv);                     /* cell voltage, millivolts      */
int gauge_permille(uint16_t *pm);               /* ITE: charge in 0.1 %          */
int gauge_version(uint16_t *v);

#ifdef __cplusplus
}
#endif
#endif
