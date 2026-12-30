/* OM-5 Mk1 (E144) fw1200 core linker script.
 * Resource Record 0 ends at 0xa36638ce, next record starts at 0xa3791000.
 * Loader reads CORE.BIN into 0xa3670000 (cached 0x63670000), body starts at 0x63670010.
 * Ceiling 0x636e0000 reserves 448 KB for core+stack; arena starts at 0xa36e0000..0xa377f800 (~638 KB)
 * or right after __image_end rounded up to 4 KB (>= ARENA_LO). */
OUTPUT_ARCH(mn10300)
ENTRY(_start)

MEMORY
{
    ram (rwx) : ORIGIN = 0x63670010, LENGTH = 0x636e0000 - 0x63670010
}

SECTIONS
{
    .text : { *(.text.start) *(.text .text.*) } > ram
    .rodata : { *(.rodata .rodata.*) } > ram
    .data.cpu_shared : {
        . = ALIGN(64);
        *(.data.cpu_shared)
        . = ALIGN(64);
    } > ram
    .data : { *(.data .data.*) . = ALIGN(4); } > ram
    .bss (NOLOAD) : {
        ___bss_start = .;
        *(.bss .bss.* COMMON)
        . = ALIGN(4);
        ___bss_end = .;
    } > ram
    .stack (NOLOAD) : {
        . = ALIGN(16);
        ___stack_bottom = .;
        . += 0x4000;
        ___stack_top = .;
        ___image_end = .;
    } > ram
    /DISCARD/ : { *(.comment) *(.note*) }
}
ASSERT(___image_end <= 0x636e0000, "core: image with stack does not fit below the module arena")
