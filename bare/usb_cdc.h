/* usb_cdc: our USB serial port (CDC-ACM), one implementation per chip
 * (m0/usb_samd21.c, 32u4/usb_avr.c) behind this interface.
 *
 * The host sees a standard modem: Linux cdc_acm, /dev/ttyACMn, the same
 * /dev/serial/by-id naming our tools use. Opening the port at 1200 baud and
 * closing it (DTR low) resets the board into its bootloader, as with the
 * Arduino core, so `make flash` and tools/lf keep working. */
#ifndef USB_CDC_H
#define USB_CDC_H
#include <stdint.h>

void usb_init(void);
int  usb_cdc_getc(void);                        /* -1 if nothing waiting   */
void usb_cdc_putc(uint8_t c);                   /* waits briefly if full   */
void usb_cdc_write(const char *s);
int  usb_cdc_ready(void);                       /* configured and DTR high */

/* shared descriptors (bare/usb_desc.c) */
typedef struct { const uint8_t *p; uint16_t len; } usb_blob;
usb_blob usb_descriptor(uint8_t type, uint8_t index);

/* endpoint numbers, chosen to suit both chips' endpoint layouts */
#define CDC_EP_NOTIFY 1         /* interrupt IN  0x81 */
#define CDC_EP_OUT    2         /* bulk OUT      0x02 */
#define CDC_EP_IN     3         /* bulk IN       0x83 */
#define CDC_PACKET    64
#endif
