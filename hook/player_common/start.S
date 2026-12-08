/*
 * start.S - aceplayer.bin image head (shared by all players).
 *
 * offset 0 : Thumb entry. Branches over the header to a trampoline that
 *            tail-jumps to ace_main with r0-r2 and lr untouched.
 * offset 4 : ace_player_hdr (filled in by tools/acetool.py mkplayer).
 * The .word ace_main is an R_ARM_ABS32 relocation the loader applies.
 */
    .syntax unified
    .thumb
    .section .text.head, "ax", %progbits
    .global _ace_head
    .type   _ace_head, %function
_ace_head:
    b       1f
    .balign 4
_ace_hdr:                       @ ace_player_hdr, patched after linking
    .word   0x50454341          @ magic "ACEP"
    .word   2                   @ abi_version (ACE_ABI_VERSION)
    .word   0                   @ image_size
    .word   0                   @ bss_size
    .word   0                   @ reloc_off
    .word   0                   @ reloc_count
    .word   0                   @ checksum
1:
    ldr     r3, 2f
    bx      r3
    .balign 4
2:
    .word   ace_main            @ Thumb bit set by the linker
