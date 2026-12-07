/*
 * Embedded Operating Systems and Architecture course
 * Licensed under the MIT License. See LICENSE in the repository root.
 *
 * Contact: Stefano Di Carlo <stefano.dicarlo@polito.it>
 *
 * The MPU (Memory Protection Unit): the hardware that decides which
 * addresses unprivileged code may touch. The kernel uses two regions:
 *   region 0: all of FLASH, read-only for tasks (code and constants);
 *   region 1: the partition of the task that runs now, read-write.
 * Everything else is off limits to tasks. The kernel (privileged) keeps
 * the normal full memory map.
 */
#ifndef MPU_H
#define MPU_H

#include <stdint.h>

/* Set up region 0 (FLASH) and switch the MPU on. Called once by main(). */
void mpu_init( void );

/* Point region 1 at the partition [base, base + size).
 * size must be a power of two (at least 32), and base a multiple of
 * size. Called by the kernel just before it starts a task. */
void mpu_set_task_region( uint32_t base, uint32_t size, int executable );

/* W^X for loaded programs (project). Point region 2 at the 4 KiB slot
 * at base, enabling only its lowest `subregions` 512-byte subregions
 * (the program's code): read-only + executable for the task, read-write
 * for the kernel. Region 2 has a higher number than region 1, so it wins
 * where they overlap; in the disabled subregions region 1 (read-write,
 * execute-never) applies. subregions = 0 switches region 2 off. */
void mpu_set_code_region( uint32_t base, unsigned subregions );

#endif /* MPU_H */
