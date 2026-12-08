ENTRY(_start)

MEMORY
{
    /* MT6261D Internal SRAM (ARM_BL loads at 0x70006000; 16 KB safe) and
     * External 4 MB PSRAM (at 0x10080000 when EMI_REMAP=2) */
    SRAM  (rwx) : ORIGIN = 0x70006000, LENGTH = 0x00004000
    PSRAM (rwx) : ORIGIN = 0x10080000, LENGTH = 0x00300000
}

SECTIONS
{
    .text : {
        *(.text.entry)
        *(.text*)
        *(.rodata*)
    } > SRAM

    .data : {
        *(.data*)
    } > SRAM

    .bss (NOLOAD) : {
        *(.bss*)
        *(COMMON)
    } > PSRAM
}
