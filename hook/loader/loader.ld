/* loader.ld - XIP loader in the 2 KB zero run at flash 0x8F800 (boot logo rows 314-318). */
OUTPUT_ARCH(arm)
ENTRY(ace_loader_exec)

MEMORY
{
    LOGO_GAP (rx) : ORIGIN = 0x1008F800, LENGTH = 2048
}

SECTIONS
{
    .text : {
        KEEP(*(.text.entry))
        *(.text .text.*)
        *(.rodata .rodata.*)
    } > LOGO_GAP

    /* Flash is read-only at run time: any writable data would be a bug. */
    .data : { *(.data .data.*) } > LOGO_GAP
    .bss  : { *(.bss .bss.* COMMON) } > LOGO_GAP

    /DISCARD/ : { *(.ARM.exidx* .ARM.extab* .comment .note*) }
}

ASSERT(SIZEOF(.data) == 0, "loader must not have .data")
ASSERT(SIZEOF(.bss) == 0, "loader must not have .bss")
ASSERT(ace_loader_exec == 0x1008F800, "ace_loader_exec must be first")
