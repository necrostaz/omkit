/* OMKit platform extension: image at address 0, relocations kept (-q), core relocates the image at load (tools/mkmod.py
 * --ext). The platform's firmware symbols come from its fw.ld, given to the link as an input script */
OUTPUT_ARCH(mn10300)
ENTRY(_ext_init)

SECTIONS
{
    . = 0;
    .text : { *(.text .text.*) }
    .rodata : { *(.rodata .rodata.*) }
    .data : { *(.data .data.*) . = ALIGN(4); }
    .bss (NOLOAD) : { *(.bss .bss.* COMMON) . = ALIGN(4); }
    /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) }
}
