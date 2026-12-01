/* usb_cdc on the SAMD21's USB device controller, interrupt driven.
 *
 * The controller moves packets by DMA to and from RAM buffers named in an
 * endpoint descriptor table (DESCADD). Per endpoint: bank 0 is OUT (host
 * to us), bank 1 is IN. A bank is handed to the hardware by its BKnRDY
 * status bit: for OUT, *clearing* BK0RDY means "buffer empty, receive into
 * it"; for IN, *setting* BK1RDY means "buffer full, send it".
 *
 * Flow control comes free: when the receive ring can't take another
 * packet we leave the OUT bank full, and the controller NAKs the host. */
#include <stdint.h>
#include <string.h>
#include "../lib/lf_radio/src/samd21_regs.h"
#include "../bare/usb_cdc.h"

typedef struct {
    volatile uint32_t addr;
    volatile uint32_t pcksize;
    volatile uint16_t extreg;
    volatile uint8_t  status_bk;
    uint8_t           reserved[5];
} usb_bank;

typedef struct { usb_bank bank[2]; } usb_ep_desc;

static usb_ep_desc ep_desc[4] __attribute__((aligned(4)));
static uint8_t ep0_out[64] __attribute__((aligned(4)));
static uint8_t ep0_in[128] __attribute__((aligned(4)));
static uint8_t cdc_out[CDC_PACKET] __attribute__((aligned(4)));
static uint8_t cdc_in[CDC_PACKET] __attribute__((aligned(4)));

#define RING 512
static volatile uint8_t rx[RING], tx[RING];
static volatile uint16_t rx_head, rx_tail, tx_head, tx_tail;
static volatile uint8_t configured, dtr, in_busy, out_held;
/* Set when output waited 50 ms and nothing moved: the cable was pulled
 * (the controller can't tell us) or the terminal stopped reading. Output
 * is then dropped at once until the host takes a packet again. */
static volatile uint8_t tx_stalled;
static volatile uint8_t pending_addr, ep0_expect_out, want_bootloader;
static uint8_t line_coding[7] = { 0x00, 0xC2, 0x01, 0x00, 0, 0, 8 };  /* 115200 8N1 */

/* ---------------------------------------------------------------- EP0 */

static void ep0_arm_out(void)
{
    ep_desc[0].bank[0].addr = (uint32_t)ep0_out;
    ep_desc[0].bank[0].pcksize = PCK_SIZE_64 | PCK_MULTI(64);
    USB_EPSTATUSCLR(0) = EPST_BK0RDY;
}

static void ep0_send(const uint8_t *p, uint16_t n)
{
    if (n > sizeof ep0_in) n = sizeof ep0_in;
    if (n) memcpy(ep0_in, p, n);
    ep_desc[0].bank[1].addr = (uint32_t)ep0_in;
    ep_desc[0].bank[1].pcksize = PCK_SIZE_64 | n;   /* multi-packet IN */
    USB_EPSTATUSSET(0) = EPST_BK1RDY;
}

static void ep0_stall(void)
{
    USB_EPSTATUSSET(0) = EPST_STALLRQ0 | EPST_STALLRQ1;
}

/* ---------------------------------------------------------------- CDC endpoints */

static void cdc_arm_out(void)
{
    ep_desc[CDC_EP_OUT].bank[0].addr = (uint32_t)cdc_out;
    ep_desc[CDC_EP_OUT].bank[0].pcksize = PCK_SIZE_64 | PCK_MULTI(CDC_PACKET);
    USB_EPSTATUSCLR(CDC_EP_OUT) = EPST_BK0RDY;
}

static uint16_t rx_free(void) { return (uint16_t)(RING - 1 - ((rx_head - rx_tail) & (RING - 1))); }

static void tx_kick(void)                       /* called with USB IRQ masked or from it */
{
    uint16_t n = 0;
    if (in_busy || !configured) return;
    while (tx_tail != tx_head && n < CDC_PACKET) {
        cdc_in[n++] = tx[tx_tail];
        tx_tail = (tx_tail + 1) & (RING - 1);
    }
    if (!n) return;
    ep_desc[CDC_EP_IN].bank[1].addr = (uint32_t)cdc_in;
    ep_desc[CDC_EP_IN].bank[1].pcksize = PCK_SIZE_64 | n;
    in_busy = 1;
    USB_EPSTATUSSET(CDC_EP_IN) = EPST_BK1RDY;
    tx_stalled = 0;
}

static void configure_cdc(void)
{
    USB_EPCFG(CDC_EP_NOTIFY) = EPCFG_TYPE1(EP_INTR);
    USB_EPCFG(CDC_EP_OUT) = EPCFG_TYPE0(EP_BULK);
    USB_EPCFG(CDC_EP_IN) = EPCFG_TYPE1(EP_BULK);
    USB_EPSTATUSCLR(CDC_EP_OUT) = EPST_DTGLOUT;
    USB_EPSTATUSCLR(CDC_EP_IN) = EPST_DTGLIN | EPST_BK1RDY;
    USB_EPINTENSET(CDC_EP_OUT) = EPINT_TRCPT0;
    USB_EPINTENSET(CDC_EP_IN) = EPINT_TRCPT1;
    in_busy = 0;
    out_held = 0;
    cdc_arm_out();
    tx_head = tx_tail = 0;                  /* drop output from before */
    tx_stalled = 0;
    configured = 1;
}

/* Into the bootloader, the way Adafruit's core does it on the SAMD21:
 * erase the application's first flash row (our vector table at 0x2000)
 * and reset. Finding no valid program, the bootloader stays and waits for
 * bossac, which rewrites the row along with the rest. (A magic word at the
 * top of RAM, which double-tap uses, didn't survive the reset.)
 *
 * It runs from RAM: placed in .data, copied there at start-up, called with
 * a long call. Interrupts go off first, since the vector table is about to
 * vanish. */
__attribute__((section(".ramfunc"), noinline, long_call))
static void enter_bootloader(void)
{
    __asm volatile ("cpsid i" ::: "memory");
    while (!(NVMCTRL_INTFLAG & NVMCTRL_INTFLAG_READY)) { }
    NVMCTRL_STATUS = 0x001E;                    /* clear old error flags */
    NVMCTRL_ADDR = 0x2000u / 2;
    NVMCTRL_CTRLA = NVMCTRL_CMD_ER;
    while (!(NVMCTRL_INTFLAG & NVMCTRL_INTFLAG_READY)) { }
    SCB_AIRCR = SCB_AIRCR_RESET;
    for (;;) { }
}

/* ---------------------------------------------------------------- control requests */

static void handle_setup(const uint8_t *s)
{
    uint8_t type = s[0], req = s[1];
    uint16_t value = (uint16_t)(s[2] | (s[3] << 8));
    uint16_t length = (uint16_t)(s[6] | (s[7] << 8));
    static const uint8_t zero2[2] = { 0, 0 };
    static uint8_t one;

    if ((type & 0x60) == 0x00) {                /* standard */
        switch (req) {
        case 6: {                               /* GET_DESCRIPTOR */
            usb_blob b = usb_descriptor((uint8_t)(value >> 8), (uint8_t)value);
            if (!b.p) { ep0_stall(); return; }
            ep0_send(b.p, b.len < length ? b.len : length);
            return;
        }
        case 5:                                 /* SET_ADDRESS: after the status stage */
            pending_addr = (uint8_t)(value & 0x7F);
            ep0_send(0, 0);
            return;
        case 9:                                 /* SET_CONFIGURATION */
            if (value) configure_cdc(); else configured = 0;
            one = (uint8_t)value;
            ep0_send(0, 0);
            return;
        case 8:  ep0_send(&one, 1); return;     /* GET_CONFIGURATION */
        case 0:  ep0_send(zero2, 2); return;    /* GET_STATUS */
        case 10: ep0_send(zero2, 1); return;    /* GET_INTERFACE */
        case 1: case 3: case 11:                /* CLEAR/SET_FEATURE, SET_INTERFACE */
            ep0_send(0, 0);
            return;
        }
    } else if ((type & 0x60) == 0x20) {         /* class (CDC) */
        switch (req) {
        case 0x20:                              /* SET_LINE_CODING: 7 bytes follow */
            ep0_expect_out = 1;
            return;
        case 0x21:                              /* GET_LINE_CODING */
            ep0_send(line_coding, 7);
            return;
        case 0x22:                              /* SET_CONTROL_LINE_STATE */
            if ((value & 1) && !dtr) {          /* a terminal just opened the port: */
                tx_head = tx_tail = 0;          /* start it on fresh output, not */
                tx_stalled = 0;                 /* lines saved up while closed   */
                if (in_busy) {                  /* nor a packet left waiting in the */
                    USB_EPSTATUSCLR(CDC_EP_IN) = EPST_BK1RDY;   /* bank; never sent, */
                    in_busy = 0;                /* so the data toggle is unaffected */
                }
            }
            dtr = (uint8_t)(value & 1);
            /* the Arduino convention: closing a port opened at 1200 baud */
            if (!dtr && line_coding[0] == 0xB0 && line_coding[1] == 0x04 &&
                line_coding[2] == 0 && line_coding[3] == 0)
                want_bootloader = 1;
            ep0_send(0, 0);
            return;
        case 0x23:                              /* SEND_BREAK */
            ep0_send(0, 0);
            return;
        }
    }
    ep0_stall();
}

/* ---------------------------------------------------------------- interrupt */

static void bus_reset(void)
{
    USB_DADD = 0;
    configured = 0;
    memset(ep_desc, 0, sizeof ep_desc);
    USB_EPCFG(0) = EPCFG_TYPE0(EP_CONTROL) | EPCFG_TYPE1(EP_CONTROL);
    USB_EPINTENSET(0) = EPINT_RXSTP | EPINT_TRCPT0 | EPINT_TRCPT1;
    ep0_arm_out();
}

void USB_Handler(void)
{
    uint16_t sum;
    uint8_t f;

    if (USB_INTFLAG & USB_INT_EORST) {
        USB_INTFLAG = USB_INT_EORST;
        bus_reset();
    }
    sum = USB_EPINTSMRY;

    if (sum & 1) {
        f = USB_EPINTFLAG(0);
        if (f & EPINT_RXSTP) {
            uint8_t setup[8];
            USB_EPINTFLAG(0) = EPINT_RXSTP | EPINT_TRCPT0;
            memcpy(setup, ep0_out, 8);
            ep0_expect_out = 0;
            handle_setup(setup);
            ep0_arm_out();
        } else if (f & EPINT_TRCPT0) {
            USB_EPINTFLAG(0) = EPINT_TRCPT0;
            if (ep0_expect_out) {               /* SET_LINE_CODING data */
                memcpy(line_coding, ep0_out, 7);
                ep0_expect_out = 0;
                ep0_send(0, 0);
            }
            ep0_arm_out();
        }
        if (f & EPINT_TRCPT1) {
            USB_EPINTFLAG(0) = EPINT_TRCPT1;
            if (pending_addr) {
                USB_DADD = (uint8_t)(USB_DADD_ADDEN | pending_addr);
                pending_addr = 0;
            }
            if (want_bootloader) enter_bootloader();
        }
    }

    if (sum & (1u << CDC_EP_OUT)) {
        USB_EPINTFLAG(CDC_EP_OUT) = EPINT_TRCPT0;
        uint16_t n = (uint16_t)(ep_desc[CDC_EP_OUT].bank[0].pcksize & PCK_COUNT_MASK);
        for (uint16_t i = 0; i < n; i++) {
            rx[rx_head] = cdc_out[i];
            rx_head = (rx_head + 1) & (RING - 1);
        }
        if (rx_free() >= CDC_PACKET) cdc_arm_out();
        else out_held = 1;                      /* NAK until the app reads */
    }

    if (sum & (1u << CDC_EP_IN)) {
        USB_EPINTFLAG(CDC_EP_IN) = EPINT_TRCPT1;
        in_busy = 0;
        tx_kick();
    }

    if (sum & (1u << CDC_EP_NOTIFY))
        USB_EPINTFLAG(CDC_EP_NOTIFY) = 0xFF;
}

/* ---------------------------------------------------------------- API */

static void irq_off(void) { __asm volatile ("cpsid i" ::: "memory"); }
static void irq_on(void)  { __asm volatile ("cpsie i" ::: "memory"); }

void usb_init(void)
{
    uint32_t cal_lo = *(volatile uint32_t *)(NVM_SW_CALIB);
    uint32_t cal_hi = *(volatile uint32_t *)(NVM_SW_CALIB + 4);
    uint32_t transn = (cal_hi >> (45 - 32)) & 0x1F;
    uint32_t transp = (cal_hi >> (50 - 32)) & 0x1F;
    uint32_t trim   = (cal_hi >> (55 - 32)) & 0x07;
    (void)cal_lo;
    if (transn == 0x1F) transn = 5;             /* unprogrammed: datasheet defaults */
    if (transp == 0x1F) transp = 29;
    if (trim == 0x07) trim = 3;

    PM_AHBMASK |= PM_AHBMASK_USB;
    PM_APBBMASK |= PM_APBBMASK_USB;
    GCLK_CLKCTRL = GCLK_CLKCTRL_ID(GCLK_ID_USB) | GCLK_CLKCTRL_GEN(0) | GCLK_CLKCTRL_CLKEN;
    while (GCLK_STATUS & GCLK_STATUS_SYNCBUSY) { }

    /* PA24 = D-, PA25 = D+: peripheral function G */
    PORT_PMUX(0, 24) = (uint8_t)(PMUX_G | (PMUX_G << 4));
    PORT_PINCFG(0, 24) |= PINCFG_PMUXEN;
    PORT_PINCFG(0, 25) |= PINCFG_PMUXEN;

    USB_CTRLA = USB_CTRLA_SWRST;
    while (USB_SYNCBUSY & 0x01) { }
    USB_PADCAL = (uint16_t)(transp | (transn << 6) | (trim << 12));
    USB_DESCADD = (uint32_t)ep_desc;
    USB_CTRLB = USB_CTRLB_DETACH;               /* full speed, not yet attached */
    USB_CTRLA = USB_CTRLA_ENABLE;               /* device mode */
    while (USB_SYNCBUSY & 0x02) { }
    USB_INTENSET = USB_INT_EORST;
    NVIC_ISER = 1u << USB_IRQn;
    USB_CTRLB = 0;                              /* attach: pull-up on D+ */
}

int usb_cdc_ready(void) { return configured && dtr; }

int usb_cdc_getc(void)
{
    int c;
    if (rx_head == rx_tail) return -1;
    c = rx[rx_tail];
    rx_tail = (rx_tail + 1) & (RING - 1);
    if (out_held && rx_free() >= CDC_PACKET) {
        irq_off();
        out_held = 0;
        cdc_arm_out();
        irq_on();
    }
    return c;
}

extern uint32_t lf_hal_millis(void);

void usb_cdc_putc(uint8_t c)
{
    uint32_t t0 = lf_hal_millis();
    uint16_t next = (tx_head + 1) & (RING - 1);
    /* wait for room while a terminal is reading; otherwise drop */
    while (next == tx_tail) {
        if (!usb_cdc_ready() || tx_stalled) return;
        if (lf_hal_millis() - t0 > 50) { tx_stalled = 1; return; }
    }
    tx[tx_head] = c;
    tx_head = next;
    irq_off();
    tx_kick();
    irq_on();
}

void usb_cdc_write(const char *s)
{
    while (*s) {
        if (*s == '\n') usb_cdc_putc('\r');
        usb_cdc_putc((uint8_t)*s++);
    }
}
