#include "lf_radio.h"
#include "lf_hal.h"

/* SPI frame: first byte is the address, bit 7 set for a write. */
uint8_t lf_radio_read(uint8_t reg)
{
    uint8_t v;
    lf_hal_select(1);
    lf_hal_xfer(reg & 0x7F);
    v = lf_hal_xfer(0x00);
    lf_hal_select(0);
    return v;
}

void lf_radio_write(uint8_t reg, uint8_t val)
{
    lf_hal_select(1);
    lf_hal_xfer(reg | 0x80);
    lf_hal_xfer(val);
    lf_hal_select(0);
}

/* Datasheet 7.2.2: pull NRESET low for > 100 us, release, wait 5 ms. */
void lf_radio_reset(void)
{
    lf_hal_reset_pin(0);
    lf_hal_delay_ms(1);
    lf_hal_reset_pin(1);
    lf_hal_delay_ms(10);
}

uint8_t lf_radio_begin(void)
{
    lf_hal_init();
    lf_radio_reset();
    return lf_radio_read(REG_VERSION);
}
