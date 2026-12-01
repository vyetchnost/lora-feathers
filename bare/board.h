/* What a bare-metal app needs from a board, beyond lf_hal (radio SPI, pins,
 * delay, millis): start-up of clocks and the tick, and the LED. */
#ifndef BOARD_H
#define BOARD_H
#include <stdint.h>
void board_init(void);
void board_led(int on);
uint16_t board_vbat_mv(void);                   /* battery, mV; 0 if the board can't tell */
#endif
