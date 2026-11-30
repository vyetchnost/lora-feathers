/* lf_hal on the Arduino core.
 *
 * Timing (lf_hal_delay_ms, lf_hal_millis) always comes from here for now.
 * SPI and the radio's pins come from here only with -DLF_HAL_ARDUINO
 * (tools/lf with HAL=arduino); otherwise they are our register-level
 * versions in lf_hal_samd21.c / lf_hal_avr.c. Pins for this file come from
 * the board's board.env via -DRADIO_CS=... (tools/lf). */
#include <Arduino.h>
#include <SPI.h>
#include "lf_hal.h"

#ifdef LF_HAL_ARDUINO
#ifndef RADIO_CS
#error "RADIO_CS not set: build with tools/lf, which passes the board's pins"
#endif

/* SX1276 SPI: mode 0, MSB first, up to 10 MHz. 1 MHz is plenty for now. */
static const SPISettings radio_spi(1000000, MSBFIRST, SPI_MODE0);

void lf_hal_init(void)
{
    pinMode(RADIO_CS, OUTPUT);
    digitalWrite(RADIO_CS, HIGH);
    pinMode(RADIO_RST, OUTPUT);
    digitalWrite(RADIO_RST, HIGH);
    pinMode(RADIO_IRQ, INPUT);
    SPI.begin();
}

void lf_hal_select(int on)
{
    if (on) { SPI.beginTransaction(radio_spi); digitalWrite(RADIO_CS, LOW); }
    else    { digitalWrite(RADIO_CS, HIGH); SPI.endTransaction(); }
}

uint8_t  lf_hal_xfer(uint8_t b)        { return SPI.transfer(b); }
void     lf_hal_reset_pin(int high)    { digitalWrite(RADIO_RST, high ? HIGH : LOW); }
int      lf_hal_irq_pin(void)          { return digitalRead(RADIO_IRQ); }
#endif /* LF_HAL_ARDUINO */

void     lf_hal_delay_ms(uint16_t ms)  { delay(ms); }
uint32_t lf_hal_millis(void)           { return millis(); }
