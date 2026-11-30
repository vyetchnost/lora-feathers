#include "lc709203f.h"
#include "lf_i2c.h"
#include "lf_hal.h"

#define REG_CELL_TEMP   0x08    /* 0.1 K, when temperature comes over I2C   */
#define REG_CELL_VOLT   0x09    /* mV                                        */
#define REG_APA         0x0B
#define REG_RSOC        0x0D    /* %                                         */
#define REG_ITE         0x0F    /* 0.1 %                                     */
#define REG_IC_VERSION  0x11
#define REG_PROFILE     0x12    /* 1: 3.7 V nominal / 4.2 V full LiPo        */
#define REG_POWER_MODE  0x15    /* 1 operational, 2 sleep                    */
#define REG_STATUS      0x16    /* 0: temperature over I2C, 1: thermistor    */

/* SMBus PEC: CRC-8, polynomial 0x07, init 0, over every byte of the
 * transaction including the address bytes. */
static uint8_t crc8(const uint8_t *p, uint8_t n)
{
    uint8_t c = 0;
    while (n--) {
        c ^= *p++;
        for (uint8_t i = 0; i < 8; i++) c = (uint8_t)((c & 0x80) ? (c << 1) ^ 0x07 : c << 1);
    }
    return c;
}

static int read_word(uint8_t reg, uint16_t *v)
{
    uint8_t t[6] = { (uint8_t)(GAUGE_ADDR << 1), reg, (uint8_t)((GAUGE_ADDR << 1) | 1), 0, 0, 0 };
    /* The chip can miss the first transaction while it wakes: try twice. */
    for (int tries = 0; tries < 2; tries++) {
        if (lf_i2c_write(GAUGE_ADDR, &reg, 1, 0)) continue;     /* repeated start */
        if (lf_i2c_read(GAUGE_ADDR, &t[3], 3)) continue;
        if (crc8(t, 5) != t[5]) continue;
        *v = (uint16_t)(t[3] | (t[4] << 8));
        return 0;
    }
    return -1;
}

static int write_word(uint8_t reg, uint16_t v)
{
    uint8_t t[5] = { (uint8_t)(GAUGE_ADDR << 1), reg, (uint8_t)v, (uint8_t)(v >> 8), 0 };
    t[4] = crc8(t, 4);
    for (int tries = 0; tries < 3; tries++) {
        if (!lf_i2c_write(GAUGE_ADDR, &t[1], 4, 1)) return 0;
        lf_hal_delay_ms(2);                     /* asleep: the first try wakes it */
    }
    return -1;
}

/* 0 ok, or -(step) of the write that failed (1 power mode ... 5 temp);
 * lf_i2c_err says how. */
int gauge_init(uint8_t apa)
{
    if (write_word(REG_POWER_MODE, 1)) return -1;
    if (write_word(REG_APA, apa)) return -2;
    if (write_word(REG_PROFILE, 1)) return -3;
    /* No thermistor on the breakout: tell it 25 C over I2C (298.2 K). */
    if (write_word(REG_STATUS, 0)) return -4;
    if (write_word(REG_CELL_TEMP, 2982)) return -5;
    return 0;
}

int gauge_mv(uint16_t *mv)       { return read_word(REG_CELL_VOLT, mv); }
int gauge_permille(uint16_t *pm) { return read_word(REG_ITE, pm); }
int gauge_version(uint16_t *v)   { return read_word(REG_IC_VERSION, v); }
