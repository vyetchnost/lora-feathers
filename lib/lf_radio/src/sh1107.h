/* sh1107: our driver for the 128x64 OLED FeatherWing (SH1107, I2C 0x3C).
 * The panel is natively 64 columns x 128 rows; we draw in landscape,
 * 128 wide x 64 tall, into a 1 KB framebuffer and send it with oled_show(). */
#ifndef SH1107_H
#define SH1107_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

#define OLED_W 128
#define OLED_H 64

int  oled_init(uint8_t addr);                   /* 0 ok                       */
void oled_clear(void);
void oled_pixel(int x, int y, int on);
int  oled_text(int x, int y, const char *s, int scale);  /* 5x8 cells; returns end x */
void oled_hline(int x0, int x1, int y);
void oled_show(void);                           /* push the framebuffer       */
void oled_contrast(uint8_t c);

#ifdef __cplusplus
}
#endif
#endif
