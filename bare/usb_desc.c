/* USB descriptors for our CDC-ACM serial port, shared by both chips.
 *
 * VID 0x239A is Adafruit's, with the product IDs their own Arduino cores
 * use for these boards (0x800B Feather M0, 0x800C Feather 32u4), so the
 * host treats them as it always has. The strings are ours, and they
 * decide the /dev/serial/by-id name: "...lora-feathers_Feather_M0_bare...". */
#include <stdint.h>
#include "usb_cdc.h"

#if defined(__arm__)
#define PID_LO 0x0B
#define PRODUCT_STR "Feather M0 bare"
#else
#define PID_LO 0x0C
#define PRODUCT_STR "Feather 32u4 bare"
#endif

static const uint8_t device_desc[18] = {
    18, 1,                  /* bLength, DEVICE                         */
    0x00, 0x02,             /* USB 2.0                                 */
    0x02, 0x00, 0x00,       /* class CDC (communications) at device level */
    64,                     /* EP0 max packet                          */
    0x9A, 0x23,             /* VID 0x239A                              */
    PID_LO, 0x80,           /* PID 0x800B / 0x800C                     */
    0x00, 0x01,             /* device release 1.00                     */
    1, 2, 3,                /* manufacturer, product, serial strings   */
    1                       /* one configuration                       */
};

static const uint8_t config_desc[67] = {
    /* configuration: total length 67, 2 interfaces, bus powered, 100 mA */
    9, 2, 67, 0, 2, 1, 0, 0x80, 50,
    /* interface 0: communications, ACM, one endpoint */
    9, 4, 0, 0, 1, 0x02, 0x02, 0x00, 0,
    5, 0x24, 0x00, 0x10, 0x01,          /* CDC header, CDC 1.10           */
    5, 0x24, 0x01, 0x00, 0x01,          /* call management: data on if 1  */
    4, 0x24, 0x02, 0x02,                /* ACM: line coding + line state  */
    5, 0x24, 0x06, 0x00, 0x01,          /* union: master 0, slave 1       */
    7, 5, 0x80 | CDC_EP_NOTIFY, 0x03, 8, 0, 16,     /* interrupt IN, 8 B */
    /* interface 1: data, two bulk endpoints */
    9, 4, 1, 0, 2, 0x0A, 0x00, 0x00, 0,
    7, 5, CDC_EP_OUT, 0x02, CDC_PACKET, 0, 0,       /* bulk OUT          */
    7, 5, 0x80 | CDC_EP_IN, 0x02, CDC_PACKET, 0, 0, /* bulk IN           */
};

static uint8_t str_buf[2 + 2 * 32];

/* ASCII to a USB string descriptor (UTF-16LE). */
static usb_blob make_string(const char *s)
{
    usb_blob b;
    uint8_t n = 0;
    while (s[n] && n < 32) { str_buf[2 + 2 * n] = (uint8_t)s[n]; str_buf[3 + 2 * n] = 0; n++; }
    str_buf[0] = (uint8_t)(2 + 2 * n);
    str_buf[1] = 3;
    b.p = str_buf;
    b.len = str_buf[0];
    return b;
}

usb_blob usb_descriptor(uint8_t type, uint8_t index)
{
    static const uint8_t lang[4] = { 4, 3, 0x09, 0x04 };   /* en-US */
    usb_blob none = { 0, 0 };
    switch (type) {
    case 1: { usb_blob b = { device_desc, sizeof device_desc }; return b; }
    case 2: { usb_blob b = { config_desc, sizeof config_desc }; return b; }
    case 3:
        if (index == 0) { usb_blob b = { lang, sizeof lang }; return b; }
        if (index == 1) return make_string("lora-feathers");
        if (index == 2) return make_string(PRODUCT_STR);
        if (index == 3) return make_string("0001");
        return none;
    default:
        return none;            /* incl. device qualifier: full speed only */
    }
}
