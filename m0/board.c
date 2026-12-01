/* Feather M0, bare metal: clocks, the 1 ms tick, the LED, and lf_hal's
 * timing functions (the radio's SPI and pins are in lf_hal_samd21.c).
 *
 * Clocks: the 32.768 kHz crystal feeds generator 1, which the DFLL48M
 * locks to (x1465 = 48.005 MHz); generator 0 (CPU, buses, SERCOMs) runs
 * from the DFLL. This is the sequence the datasheet and the Arduino core
 * both use, written out against our own register header. */
#include <stdint.h>
#include "../lib/lf_radio/src/samd21_regs.h"
#include "../lib/lf_radio/src/lf_hal.h"
#include "../bare/board.h"

#define LED_PIN 17                      /* D13 = PA17 */

static volatile uint32_t ms;

void SysTick_Handler(void) { ms++; }

static void sync(void) { while (GCLK_STATUS & GCLK_STATUS_SYNCBUSY) { } }

static void clock_init(void)
{
    uint32_t n;

    NVMCTRL_CTRLB = (NVMCTRL_CTRLB & ~NVMCTRL_CTRLB_RWS(0xF)) | NVMCTRL_CTRLB_RWS(1);
    PM_APBAMASK |= PM_APBAMASK_GCLK;

    SYSCTRL_XOSC32K = XOSC32K_STARTUP(6) | XOSC32K_XTALEN | XOSC32K_EN32K;
    SYSCTRL_XOSC32K |= XOSC32K_ENABLE;
    for (n = 0; !(SYSCTRL_PCLKSR & PCLKSR_XOSC32KRDY) && n < 2000000; n++) { }

    /* Reset GCLK: generator 0 goes back to the 8 MHz RC oscillator (at its
     * reset /8, 1 MHz), so the DFLL can be reconfigured while unused. */
    GCLK_CTRL = GCLK_CTRL_SWRST;
    while ((GCLK_CTRL & GCLK_CTRL_SWRST) && (GCLK_STATUS & GCLK_STATUS_SYNCBUSY)) { }

    GCLK_GENDIV = GCLK_GENDIV_ID(1);
    GCLK_GENCTRL = GCLK_GENCTRL_ID(1) | GCLK_GENCTRL_SRC(GCLK_SRC_XOSC32K) | GCLK_GENCTRL_GENEN;
    sync();
    GCLK_CLKCTRL = GCLK_CLKCTRL_ID(GCLK_ID_DFLL48) | GCLK_CLKCTRL_GEN(1) | GCLK_CLKCTRL_CLKEN;
    sync();

    /* Errata: enable the DFLL with ONDEMAND clear before writing it. */
    SYSCTRL_DFLLCTRL = DFLLCTRL_ENABLE;
    while (!(SYSCTRL_PCLKSR & PCLKSR_DFLLRDY)) { }
    SYSCTRL_DFLLMUL = DFLLMUL_CSTEP(31) | DFLLMUL_FSTEP(511) | DFLLMUL_MUL(1465);
    while (!(SYSCTRL_PCLKSR & PCLKSR_DFLLRDY)) { }
    SYSCTRL_DFLLCTRL |= DFLLCTRL_MODE | DFLLCTRL_WAITLOCK | DFLLCTRL_QLDIS;
    while (!(SYSCTRL_PCLKSR & PCLKSR_DFLLRDY)) { }
    for (n = 0; n < 2000000; n++)           /* coarse and fine lock */
        if ((SYSCTRL_PCLKSR & (PCLKSR_DFLLLCKC | PCLKSR_DFLLLCKF)) ==
            (PCLKSR_DFLLLCKC | PCLKSR_DFLLLCKF)) break;
    while (!(SYSCTRL_PCLKSR & PCLKSR_DFLLRDY)) { }

    GCLK_GENDIV = GCLK_GENDIV_ID(0);
    GCLK_GENCTRL = GCLK_GENCTRL_ID(0) | GCLK_GENCTRL_SRC(GCLK_SRC_DFLL48M) |
                   GCLK_GENCTRL_IDC | GCLK_GENCTRL_GENEN;
    sync();
}

void board_init(void)
{
    clock_init();
    SYST_RVR = 48000 - 1;                   /* 1 ms at 48 MHz */
    SYST_CVR = 0;
    SYST_CSR = 0x7;                         /* processor clock, interrupt, on */
    PORT_DIRSET(0) = 1u << LED_PIN;
    PORT_OUTCLR(0) = 1u << LED_PIN;
}

void board_led(int on)
{
    if (on) PORT_OUTSET(0) = 1u << LED_PIN;
    else    PORT_OUTCLR(0) = 1u << LED_PIN;
}

uint32_t lf_hal_millis(void) { return ms; }

void lf_hal_delay_ms(uint16_t d)
{
    uint32_t t0 = ms;
    while (ms - t0 < d) { }
}

/* The Feather M0's battery divider is on D9 (PA07), which the OLED wing
 * uses for button A; the handheld has the LC709203F instead. */
uint16_t board_vbat_mv(void) { return 0; }
