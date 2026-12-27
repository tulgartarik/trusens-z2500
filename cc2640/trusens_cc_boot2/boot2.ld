/* boot2: flash 0x1D000 (4 KB), RAM alti + 1 KB yigin (0x20004C00-0x20005000).
 * 0x20004B00-0x20004BFF (eski uygulamanin RSTLOG + CC2_TEST) kullanilmaz. */
MEMORY
{
    FLASH (RX) : ORIGIN = 0x0001D000, LENGTH = 0x00001000
    SRAM (RWX) : ORIGIN = 0x20000000, LENGTH = 0x00004B00
    STACK (RW) : ORIGIN = 0x20004C00, LENGTH = 0x00000400
}
_estack = ORIGIN(STACK) + LENGTH(STACK);
ENTRY(ResetISR)
SECTIONS
{
    .text : {
        KEEP(*(.vectors))
        *(.text*)
        *(.rodata*)
        . = ALIGN(4);
    } > FLASH
    .ARM.exidx : { *(.ARM.exidx*) } > FLASH
    _ldata = LOADADDR(.data);
    .data : {
        _data = .;
        *(.data*)
        . = ALIGN(4);
        _edata = .;
    } > SRAM AT > FLASH
    .bss (NOLOAD) : {
        _bss = .;
        *(.bss*)
        *(COMMON)
        . = ALIGN(4);
        _ebss = .;
    } > SRAM
}
