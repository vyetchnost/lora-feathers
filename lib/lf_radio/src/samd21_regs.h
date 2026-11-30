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

#endif
