/*
 * Embedded Operating Systems and Architecture course
 * Licensed under the MIT License. See LICENSE in the repository root.
 *
 * Contact: Stefano Di Carlo <stefano.dicarlo@polito.it>
 *
 * Linker script of a loaded program. Every program is linked at address 0
 * (the start of whatever slot the loader picks) and keeps its relocations
 * (--emit-relocs), so the loader can move it.
 *
 * Two loadable segments, for W^X:
 *   text: R+X  code and read-only constants, from address 0
 *   data: R+W  .data and .bss, from the next 512-byte boundary
 * The kernel maps the 512-byte MPU subregions that hold the text segment
 * as read-only + executable, and the rest of the slot (data, bss, stack)
 * as read-write + execute-never. That is why data starts on a 512-byte
 * boundary: code and data never share a subregion.
 */

ENTRY(_start)

PHDRS
{
    text PT_LOAD FLAGS(5);      /* PF_R | PF_X */
    data PT_LOAD FLAGS(6);      /* PF_R | PF_W */
}

SECTIONS
{
    . = 0;

    .text :
    {
        KEEP(*(.text.start))    /* _start first, at address 0 */
        *(.text*)
        *(.rodata*)
        . = ALIGN(4);
    } :text

    . = ALIGN(512);             /* first byte after the code subregions */

    .data :
    {
        *(.data*)
        . = ALIGN(4);
    } :data

    .bss (NOLOAD) :
    {
        *(.bss*)
        *(COMMON)
        . = ALIGN(4);
    } :data

    /* Unwind tables are not used (no exceptions) and their PREL31
     * relocations are not supported by the loader. */
    /DISCARD/ :
    {
        *(.ARM.exidx*)
        *(.ARM.extab*)
        *(.comment)
    }
}
