/*
 * Embedded Operating Systems and Architecture course
 * Licensed under the MIT License. See LICENSE in the repository root.
 *
 * Contact: Stefano Di Carlo <stefano.dicarlo@polito.it>
 *
 * Startup code of a loaded program. The kernel enters a program at
 * _start, unprivileged, with sp = top of its slot. There is nothing to
 * set up: the loader has already copied .data and zeroed .bss.
 * _start calls main; when main returns, the program ends exactly as if
 * it had called sys_exit() (SVC 4). It never returns.
 *
 * It is placed in .text.start so that the program linker script
 * (programs/program.ld) can put it first.
 */
    .syntax unified
    .cpu cortex-m3
    .thumb

    .section .text.start,"ax",%progbits
    .global _start
    .type _start, %function
    .thumb_func
_start:
    bl main                     /* main(); its result is ignored */
    bl sys_exit                 /* end the program (SVC 4), never returns */
    b .                         /* not reached */
    .size _start, . - _start
