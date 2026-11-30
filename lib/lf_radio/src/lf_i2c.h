/* I2C master for the wing and the fuel gauge: the second hardware layer
 * under our drivers (lf_hal_i2c_arduino.cpp today). 100 kHz: the LC709203F
 * is an SMBus part. All return 0 on success. */
#ifndef LF_I2C_H
#define LF_I2C_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

void lf_i2c_begin(void);
int  lf_i2c_probe(uint8_t addr);                                  /* 0: ACKed */
int  lf_i2c_write(uint8_t addr, const uint8_t *buf, uint8_t n, int stop);
int  lf_i2c_read(uint8_t addr, uint8_t *buf, uint8_t n);

/* Why the last call failed, for the screen: 0 ok, 1 address NACK,
 * 2 data NACK, 3 timeout, 4 bus error / arbitration lost, 5 bad read. */
extern uint8_t lf_i2c_err;
enum { I2C_OK, I2C_ADDR_NACK, I2C_DATA_NACK, I2C_TIMEOUT, I2C_BUS, I2C_BAD_READ };

#ifdef __cplusplus
}
#endif
#endif
