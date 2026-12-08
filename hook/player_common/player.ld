/* player.ld - aceplayer.bin is linked at 0 and relocated by the loader
 * (link with -q so R_ARM_ABS32 relocations survive into the ELF). */
OUTPUT_ARCH(arm)
ENTRY(_ace_head)

SECTIONS
{
    . = 0;
    .text : {
        KEEP(*(.text.head))
        *(.text .text.*)
        *(.rodata .rodata.*)
        . = ALIGN(4);
    }
    .data : {
        *(.data .data.*)
        . = ALIGN(4);
    }
    _ace_image_end = .;
    .bss (NOLOAD) : {
        *(.bss .bss.* COMMON)
        . = ALIGN(4);
    }
    _ace_bss_end = .;

    /* Anything else (.got, .plt, ...) is rejected by acetool.py mkplayer. */
    /DISCARD/ : { *(.ARM.exidx* .ARM.extab* .comment .note*) }
}
