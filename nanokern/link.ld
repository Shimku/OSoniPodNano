/* nanokern: started by shim.S at 0x09001000 (where Linux's zImage goes) */
ENTRY(_start)
SECTIONS
{
    . = 0x09001000;
    .text : { KEEP(*(.text.entry)) *(.text*) }
    __text_end = .;
    .rodata : { *(.rodata*) }
    .data : { *(.data*) }
    . = ALIGN(16);
    __bss_start = .;
    .bss : { *(.bss*) *(COMMON) }
    . = ALIGN(16);
    __bss_end = .;
    . = ALIGN(4096);
    __kernel_end = .;
    ASSERT(__kernel_end <= 0x09f00000, "nanokern reaches the device tree")
}
