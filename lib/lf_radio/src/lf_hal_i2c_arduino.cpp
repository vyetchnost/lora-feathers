/* lf_i2c on the Arduino core's Wire library: only with -DLF_HAL_ARDUINO
 * (tools/lf with HAL=arduino), or on boards without our own driver. On the
 * M0 the default is lf_hal_i2c_samd21.c, the same as for SPI. */
#if defined(LF_HAL_ARDUINO) || !defined(__arm__)
#include <Arduino.h>
#include <Wire.h>
#include "lf_i2c.h"

uint8_t lf_i2c_err;

/* Wire.endTransmission: 2 address NACK, 3 data NACK, 4 other, 5 timeout */
static int wire_rc(uint8_t rc)
{
    static const uint8_t map[6] = { I2C_OK, I2C_BUS, I2C_ADDR_NACK, I2C_DATA_NACK, I2C_BUS, I2C_TIMEOUT };
    lf_i2c_err = rc < 6 ? map[rc] : I2C_BUS;
    return rc ? -1 : 0;
}

void lf_i2c_begin(void)
{
    Wire.begin();
    Wire.setClock(100000);
}

int lf_i2c_probe(uint8_t addr)
{
    Wire.beginTransmission(addr);
    return wire_rc(Wire.endTransmission());
}

int lf_i2c_write(uint8_t addr, const uint8_t *buf, uint8_t n, int stop)
{
    Wire.beginTransmission(addr);
    Wire.write(buf, n);
    return wire_rc(Wire.endTransmission(stop ? true : false));
}

int lf_i2c_read(uint8_t addr, uint8_t *buf, uint8_t n)
{
    uint8_t got = Wire.requestFrom(addr, n);
    for (uint8_t i = 0; i < got; i++) buf[i] = (uint8_t)Wire.read();
    lf_i2c_err = got == n ? I2C_OK : I2C_BAD_READ;
    return got == n ? 0 : -1;
}

#endif
