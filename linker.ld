/*
 * HorizonOS 2.0.0 "Aurora Fluent Edition"
 * linker.ld — Скрипт линковки ELF32
 */

ENTRY(_start)

SECTIONS
{
    . = 0x100000;
    kernel_start = .;

    .multiboot ALIGN(4) :
    {
        KEEP(*(.multiboot))
    }

    .text ALIGN(4096) :
    {
        *(.text)
        *(.text.*)
    }

    .rodata ALIGN(4096) :
    {
        *(.rodata)
        *(.rodata.*)
    }

    .data ALIGN(4096) :
    {
        *(.data)
        *(.data.*)
    }

    .bss ALIGN(4096) :
    {
        *(COMMON)
        *(.bss)
        *(.bss.*)
        *(.sbss)
        *(.sbss.*)
    }

    . = ALIGN(4096);
    kernel_end = .;
    _end = .;

    /DISCARD/ :
    {
        *(.note.GNU-stack)
        *(.eh_frame)
        *(.comment)
    }
}
