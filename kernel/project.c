/*
 * Embedded Operating Systems and Architecture course
 * Licensed under the MIT License. See LICENSE in the repository root.
 *
 * Contact: Stefano Di Carlo <stefano.dicarlo@polito.it>
 *
 * Project hook: the strong definition of task_project_configure(),
 * called by task_start_first(). It configures the static shell task
 * with its partition, taken from the linker script. Kept out of
 * src/shell.c on purpose: this is kernel (privileged) code, while
 * shell.o holds only the unprivileged shell.
 */

#include <stdint.h>
#include "kernel/task.h"
#include "src/tasks.h"

/* Addresses defined by scripts/mps2_m3.ld (only their address matters). */
extern uint32_t _shell_part_start[], _shell_stack_top[], _shell_part_end[];
extern uint32_t _shell_data_start[], _shell_data_end[];
extern const uint32_t _shell_data_load[];

void task_project_configure( void )
{
    task_configure_shell( "shell", shell_main, _shell_stack_top,
                          (uint32_t) _shell_part_start, (uint32_t) _shell_part_end,
                          _shell_data_start, _shell_data_end, _shell_data_load );
}
