/* Linker script for our bare-metal Feather M0 builds (ATSAMD21G18).
 * Flash 256 KB: the SAM-BA bootloader owns the first 8 KB, so we start at
 * 0x2000 and never touch it. RAM 32 KB; the stack grows down from the top. */
MEMORY
{
    FLASH (rx)  : ORIGIN = 0x00002000, LENGTH = 128K - 8K   /* above: the handheld's log */
    RAM   (rwx) : ORIGIN = 0x20000000, LENGTH = 32K
}

ENTRY(Reset_Handler)
_stack_top = ORIGIN(RAM) + LENGTH(RAM);

SECTIONS
{
    .text :
    {
        KEEP(*(.vectors))
        *(.text*)
        *(.rodata*)
        . = ALIGN(4);
    } > FLASH

    .ARM.exidx : { *(.ARM.exidx* .gnu.linkonce.armexidx.*) } > FLASH

    _etext = .;

    .data : AT (_etext)
    {
        . = ALIGN(4);
        _sdata = .;
        *(.ramfunc*)        /* code that runs from RAM, copied with .data */
        *(.data*)
        . = ALIGN(4);
        _edata = .;
    } > RAM

    .bss (NOLOAD) :
    {
        . = ALIGN(4);
        _sbss = .;
        *(.bss*)
        *(COMMON)
        . = ALIGN(4);
        _ebss = .;
    } > RAM

    /* the C library's heap (sbrk) would start here; we don't use one */
    PROVIDE(end = _ebss);
    PROVIDE(_end = _ebss);
}
