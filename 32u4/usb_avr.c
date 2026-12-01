/* usb_cdc on the ATmega32u4's USB controller, interrupt driven.
 *
 * Unlike the SAMD21's DMA, each endpoint here is a FIFO in the controller's
 * own 832-byte DPRAM: select it with UENUM, then read or write bytes through
 * UEDATX. Status bits in UEINTX are cleared by writing 0 to them. The
 * selected endpoint is shared state, so the interrupt handler saves and
 * restores UENUM, and the main-line functions run with interrupts off while
 * they touch endpoint registers.
 *
 * Register and bit names are avr-libc's (they ship with the compiler). */
#include <stdint.h>
#include <avr/io.h>
#include <avr/interrupt.h>
#include <avr/wdt.h>
#include "../bare/usb_cdc.h"

#define RING 128
static volatile uint8_t rx[RING], tx[RING];
static volatile uint8_t rx_head, rx_tail, tx_head, tx_tail;
static volatile uint8_t configured, dtr, out_held;
/* Set when output waited 50 ms and nothing moved (cable pulled, or the
 * terminal stopped reading): drop output at once until a packet goes. */
static volatile uint8_t tx_stalled;
static uint8_t line_coding[7] = { 0x00, 0xC2, 0x01, 0x00, 0, 0, 8 };  /* 115200 8N1 */

/* ---------------------------------------------------------------- helpers */

static void select_ep(uint8_t n) { UENUM = n; }

static void wait_in(void)  { while (!(UEINTX & (1 << TXINI))) { } }
static void clear_in(void) { UEINTX = (uint8_t)~(1 << TXINI); }     /* send the bank */
static void stall(void)    { UECONX = (1 << STALLRQ) | (1 << EPEN); }

static int config_ep(uint8_t n, uint8_t cfg0, uint8_t cfg1)
{
    select_ep(n);
    UECONX = (1 << EPEN);
    UECFG0X = cfg0;
    UECFG1X = cfg1;
    return (UESTA0X & (1 << CFGOK)) != 0;
}

/* Send a control IN data stage in 64-byte packets, trimmed to what the host
 * asked for. Stops early if the host moves on to the status stage. */
static void ep0_send(const uint8_t *p, uint16_t n)
{
    do {
        uint8_t k = n > 64 ? 64 : (uint8_t)n;
        while (!(UEINTX & ((1 << TXINI) | (1 << RXOUTI)))) { }
        if (UEINTX & (1 << RXOUTI)) return;     /* host aborted */
        for (uint8_t i = 0; i < k; i++) UEDATX = p[i];
        p += k; n -= k;
        clear_in();
        if (k < 64) return;                     /* a short packet ends it */
    } while (n);
}

/* Caterina, Adafruit's 32u4 bootloader, stays in bootloader mode after a
 * watchdog reset if it finds 0x7777 at RAM address 0x0800 (newer LUFA
 * builds look at the top of RAM instead; we write both, as the Arduino
 * core decides between them by a signature at the end of flash). */
static void enter_bootloader(void)
{
    cli();
    *(volatile uint16_t *)0x0800 = 0x7777;
    *(volatile uint16_t *)(RAMEND - 1) = 0x7777;
    wdt_enable(WDTO_120MS);
    for (;;) { }
}

/* ---------------------------------------------------------------- control requests */

static void handle_setup(void)
{
    uint8_t s[8];
    for (uint8_t i = 0; i < 8; i++) s[i] = UEDATX;
    UEINTX = (uint8_t)~((1 << RXSTPI) | (1 << RXOUTI) | (1 << TXINI));

    uint8_t type = s[0], req = s[1];
    uint16_t value = (uint16_t)(s[2] | (s[3] << 8));
    uint16_t length = (uint16_t)(s[6] | (s[7] << 8));
    static uint8_t config_value;

    if ((type & 0x60) == 0x00) {                /* standard */
        switch (req) {
        case 6: {                               /* GET_DESCRIPTOR */
            usb_blob b = usb_descriptor((uint8_t)(value >> 8), (uint8_t)value);
            if (!b.p) { stall(); return; }
            ep0_send(b.p, b.len < length ? b.len : length);
            return;
        }
        case 5:                                 /* SET_ADDRESS: ZLP first, then enable */
            UDADDR = (uint8_t)(value & 0x7F);
            clear_in();
            wait_in();
            UDADDR |= (1 << ADDEN);
            return;
        case 9:                                 /* SET_CONFIGURATION */
            config_value = (uint8_t)value;
            if (value) {
                config_ep(CDC_EP_NOTIFY, (3 << 6) | 1, (0 << 4) | (1 << ALLOC));  /* intr IN, 8  */
                config_ep(CDC_EP_OUT,    (2 << 6) | 0, (3 << 4) | (1 << ALLOC));  /* bulk OUT, 64 */
                UEIENX = (1 << RXOUTE);
                config_ep(CDC_EP_IN,     (2 << 6) | 1, (3 << 4) | (1 << ALLOC));  /* bulk IN, 64  */
                UERST = 0x0E; UERST = 0;        /* reset endpoints 1-3 */
                out_held = 0;
                tx_head = tx_tail = 0;                  /* drop output from before */
                tx_stalled = 0;
                configured = 1;
            } else {
                configured = 0;
            }
            select_ep(0);
            clear_in();
            return;
        case 8: wait_in(); UEDATX = config_value; clear_in(); return;   /* GET_CONFIGURATION */
        case 0: wait_in(); UEDATX = 0; UEDATX = 0; clear_in(); return;  /* GET_STATUS */
        case 10: wait_in(); UEDATX = 0; clear_in(); return;             /* GET_INTERFACE */
        case 1: case 3: case 11: clear_in(); return;
        }
    } else if ((type & 0x60) == 0x20) {         /* class (CDC) */
        switch (req) {
        case 0x20:                              /* SET_LINE_CODING */
            while (!(UEINTX & (1 << RXOUTI))) { }
            for (uint8_t i = 0; i < 7; i++) line_coding[i] = UEDATX;
            UEINTX = (uint8_t)~(1 << RXOUTI);
            clear_in();
            return;
        case 0x21:                              /* GET_LINE_CODING */
            ep0_send(line_coding, 7);
            return;
        case 0x22:                              /* SET_CONTROL_LINE_STATE */
            if ((value & 1) && !dtr) {          /* a terminal just opened the port: */
                tx_head = tx_tail = 0;          /* start it on fresh output, not */
                tx_stalled = 0;                 /* lines saved up while closed   */
            }
            dtr = (uint8_t)(value & 1);
            clear_in();
            if (!dtr && line_coding[0] == 0xB0 && line_coding[1] == 0x04 &&
                line_coding[2] == 0 && line_coding[3] == 0) {
                wait_in();                      /* let the status stage go out */
                enter_bootloader();
            }
            return;
        case 0x23:                              /* SEND_BREAK */
            clear_in();
            return;
        }
    }
    stall();
}

/* ---------------------------------------------------------------- interrupts */

ISR(USB_GEN_vect)
{
    uint8_t f = UDINT;
    UDINT = 0;
    if (f & (1 << EORSTI)) {                    /* bus reset: endpoint 0 again */
        configured = 0;
        config_ep(0, 0, (3 << 4) | (1 << ALLOC));  /* control, 64 bytes */
        UEIENX = (1 << RXSTPE);
    }
}

static void tx_kick(void);

ISR(USB_COM_vect)
{
    uint8_t saved = UENUM;

    select_ep(0);
    if (UEINTX & (1 << RXSTPI)) handle_setup();

    select_ep(CDC_EP_OUT);
    if (configured && (UEINTX & (1 << RXOUTI))) {
        uint8_t n = UEBCLX;
        if ((uint8_t)(RING - 1 - (uint8_t)(rx_head - rx_tail) % RING) >= n) {
            UEINTX = (uint8_t)~(1 << RXOUTI);
            while (n--) { rx[rx_head] = UEDATX; rx_head = (uint8_t)((rx_head + 1) % RING); }
            UEINTX = (uint8_t)~(1 << FIFOCON);  /* free the bank */
        } else {
            UEIENX = 0;                         /* hold it: the host gets NAKs */
            out_held = 1;
        }
    }

    select_ep(CDC_EP_IN);
    if (configured && (UEIENX & (1 << TXINE)) && (UEINTX & (1 << TXINI))) {
        UEIENX = 0;
        tx_kick();
    }
    UENUM = saved;
}

/* Copy what's queued into the IN bank and send it. Interrupts off, or
 * called from the handler. */
static void tx_kick(void)
{
    uint8_t n = 0;
    if (!configured) return;
    select_ep(CDC_EP_IN);
    if (!(UEINTX & (1 << RWAL))) { UEIENX = (1 << TXINE); return; }   /* bank busy */
    while (tx_tail != tx_head && n < CDC_PACKET) {
        UEDATX = tx[tx_tail];
        tx_tail = (uint8_t)((tx_tail + 1) % RING);
        n++;
    }
    if (n) {
        UEINTX = (uint8_t)~((1 << TXINI) | (1 << FIFOCON));             /* send */
        tx_stalled = 0;
        if (tx_tail != tx_head) UEIENX = (1 << TXINE);
    }
}

/* ---------------------------------------------------------------- API */

void usb_init(void)
{
    UHWCON = (1 << UVREGE);                     /* the USB pads' 3.3 V regulator */
    USBCON = (1 << USBE) | (1 << FRZCLK);
    PLLCSR = 0;                                 /* 8 MHz crystal: no PLL input divider */
    PLLFRQ = (1 << PDIV3) | (1 << PDIV1) | (1 << PLLUSB);   /* 96 MHz, USB = PLL/2 = 48 */
    PLLCSR = (1 << PLLE);
    while (!(PLLCSR & (1 << PLOCK))) { }
    USBCON = (1 << USBE) | (1 << OTGPADE);      /* clock on, VBUS pad on */
    UDCON = 0;                                  /* full speed, attach */
    UDIEN = (1 << EORSTE);
}

int usb_cdc_ready(void) { return configured && dtr; }

int usb_cdc_getc(void)
{
    int c;
    if (rx_head == rx_tail) {
        if (out_held) {                         /* room again: take the held packet */
            uint8_t s = SREG; cli();
            uint8_t saved = UENUM;
            out_held = 0;
            select_ep(CDC_EP_OUT);
            UEIENX = (1 << RXOUTE);
            UENUM = saved;
            SREG = s;
        }
        return -1;
    }
    c = rx[rx_tail];
    rx_tail = (uint8_t)((rx_tail + 1) % RING);
    return c;
}

extern uint32_t lf_hal_millis(void);

void usb_cdc_putc(uint8_t c)
{
    uint32_t t0 = lf_hal_millis();
    uint8_t next = (uint8_t)((tx_head + 1) % RING);
    while (next == tx_tail) {
        if (!usb_cdc_ready() || tx_stalled) return;
        if (lf_hal_millis() - t0 > 50) { tx_stalled = 1; return; }
    }
    tx[tx_head] = c;
    tx_head = next;
    {
        uint8_t s = SREG; cli();
        uint8_t saved = UENUM;
        tx_kick();
        UENUM = saved;
        SREG = s;
    }
}

void usb_cdc_write(const char *s)
{
    while (*s) {
        if (*s == '\n') usb_cdc_putc('\r');
        usb_cdc_putc((uint8_t)*s++);
    }
}
