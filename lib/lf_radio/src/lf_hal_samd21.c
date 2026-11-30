/* lf_hal for the Feather M0 (ATSAMD21G18), straight to the registers.
 * The radio's SPI and pins; timing still comes from lf_hal_arduino.cpp.
 *
 * Feather M0 RFM95 wiring (Adafruit's feather_m0 variant):
 *   radio CS  = D8 = PA06     RST = D4 = PA08     DIO0 = D3 = PA09
 *   SPI on SERCOM4, peripheral function D ("SERCOM-ALT"):
 *   MISO = PA12 (PAD0)   MOSI = PB10 (PAD2)   SCK = PB11 (PAD3)
 */
/* Guard on __arm__, which the compiler itself defines (the M0 is the only
 * ARM board here), rather than on board macros from the core's flags. */
#if defined(__arm__) && !defined(LF_HAL_ARDUINO)

#include "lf_hal.h"
#include "samd21_regs.h"

#define PA 0
#define PB 1
#define CS_PIN   6      /* PA06 */
#define RST_PIN  8      /* PA08 */
#define IRQ_PIN  9      /* PA09 */
#define RADIO_SERCOM 4

/* SPI clock = 48 MHz / (2 * (BAUD + 1)); 23 gives 1 MHz like the Arduino
 * build. The SX1276 takes up to 10 MHz. */
#ifndef LF_SPI_BAUD
#define LF_SPI_BAUD 23
#endif

static void pin_mux(int g, int n, int fn)
{
    uint8_t m = PORT_PMUX(g, n);
    m = (n & 1) ? (uint8_t)((m & 0x0F) | (fn << 4)) : (uint8_t)((m & 0xF0) | fn);
    PORT_PMUX(g, n) = m;
    PORT_PINCFG(g, n) |= PINCFG_PMUXEN;
}

void lf_hal_init(void)
{
    /* chip select and reset: outputs, idle high; DIO0: input */
    PORT_OUTSET(PA) = (1u << CS_PIN) | (1u << RST_PIN);
    PORT_DIRSET(PA) = (1u << CS_PIN) | (1u << RST_PIN);
    PORT_DIRCLR(PA) = 1u << IRQ_PIN;
    PORT_PINCFG(PA, IRQ_PIN) = PINCFG_INEN;

    /* SERCOM4: bus clock on, core clock from generator 0 (48 MHz) */
    PM_APBCMASK |= PM_APBCMASK_SERCOM(RADIO_SERCOM);
    GCLK_CLKCTRL = GCLK_CLKCTRL_ID(GCLK_ID_SERCOM_CORE(RADIO_SERCOM)) |
                   GCLK_CLKCTRL_GEN(0) | GCLK_CLKCTRL_CLKEN;
    while (GCLK_STATUS & GCLK_STATUS_SYNCBUSY) { }

    SPI_CTRLA(RADIO_SERCOM) = SPI_CTRLA_SWRST;
    while (SPI_SYNCBUSY(RADIO_SERCOM) & SPI_SYNCBUSY_SWRST) { }

    /* master, mode 0, MSB first; DO on PAD2 and SCK on PAD3 (DOPO 1),
     * DI on PAD0 (DIPO 0); 8-bit frames, receiver on */
    SPI_CTRLA(RADIO_SERCOM) = SPI_CTRLA_MODE_MASTER | SPI_CTRLA_DOPO(1) | SPI_CTRLA_DIPO(0);
    SPI_CTRLB(RADIO_SERCOM) = SPI_CTRLB_RXEN;
    while (SPI_SYNCBUSY(RADIO_SERCOM) & SPI_SYNCBUSY_CTRLB) { }
    SPI_BAUD(RADIO_SERCOM) = LF_SPI_BAUD;

    pin_mux(PA, 12, PMUX_D);    /* MISO */
    pin_mux(PB, 10, PMUX_D);    /* MOSI */
    pin_mux(PB, 11, PMUX_D);    /* SCK  */

    SPI_CTRLA(RADIO_SERCOM) |= SPI_CTRLA_ENABLE;
    while (SPI_SYNCBUSY(RADIO_SERCOM) & SPI_SYNCBUSY_ENABLE) { }
}

void lf_hal_select(int on)
{
    if (on) PORT_OUTCLR(PA) = 1u << CS_PIN;
    else    PORT_OUTSET(PA) = 1u << CS_PIN;
}

uint8_t lf_hal_xfer(uint8_t b)
{
    while (!(SPI_INTFLAG(RADIO_SERCOM) & SPI_INTFLAG_DRE)) { }
    SPI_DATA(RADIO_SERCOM) = b;
    while (!(SPI_INTFLAG(RADIO_SERCOM) & SPI_INTFLAG_RXC)) { }
    return (uint8_t)SPI_DATA(RADIO_SERCOM);
}

void lf_hal_reset_pin(int high)
{
    if (high) PORT_OUTSET(PA) = 1u << RST_PIN;
    else      PORT_OUTCLR(PA) = 1u << RST_PIN;
}

int lf_hal_irq_pin(void)
{
    return (PORT_IN(PA) >> IRQ_PIN) & 1;
}

#endif
