/* Our startup for the Feather M0: vector table and reset handler.
 * The bootloader jumps to the reset handler at 0x2004 with its own clock
 * setup still running; board_init() (board.c) takes over from there. */
#include <stdint.h>
#include "../lib/lf_radio/src/samd21_regs.h"

extern uint32_t _etext, _sdata, _edata, _sbss, _ebss, _stack_top;
extern int main(void);
void Reset_Handler(void);
void SysTick_Handler(void);

static void Default_Handler(void)
{
    for (;;) { }                    /* an unexpected interrupt: stop here */
}

void NMI_Handler(void)       __attribute__((weak, alias("Default_Handler")));
void HardFault_Handler(void) __attribute__((weak, alias("Default_Handler")));
void SVC_Handler(void)       __attribute__((weak, alias("Default_Handler")));
void PendSV_Handler(void)    __attribute__((weak, alias("Default_Handler")));
void USB_Handler(void)       __attribute__((weak, alias("Default_Handler")));

/* 16 Cortex-M0+ entries, then the SAMD21's 28 peripheral interrupts
 * (datasheet table 11-3). Only USB (7) gets a name for now. */
__attribute__((section(".vectors"), used))
static void (*const vectors[16 + 28])(void) = {
    (void (*)(void))&_stack_top,
    Reset_Handler,
    NMI_Handler,
    HardFault_Handler,
    0, 0, 0, 0, 0, 0, 0,
    SVC_Handler,
    0, 0,
    PendSV_Handler,
    SysTick_Handler,
    Default_Handler, Default_Handler, Default_Handler, Default_Handler,   /* 0-3   */
    Default_Handler, Default_Handler, Default_Handler, USB_Handler,       /* 4-7   */
    Default_Handler, Default_Handler, Default_Handler, Default_Handler,   /* 8-11  */
    Default_Handler, Default_Handler, Default_Handler, Default_Handler,   /* 12-15 */
    Default_Handler, Default_Handler, Default_Handler, Default_Handler,   /* 16-19 */
    Default_Handler, Default_Handler, Default_Handler, Default_Handler,   /* 20-23 */
    Default_Handler, Default_Handler, Default_Handler, Default_Handler,   /* 24-27 */
};

void Reset_Handler(void)
{
    uint32_t *src = &_etext, *dst = &_sdata;
    while (dst < &_edata) *dst++ = *src++;      /* initialised data to RAM */
    for (dst = &_sbss; dst < &_ebss; ) *dst++ = 0;  /* zero the rest      */
    SCB_VTOR = (uint32_t)vectors;               /* our table, not the bootloader's */
    main();
    for (;;) { }
}
