/*
 * Embedded Operating Systems and Architecture course
 * Licensed under the MIT License. See LICENSE in the repository root.
 *
 * Contact: Stefano Di Carlo <stefano.dicarlo@polito.it>
 *
 * Program loader: system calls 11 to 13. They run inside the SVCall
 * exception, on behalf of the calling task (tcb_current), with the
 * caller's r0..r2 as arguments; the result becomes the caller's r0.
 */
#ifndef LOADER_H
#define LOADER_H

#include <stdint.h>

/* SVC 11: number of programs in the image (1..32), or -1. */
uint32_t sys_image_count_impl( uint32_t a0, uint32_t a1, uint32_t a2 );

/* SVC 12: a0 = index, a1 = destination, a2 = capacity (1..16).
 * Copy the name with its NUL; 0, or -1 on any error (a name that does
 * not fit is still copied in part, NUL-terminated). */
uint32_t sys_image_name_impl( uint32_t a0, uint32_t a1, uint32_t a2 );

/* SVC 13: a0 = program name. Load the program into the first free slot
 * and start it. Task id, or -1 (bad name/image), -2 (not found),
 * -3 (no free slot), -4 (invalid program file). */
uint32_t sys_program_run_impl( uint32_t a0, uint32_t a1, uint32_t a2 );

#endif /* LOADER_H */
