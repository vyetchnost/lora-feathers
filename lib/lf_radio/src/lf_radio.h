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

#ifdef __cplusplus
}
#endif
#endif
