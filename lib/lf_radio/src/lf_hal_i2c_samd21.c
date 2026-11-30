/* lf_i2c on the Feather M0's SERCOM3, straight to the registers: the I2C
 * master behind the OLED wing and the STEMMA QT fuel gauge.
 *
 *   SDA = PA22 (SERCOM3 PAD0)   SCL = PA23 (SERCOM3 PAD1), function C.
 *   Pull-ups are on the wing and the gauge board.
 *
 * Polled, 100 kHz (the LC709203F is an SMBus part). Smart mode is off, so
 * each received byte is acknowledged with an explicit READ command, the
 * last one with NACK and STOP: the sequence the datasheet describes and
 * the Arduino core's Wire follows. SDA hold time 300-600 ns, which SMBus
 * parts (the fuel gauge) need. Every wait has a time limit, so a missing
 * or stuck device gives an error instead of a hang.
 */
#if defined(__arm__) && !defined(LF_HAL_ARDUINO)

#include "lf_i2c.h"
#include "lf_hal.h"
#include "samd21_regs.h"

#define S 3                     /* SERCOM3 */
#define PA 0
#define SDA_PIN 22
#define SCL_PIN 23

/* f_SCL = f_GCLK / (10 + 2*BAUD + f_GCLK*t_rise); 48 MHz, ~125 ns rise:
 * BAUD = 48e6/(2*100e3) - 5 - 3 = 232 gives 100 kHz. */
#ifndef LF_I2C_BAUD
#define LF_I2C_BAUD 232
#endif
/* SMBus allows a device to hold SCL low for up to 25 ms */
#define TIMEOUT_MS 30

uint8_t lf_i2c_err;

static void sysop(void) { while (I2CM_SYNCBUSY(S) & I2CM_SYNCBUSY_SYSOP) { } }

static void cmd(uint32_t c, int nack)
{
    uint32_t b = I2CM_CTRLB(S) & ~(I2CM_CTRLB_CMD_MASK | I2CM_CTRLB_ACKACT);
    if (nack) b |= I2CM_CTRLB_ACKACT;
    I2CM_CTRLB(S) = b | I2CM_CTRLB_CMD(c);
    sysop();
}

static void stop(void) { cmd(I2CM_CMD_STOP, 1); }

/* Wait for MB or SB; returns the flags, 0 on timeout. */
static uint8_t wait_flags(void)
{
    uint32_t t0 = lf_hal_millis();
    uint8_t f;
    while (!((f = I2CM_INTFLAG(S)) & (I2CM_INTFLAG_MB | I2CM_INTFLAG_SB)))
        if (lf_hal_millis() - t0 > TIMEOUT_MS) return 0;
    return f;
}

/* After a timeout or bus error, put the bus state back to idle. */
static int fail(uint8_t why)
{
    lf_i2c_err = why;
    if ((I2CM_STATUS(S) & I2CM_BUSSTATE_MASK) == I2CM_STATUS_BUSSTATE(I2CM_BUSSTATE_OWNER))
        stop();
    I2CM_STATUS(S) = I2CM_STATUS_BUSSTATE(I2CM_BUSSTATE_IDLE);
    sysop();
    return -1;
}

static void pin_mux_c(int n)
{
    uint8_t m = PORT_PMUX(PA, n);
    m = (n & 1) ? (uint8_t)((m & 0x0F) | (PMUX_C << 4)) : (uint8_t)((m & 0xF0) | PMUX_C);
    PORT_PMUX(PA, n) = m;
    PORT_PINCFG(PA, n) |= PINCFG_PMUXEN;
}

void lf_i2c_begin(void)
{
    PM_APBCMASK |= PM_APBCMASK_SERCOM(S);
    GCLK_CLKCTRL = GCLK_CLKCTRL_ID(GCLK_ID_SERCOM_CORE(S)) |
                   GCLK_CLKCTRL_GEN(0) | GCLK_CLKCTRL_CLKEN;
    while (GCLK_STATUS & GCLK_STATUS_SYNCBUSY) { }

    I2CM_CTRLA(S) = I2CM_CTRLA_SWRST;
    while (I2CM_SYNCBUSY(S) & I2CM_SYNCBUSY_SWRST) { }

    I2CM_CTRLA(S) = I2CM_CTRLA_MODE | I2CM_CTRLA_SDAHOLD(2);
    I2CM_BAUD(S) = LF_I2C_BAUD;
    I2CM_CTRLA(S) |= I2CM_CTRLA_ENABLE;
    while (I2CM_SYNCBUSY(S) & I2CM_SYNCBUSY_ENABLE) { }

    /* the bus state starts "unknown" and the master won't start until it
     * is forced to idle */
    I2CM_STATUS(S) = I2CM_STATUS_BUSSTATE(I2CM_BUSSTATE_IDLE);
    sysop();

    pin_mux_c(SDA_PIN);
    pin_mux_c(SCL_PIN);
}

/* Address phase. Writing ADDR sends START, or a repeated START when we
 * still own the bus from a write without STOP. */
static int start(uint8_t addr, int rd)
{
    uint8_t f;
    uint32_t t0 = lf_hal_millis();
    /* wait for the bus to be idle (after the last STOP) or still ours */
    for (;;) {
        uint16_t bs = I2CM_STATUS(S) & I2CM_BUSSTATE_MASK;
        if (bs == I2CM_STATUS_BUSSTATE(I2CM_BUSSTATE_IDLE) ||
            bs == I2CM_STATUS_BUSSTATE(I2CM_BUSSTATE_OWNER)) break;
        if (lf_hal_millis() - t0 > TIMEOUT_MS) return fail(I2C_BUS);
    }
    I2CM_ADDR(S) = ((uint32_t)addr << 1) | (rd ? 1u : 0u);
    f = wait_flags();
    if (!f) return fail(I2C_TIMEOUT);
    if (I2CM_STATUS(S) & (I2CM_STATUS_BUSERR | I2CM_STATUS_ARBLOST)) return fail(I2C_BUS);
    if (I2CM_STATUS(S) & I2CM_STATUS_RXNACK) { stop(); lf_i2c_err = I2C_ADDR_NACK; return -1; }
    if (rd && !(f & I2CM_INTFLAG_SB)) return fail(I2C_BAD_READ);
    return 0;
}

int lf_i2c_write(uint8_t addr, const uint8_t *buf, uint8_t n, int stop_after)
{
    if (start(addr, 0)) return -1;
    for (uint8_t i = 0; i < n; i++) {
        I2CM_DATA(S) = buf[i];
        if (!wait_flags()) return fail(I2C_TIMEOUT);
        if (I2CM_STATUS(S) & (I2CM_STATUS_BUSERR | I2CM_STATUS_ARBLOST)) return fail(I2C_BUS);
        if (I2CM_STATUS(S) & I2CM_STATUS_RXNACK) { stop(); lf_i2c_err = I2C_DATA_NACK; return -1; }
    }
    if (stop_after) stop();
    lf_i2c_err = I2C_OK;
    return 0;
}

int lf_i2c_probe(uint8_t addr)
{
    return lf_i2c_write(addr, 0, 0, 1);
}

int lf_i2c_read(uint8_t addr, uint8_t *buf, uint8_t n)
{
    if (!n) return 0;
    if (start(addr, 1)) return -1;      /* the first byte is in when SB sets */
    for (uint8_t i = 0; i < n; i++) {
        if (i) {
            cmd(I2CM_CMD_READ, 0);      /* ACK the last byte, clock in the next */
            if (!(wait_flags() & I2CM_INTFLAG_SB)) return fail(I2C_BAD_READ);
        }
        if (i == n - 1) {
            /* NACK the final byte and STOP, set before reading DATA */
            uint32_t b = I2CM_CTRLB(S) & ~I2CM_CTRLB_CMD_MASK;
            I2CM_CTRLB(S) = b | I2CM_CTRLB_ACKACT;
            sysop();
        }
        buf[i] = I2CM_DATA(S);
    }
    stop();
    lf_i2c_err = I2C_OK;
    return 0;
}

#endif
