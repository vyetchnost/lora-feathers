/* lf_i2c on the Arduino core's Wire library. Kept apart from
 * lf_hal_arduino.cpp so sketches without I2C (the 32u4's node) don't
 * pull in Wire and its RAM buffers. */
#include <Arduino.h>
#include <Wire.h>
#include "lf_i2c.h"

void lf_i2c_begin(void)
{
    Wire.begin();
    Wire.setClock(100000);
}

int lf_i2c_probe(uint8_t addr)
{
    Wire.beginTransmission(addr);
    return Wire.endTransmission() == 0 ? 0 : -1;
}

int lf_i2c_write(uint8_t addr, const uint8_t *buf, uint8_t n, int stop)
{
    Wire.beginTransmission(addr);
    Wire.write(buf, n);
    return Wire.endTransmission(stop ? true : false) == 0 ? 0 : -1;
}

int lf_i2c_read(uint8_t addr, uint8_t *buf, uint8_t n)
{
    uint8_t got = Wire.requestFrom(addr, n);
    for (uint8_t i = 0; i < got; i++) buf[i] = (uint8_t)Wire.read();
    return got == n ? 0 : -1;
}
