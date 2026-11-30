/* samd21_regs.h: the ATSAMD21G18 registers we touch, from the SAM D21
 * datasheet (DS40001882), written out by hand instead of pulling in the
 * vendor CMSIS headers, so every address in this project is visible here. */
#ifndef SAMD21_REGS_H
#define SAMD21_REGS_H
#include <stdint.h>

#define REG8(a)  (*(volatile uint8_t  *)(uintptr_t)(a))
#define REG16(a) (*(volatile uint16_t *)(uintptr_t)(a))
#define REG32(a) (*(volatile uint32_t *)(uintptr_t)(a))

/* PM: power manager, APB clock gates (datasheet 16.8) */
#define PM_APBCMASK          REG32(0x40000420)
#define PM_APBCMASK_SERCOM(n) (1u << (2 + (n)))

/* GCLK: generic clocks (15.8) */
#define GCLK_STATUS          REG8(0x40000C01)
#define GCLK_STATUS_SYNCBUSY 0x80
#define GCLK_CLKCTRL         REG16(0x40000C02)
#define GCLK_CLKCTRL_ID(x)   ((uint16_t)(x) & 0x3F)
#define GCLK_CLKCTRL_GEN(x)  ((uint16_t)((x) & 0xF) << 8)
#define GCLK_CLKCTRL_CLKEN   (1u << 14)
#define GCLK_ID_SERCOM_CORE(n) (0x14 + (n))     /* SERCOM0_CORE = 0x14 */

/* PORT: I/O pin controller, group 0 = PA, 1 = PB (23.8) */
#define PORT_BASE(g)         (0x41004400u + 0x80u * (g))
#define PORT_DIRCLR(g)       REG32(PORT_BASE(g) + 0x04)
#define PORT_DIRSET(g)       REG32(PORT_BASE(g) + 0x08)
#define PORT_OUTCLR(g)       REG32(PORT_BASE(g) + 0x14)
#define PORT_OUTSET(g)       REG32(PORT_BASE(g) + 0x18)
#define PORT_IN(g)           REG32(PORT_BASE(g) + 0x20)
#define PORT_PMUX(g, n)      REG8(PORT_BASE(g) + 0x30 + ((n) >> 1))
#define PORT_PINCFG(g, n)    REG8(PORT_BASE(g) + 0x40 + (n))
#define PINCFG_PMUXEN        0x01
#define PINCFG_INEN          0x02
#define PMUX_C               2                  /* SERCOM          */
#define PMUX_D               3                  /* SERCOM-ALT      */

/* SERCOM in SPI master mode (26.8) */
#define SERCOM_BASE(n)       (0x42000800u + 0x400u * (n))
#define SPI_CTRLA(n)         REG32(SERCOM_BASE(n) + 0x00)
#define SPI_CTRLB(n)         REG32(SERCOM_BASE(n) + 0x04)
#define SPI_BAUD(n)          REG8(SERCOM_BASE(n) + 0x0C)
#define SPI_INTFLAG(n)       REG8(SERCOM_BASE(n) + 0x18)
#define SPI_SYNCBUSY(n)      REG32(SERCOM_BASE(n) + 0x1C)
#define SPI_DATA(n)          REG32(SERCOM_BASE(n) + 0x28)
#define SPI_CTRLA_SWRST      (1u << 0)
#define SPI_CTRLA_ENABLE     (1u << 1)
#define SPI_CTRLA_MODE_MASTER (3u << 2)
#define SPI_CTRLA_DOPO(x)    ((uint32_t)(x) << 16)
#define SPI_CTRLA_DIPO(x)    ((uint32_t)(x) << 20)
#define SPI_CTRLB_RXEN       (1u << 17)
#define SPI_INTFLAG_DRE      0x01
#define SPI_INTFLAG_RXC      0x04
#define SPI_SYNCBUSY_SWRST   0x01
#define SPI_SYNCBUSY_ENABLE  0x02
#define SPI_SYNCBUSY_CTRLB   0x04

/* NVMCTRL: flash wait states (22.8.2); 1 is needed above 24 MHz at 3.3 V */
#define NVMCTRL_CTRLB        REG32(0x41004004)
#define NVMCTRL_CTRLB_RWS(x) ((uint32_t)(x) << 1)

/* PM: APBA gates (GCLK, SYSCTRL live on APBA) */
#define PM_APBAMASK          REG32(0x40000418)
#define PM_APBAMASK_GCLK     (1u << 3)

/* SYSCTRL: oscillators (17.8) */
#define SYSCTRL_PCLKSR       REG32(0x4000080C)
#define PCLKSR_XOSC32KRDY    (1u << 1)
#define PCLKSR_DFLLRDY       (1u << 4)
#define PCLKSR_DFLLLCKF      (1u << 6)
#define PCLKSR_DFLLLCKC      (1u << 7)
#define SYSCTRL_XOSC32K      REG16(0x40000814)
#define XOSC32K_ENABLE       (1u << 1)
#define XOSC32K_XTALEN       (1u << 2)
#define XOSC32K_EN32K        (1u << 3)
#define XOSC32K_STARTUP(x)   ((uint16_t)(x) << 8)
#define SYSCTRL_DFLLCTRL     REG16(0x40000824)
#define DFLLCTRL_ENABLE      (1u << 1)
#define DFLLCTRL_MODE        (1u << 2)      /* closed loop               */
#define DFLLCTRL_QLDIS       (1u << 9)
#define DFLLCTRL_WAITLOCK    (1u << 11)
#define SYSCTRL_DFLLMUL      REG32(0x4000082C)
#define DFLLMUL_MUL(x)       ((uint32_t)(x))
#define DFLLMUL_FSTEP(x)     ((uint32_t)(x) << 16)
#define DFLLMUL_CSTEP(x)     ((uint32_t)(x) << 26)

/* GCLK: control and generators (15.8) */
#define GCLK_CTRL            REG8(0x40000C00)
#define GCLK_CTRL_SWRST      0x01
#define GCLK_GENCTRL         REG32(0x40000C04)
#define GCLK_GENCTRL_ID(x)   ((uint32_t)(x))
#define GCLK_GENCTRL_SRC(x)  ((uint32_t)(x) << 8)
#define GCLK_GENCTRL_GENEN   (1u << 16)
#define GCLK_GENCTRL_IDC     (1u << 17)
#define GCLK_SRC_XOSC32K     5
#define GCLK_SRC_DFLL48M     7
#define GCLK_GENDIV          REG32(0x40000C08)
#define GCLK_GENDIV_ID(x)    ((uint32_t)(x))
#define GCLK_ID_DFLL48       0x00

/* Cortex-M0+ core: SysTick and the vector table offset */
#define SYST_CSR             REG32(0xE000E010)
#define SYST_RVR             REG32(0xE000E014)
#define SYST_CVR             REG32(0xE000E018)
#define SCB_VTOR             REG32(0xE000ED08)

#endif
