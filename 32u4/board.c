/* Feather 32u4, bare metal: clock, watchdog, the 1 ms tick, the LED, and
 * lf_hal's timing functions (the radio's SPI and pins are in lf_hal_avr.c).
 *
 * The C runtime start-up (vectors, stack, .data/.bss) is avr-libc's, which
 * ships with the compiler; no Arduino core. */
#include <stdint.h>
#include <avr/io.h>
#include <avr/interrupt.h>
#include <avr/wdt.h>
#include "../lib/lf_radio/src/lf_hal.h"
#include "../bare/board.h"

static volatile uint32_t ms;

/* The bootloader leaves the program through a watchdog reset, and after a
 * watchdog reset the watchdog stays on (WDRF keeps WDE set) with a short
 * timeout. Turn it off before anything else runs, from .init3, ahead of
 * the .data copy and main(). */
void wdt_off(void) __attribute__((naked, used, section(".init3")));
void wdt_off(void)
{
    MCUSR = 0;
    wdt_disable();
}

ISR(TIMER0_COMPA_vect) { ms++; }

void board_init(void)
{
    /* 8 MHz crystal, no prescaler (the fuse value; set it anyway) */
    CLKPR = (1 << CLKPCE);
    CLKPR = 0;

    /* the bootloader leaves the USB controller detached; keep it quiet */
    USBCON = (1 << FRZCLK);

    /* Timer0 CTC: 8 MHz / 64 / 125 = 1 kHz */
    TCCR0A = (1 << WGM01);
    TCCR0B = (1 << CS01) | (1 << CS00);
    OCR0A = 124;
    TIMSK0 = (1 << OCIE0A);

    DDRC |= (1 << PC7);                     /* LED, D13 */
    PORTC &= (uint8_t)~(1 << PC7);
    sei();
}

void board_led(int on)
{
    if (on) PORTC |= (1 << PC7);
    else    PORTC &= (uint8_t)~(1 << PC7);
}

uint32_t lf_hal_millis(void)
{
    uint32_t v;
    uint8_t s = SREG;
    cli();                                  /* 32-bit read, 8-bit CPU */
    v = ms;
    SREG = s;
    return v;
}

void lf_hal_delay_ms(uint16_t d)
{
    uint32_t t0 = lf_hal_millis();
    while (lf_hal_millis() - t0 < d) { }
}

/* Battery: the Feather 32u4 has a divider (2 x 100k) from the LiPo to D9,
 * which is PB5 = ADC12. AVcc (3.3 V) reference, ADC clock 8 MHz / 64 =
 * 125 kHz; the first conversion after selecting the input is discarded.
 * The ADC is switched off again afterwards. */
uint16_t board_vbat_mv(void)
{
    uint16_t v = 0;
    DIDR2 |= (1 << ADC12D);                 /* no digital input buffer on it */
    ADCSRB = (1 << MUX5);                   /* ADC12 = MUX5 + MUX4:0 00100 */
    ADMUX = (1 << REFS0) | (1 << MUX2);
    ADCSRA = (1 << ADEN) | (1 << ADPS2) | (1 << ADPS1);
    for (uint8_t i = 0; i < 2; i++) {
        ADCSRA |= (1 << ADSC);
        while (ADCSRA & (1 << ADSC)) { }
        v = ADC;
    }
    ADCSRA = 0;
    return (uint16_t)((uint32_t)v * 2 * 3300 / 1024);
}
