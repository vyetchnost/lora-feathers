/* lf_hal for the Feather 32u4 (ATmega32u4), straight to the registers.
 * The radio's SPI and pins; timing still comes from lf_hal_arduino.cpp.
 *
 * Feather 32u4 RFM95 wiring (Adafruit's feather32u4 variant):
 *   radio CS  = D8 = PB4      RST = D4 = PD4      DIO0 = D7 = PE6
 *   SPI: SCK = PB1, MOSI = PB2, MISO = PB3; SS = PB0 must stay an output
 *   or a low level on it would switch the SPI unit to slave mode.
 */
#if defined(__AVR_ATmega32U4__) && !defined(LF_HAL_ARDUINO)

#include <avr/io.h>
#include "lf_hal.h"

void lf_hal_init(void)
{
    PORTB |= (1 << PB4) | (1 << PB0);           /* CS and SS idle high      */
    DDRB  |= (1 << PB4) | (1 << PB0) | (1 << PB1) | (1 << PB2);
    DDRB  &= (uint8_t)~(1 << PB3);              /* MISO in                  */
    PORTD |= (1 << PD4);                        /* RST high (not in reset)  */
    DDRD  |= (1 << PD4);
    DDRE  &= (uint8_t)~(1 << PE6);              /* DIO0 in, no pull-up      */
    PORTE &= (uint8_t)~(1 << PE6);

    /* master, mode 0, MSB first, f/8 with SPI2X = 1 MHz at 8 MHz */
    SPCR = (1 << SPE) | (1 << MSTR) | (1 << SPR0);
    SPSR |= (1 << SPI2X);
}

void lf_hal_select(int on)
{
    if (on) PORTB &= (uint8_t)~(1 << PB4);
    else    PORTB |= (1 << PB4);
}

uint8_t lf_hal_xfer(uint8_t b)
{
    SPDR = b;
    while (!(SPSR & (1 << SPIF))) { }
    return SPDR;
}

void lf_hal_reset_pin(int high)
{
    if (high) PORTD |= (1 << PD4);
    else      PORTD &= (uint8_t)~(1 << PD4);
}

int lf_hal_irq_pin(void)
{
    return (PINE >> PE6) & 1;
}

#endif
