/* Hardware layer under lf_radio: everything board- or framework-specific.
 * Today: lf_hal_arduino.cpp. Later: bare-metal versions per chip. */
#ifndef LF_HAL_H
#define LF_HAL_H
#include <stdint.h>
#if !defined(LF_HAL_ARDUINO) && !defined(__arm__) && !defined(__AVR_ATmega32U4__)
#error "no register-level lf_hal for this chip: build with HAL=arduino"
#endif

#ifdef __cplusplus
extern "C" {
#endif

void     lf_hal_init(void);                 /* SPI master, CS/RST pins      */
void     lf_hal_select(int on);             /* radio NSS low when on        */
uint8_t  lf_hal_xfer(uint8_t b);            /* one SPI byte, full duplex    */
void     lf_hal_reset_pin(int high);        /* RFM95 RESET (active low)     */
int      lf_hal_irq_pin(void);              /* DIO0 level                   */
void     lf_hal_delay_ms(uint16_t ms);
uint32_t lf_hal_millis(void);

#ifdef __cplusplus
}
#endif
#endif
