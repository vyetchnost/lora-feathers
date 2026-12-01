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

/* NVMCTRL: erase commands (22.8) */
#define NVMCTRL_CTRLA        REG16(0x41004000)
#define NVMCTRL_CMD_ER       0xA502u            /* CMDEX key | erase row     */
#define NVMCTRL_INTFLAG      REG8(0x41004014)
#define NVMCTRL_INTFLAG_READY 0x01
#define NVMCTRL_STATUS       REG16(0x41004018)
#define NVMCTRL_ADDR         REG32(0x4100401C) /* in 16-bit words           */
#define NVMCTRL_CMD_WP       0xA504u            /* write page from page buffer */
#define NVMCTRL_CMD_PBC      0xA544u            /* clear the page buffer       */
#define NVMCTRL_CMD_INVALL   0xA546u            /* invalidate the read cache   */
#define NVMCTRL_CTRLB_MANW   (1u << 7)          /* page writes only on command */
#define NVM_PAGE             64
#define NVM_ROW              256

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

/* More clock gates and IDs for USB */
#define PM_AHBMASK           REG32(0x40000414)
#define PM_AHBMASK_USB       (1u << 6)
#define PM_APBBMASK          REG32(0x4000041C)
#define PM_APBBMASK_USB      (1u << 5)
#define GCLK_ID_USB          0x06
#define PMUX_G               6                  /* USB D-/D+ on PA24/PA25 */

/* NVIC and reset */
#define NVIC_ISER            REG32(0xE000E100)
#define SCB_AIRCR            REG32(0xE000ED0C)
#define SCB_AIRCR_RESET      0x05FA0004u        /* VECTKEY | SYSRESETREQ */
#define USB_IRQn             7

/* USB device (32.8) */
#define USB_BASE             0x41005000u
#define USB_CTRLA            REG8(USB_BASE + 0x00)
#define USB_SYNCBUSY         REG8(USB_BASE + 0x02)
#define USB_CTRLB            REG16(USB_BASE + 0x08)
#define USB_DADD             REG8(USB_BASE + 0x0A)
#define USB_INTENSET         REG16(USB_BASE + 0x18)
#define USB_INTFLAG          REG16(USB_BASE + 0x1C)
#define USB_EPINTSMRY        REG16(USB_BASE + 0x20)
#define USB_DESCADD          REG32(USB_BASE + 0x24)
#define USB_PADCAL           REG16(USB_BASE + 0x28)
#define USB_EPCFG(n)         REG8(USB_BASE + 0x100 + 0x20 * (n))
#define USB_EPSTATUSCLR(n)   REG8(USB_BASE + 0x104 + 0x20 * (n))
#define USB_EPSTATUSSET(n)   REG8(USB_BASE + 0x105 + 0x20 * (n))
#define USB_EPSTATUS(n)      REG8(USB_BASE + 0x106 + 0x20 * (n))
#define USB_EPINTFLAG(n)     REG8(USB_BASE + 0x107 + 0x20 * (n))
#define USB_EPINTENSET(n)    REG8(USB_BASE + 0x109 + 0x20 * (n))
#define USB_CTRLA_SWRST      0x01
#define USB_CTRLA_ENABLE     0x02
#define USB_CTRLB_DETACH     0x0001
#define USB_DADD_ADDEN       0x80
#define USB_INT_EORST        (1u << 3)
#define EPCFG_TYPE0(t)       ((uint8_t)(t))         /* bank 0 = OUT     */
#define EPCFG_TYPE1(t)       ((uint8_t)((t) << 4))  /* bank 1 = IN      */
#define EP_CONTROL 1
#define EP_BULK    3
#define EP_INTR    4
#define EPST_DTGLOUT         0x01
#define EPST_DTGLIN          0x02
#define EPST_STALLRQ0        0x10
#define EPST_STALLRQ1        0x20
#define EPST_BK0RDY          0x40
#define EPST_BK1RDY          0x80
#define EPINT_TRCPT0         0x01
#define EPINT_TRCPT1         0x02
#define EPINT_RXSTP          0x10
#define PCK_SIZE_64          (3u << 28)
#define PCK_MULTI(n)         ((uint32_t)(n) << 14)
#define PCK_COUNT_MASK       0x3FFFu
/* factory USB pad calibration, NVM software calibration row (9.3.2) */
#define NVM_SW_CALIB         0x00806020u

/* SERCOM in I2C master mode (27.8), same SERCOM_BASE as SPI */
#define I2CM_CTRLA(n)        REG32(SERCOM_BASE(n) + 0x00)
#define I2CM_CTRLB(n)        REG32(SERCOM_BASE(n) + 0x04)
#define I2CM_BAUD(n)         REG32(SERCOM_BASE(n) + 0x0C)
#define I2CM_INTFLAG(n)      REG8(SERCOM_BASE(n) + 0x18)
#define I2CM_STATUS(n)       REG16(SERCOM_BASE(n) + 0x1A)
#define I2CM_SYNCBUSY(n)     REG32(SERCOM_BASE(n) + 0x1C)
#define I2CM_ADDR(n)         REG32(SERCOM_BASE(n) + 0x24)
#define I2CM_DATA(n)         REG8(SERCOM_BASE(n) + 0x28)
#define I2CM_CTRLA_SWRST     (1u << 0)
#define I2CM_CTRLA_ENABLE    (1u << 1)
#define I2CM_CTRLA_MODE      (5u << 2)          /* I2C master            */
#define I2CM_CTRLA_SDAHOLD(x) ((uint32_t)(x) << 20) /* 2: 300-600 ns     */
#define I2CM_CTRLB_SMEN      (1u << 8)
#define I2CM_CTRLB_CMD(x)    ((uint32_t)(x) << 16)
#define I2CM_CTRLB_CMD_MASK  (3u << 16)
#define I2CM_CTRLB_ACKACT    (1u << 18)         /* 1: send NACK          */
#define I2CM_CMD_READ        2                  /* ack/nack, read another */
#define I2CM_CMD_STOP        3
#define I2CM_INTFLAG_MB      0x01               /* master on bus (write) */
#define I2CM_INTFLAG_SB      0x02               /* slave on bus (read)   */
#define I2CM_STATUS_BUSERR   (1u << 0)
#define I2CM_STATUS_ARBLOST  (1u << 1)
#define I2CM_STATUS_RXNACK   (1u << 2)
#define I2CM_STATUS_BUSSTATE(x) ((uint16_t)(x) << 4)
#define I2CM_BUSSTATE_MASK   (3u << 4)
#define I2CM_BUSSTATE_IDLE   1
#define I2CM_BUSSTATE_OWNER  2
#define I2CM_SYNCBUSY_SWRST  0x01
#define I2CM_SYNCBUSY_ENABLE 0x02
#define I2CM_SYNCBUSY_SYSOP  0x04
#define PINCFG_PULLEN        0x04

#endif
