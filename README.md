# Scratch-OS: Loading and Running Programs (big version) — Group 13

Scratch-OS (QEMU `mps2-an385`, Cortex-M3) extended with a shell, an ELF
program loader in the kernel, and W^X memory protection for loaded programs.
It starts from `scratch-os/project-base/`; the given life-cycle and
fault-recovery code is used unchanged.

## Prerequisites

Linux or WSL2 (the test runner uses `select()` on pipes, so it does not work
with native Windows Python):

- ARM GNU toolchain (`arm-none-eabi-gcc`, `arm-none-eabi-readelf`)
- `qemu-system-arm` (machine `mps2-an385`)
- `make`, `python3` (standard library only)
- the course test kit, by default at `../course-material/project/test-kit`
  (override with `make TEST_KIT=/path/to/test-kit test`)

## Commands

| Command | What it does |
|---|---|
| `make` | builds the kernel `build/scratch-os.axf` (and `build/output.map`) |
| `make programs` | builds every program into `build/programs/NAME.elf` |
| `make image` | builds kernel and programs, then runs `python3 tools/mkimage.py image build/fs.img NAME=PROGRAM.elf ...` |
| `make run` | starts QEMU with the kernel and `build/fs.img` at `0x00200000` (stop with `Ctrl-C`) |
| `make debug` | same, paused, with a GDB server on `:1234` |
| `make test-image` | builds `build/test-kit/big/fs.img` with the test kit's `generate_fixtures.py` (`print_plain` first) |
| `make test` | runs the big suite: expected `SUMMARY suite=big passed=14 failed=0 total=14` |
| `make clean` | removes `build/` |

Typical sequence: `make clean && make image && make test && make run`.

## Repository layout

```text
boot/ drivers/ include/ lib/ scripts/   from the project base
kernel/image.c/.h      IMG1 reader (in place, in FLASH)
kernel/loader.c/.h     ELF check, load, relocation; SVC 11, 12, 13
kernel/project.c       task_project_configure(): configures the shell task
kernel/mpu.c, task.c   + MPU region 2 for the code of loaded programs (W^X)
src/shell.c            the shell task (unprivileged; becomes shell.o)
programs/crt0.s        program startup: _start -> main -> sys_exit
programs/program.ld    program linker script (address 0, two PT_LOADs)
programs/*.c           the test-kit programs packed into the image
tools/mkimage.py       host tool (command `image`)
build/fs.img           the delivered IMG1 image (all programs above)
build/scratch-os.axf   the delivered kernel
```

## Programs

Each program is compiled and linked on its own (`Makefile`, `PROG_*`
variables): its source, `programs/crt0.s`, and its own copies of
`lib/printf.c`, `lib/format.c`, `lib/syscalls.s` compiled into
`build/programs/lib/`, plus `libgcc`. Nothing is shared with the kernel.
Flags: `-mthumb -mcpu=cortex-m3 -O0 -fno-unwind-tables`, linked with
`-T programs/program.ld -nostdlib --emit-relocs -z max-page-size=4`.

`program.ld` links at address 0 with two explicit segments:

- `text` (R+X): `_start` first, `.text*`, `.rodata*`;
- `data` (R+W): `.data*`, `.bss*`, starting at the next 512-byte boundary,
  so code and data never share a 512-byte MPU subregion.

The resulting ELFs contain only `R_ARM_ABS32`, `R_ARM_THM_CALL` and
`R_ARM_THM_JUMP24` relocations in loaded sections (check with
`arm-none-eabi-readelf -r build/programs/NAME.elf`).

Image names: `globals_bss_const.c` is `global_state`,
`thumb_function_pointer.c` is `thumb_ptr`, `nonzero_slot_relocation.c` is
`nonzero_slot`; the others keep their file name.

## Host tool

`python3 tools/mkimage.py image OUT NAME=PROGRAM.elf [...]` copies each ELF
byte for byte, puts the directory at byte 20, aligns each file to 4 bytes with
zero padding, and sets `image_size` to the end of the last file. Before
writing anything it refuses (through `argparse`, exit status 2): no programs,
more than 32, bad or duplicate names, unreadable files, files shorter than 40
bytes or not 32-bit little-endian ARM `ET_EXEC` ELF files, and images over
2 MiB. On success it prints `IMG1: OUT (N bytes, C programs)`.

## Kernel design

### Image (`kernel/image.c`)

The image is read in place at `__fs_image_start` (`0x00200000`) and checked
completely on every use: magic, version, `image_size` in `[20, 2 MiB]`,
`count` in `[1, 32]`, aligned `directory_offset >= 20`, directory inside the
image, names (1–15 characters of `[A-Za-z0-9_-]`, NUL within 16 bytes,
unique), file offsets aligned, sizes `>= 40`, files after the directory,
inside the image and not overlapping. Checking again each time needs no
state and costs little (at most 32 entries); the image is read-only, so the
result never changes. All range tests are overflow-safe (`len <= end - off`).

### System calls (`kernel/loader.c`)

- **11** `sys_image_count`: `image_count()`, or `-1`.
- **12** `sys_image_name(index, buf, cap)`: `-1` for invalid image/index,
  `cap` outside `1..16`, or `[buf, buf + cap)` not in the caller's partition;
  otherwise copies the name (a prefix, NUL-terminated, and `-1` if it does
  not fit).
- **13** `sys_program_run(name)`, in this order: the name is copied byte by
  byte, each byte in the caller's partition or in FLASH, NUL within 16 bytes,
  non-empty (`-1`); image lookup (`-1` invalid image, `-2` not found); first
  free slot (`-3`); full ELF check (`-4`); load; `task_program_create(slot,
  name, base + entry, base + 4096, 0)`.

### ELF check and load (B1)

Every field is read byte by byte (damaged files may put tables at any
alignment) and only after its range has been checked against the file size.

- ELF header: magic, `ELFCLASS32`, little-endian, version 1, `ET_EXEC`,
  `EM_ARM`, `e_version` 1, header sizes 52/32/40; program header table
  (1–16 entries) and section header table inside the file.
- Program headers: `PT_DYNAMIC`/`PT_INTERP` refused. Each `PT_LOAD`:
  `filesz <= memsz`, file range inside the file, `[vaddr, vaddr + memsz)`
  inside `[0, 3072)` (this also limits code + data + BSS to 3072 bytes and
  leaves 1 KiB of stack under `base + 4096`), never both W and X; segments do
  not overlap; writable segments start above the code subregions.
- Entry: bit 0 set, `entry & ~1` inside the file-backed part of an
  executable segment.
- Sections: `SHT_RELA`, `SHT_DYNAMIC`, `SHT_DYNSYM` refused. Each `SHT_REL`:
  entry size 8, table inside the file, `sh_link` a `SHT_SYMTAB` with entry
  size 16 inside the file, `sh_info` a valid section. Records for a
  non-allocated target (debug info) are ignored. For an allocated target
  (which must not be `SHT_NOBITS`), each record: symbol index valid and
  symbol defined; type `R_ARM_ABS32` (site 4-aligned) or
  `R_ARM_THM_CALL`/`R_ARM_THM_JUMP24` (site 2-aligned), otherwise
  `loader: unsupported relocation type <N>` and refusal; the 4-byte site
  (`r_offset` is a program address in `ET_EXEC`) inside the target section
  and inside the file-backed part of a `PT_LOAD`; for `R_ARM_ABS32`,
  `word + base` must not overflow.

Only after all of this has passed does the loader touch the slot: it zeroes
`[base, base + 3072)` (BSS, padding, leftovers of the previous program),
copies the file part of every `PT_LOAD`, and adds `base` to every
`R_ARM_ABS32` word (the linker already stored `S + A` relative to 0; bit 0
of Thumb pointers is kept). Branches are PC-relative and are not changed.
A refused file therefore never changes a slot.

### MPU and W^X (B2)

| Region | Area | Unprivileged access |
|---|---|---|
| 0 (base) | FLASH 4 MiB | read + execute |
| 1 (base) | partition of the running task (the slot, for a program) | read/write, execute-never (`executable = 0`) |
| 2 (new) | same 4 KiB slot, only the code subregions enabled (SRD) | read-only + execute; privileged read/write |

`n = ceil(code_end / 512)` subregions hold code and `SRD = ~((1 << n) - 1)`.
Region 2 has the higher number, so it wins over region 1 in the code
subregions; in the disabled subregions region 1 applies. Result: code is
R+X, data, BSS and stack are R+W+XN. A write to code gives
`MemManage ... CFSR=0x82 address=...`, a jump into data
`MemManage ... CFSR=0x1`; both are recovered by the given fault code.

`struct tcb` has a new field `code_subregions` (0 for shell and idle), set by
the loader right after `task_program_create` (still inside SVCall, so PendSV
cannot run the task before). `task_start_first` and `task_switch_context`
call the new `mpu_set_code_region()` after `mpu_set_task_region()`, which
programs region 2 for a program or switches it off for every other task, so
a previous program's code region never stays active.

### Shell (`src/shell.c`)

A static unprivileged task in `0x20000000..0x20000fff`, configured by
`task_project_configure()` in `kernel/project.c`. It prints `scratch> `,
reads with `sys_read()` (sleeping one tick with `task_delay(1)` when no byte
is waiting), echoes at most 31 stored characters, ends a line at CR or LF.
Commands are exactly `help`, `ls`, `run <name>`; everything else prints
`error: unknown command`. After a successful `run` it waits with
`sys_program_wait()` and ignores the status. Its buffers are on its own stack.

### Output order (change to the given UART driver)

Tasks write through the interrupt-driven send buffer, while `kprintf`
(loader line, exit and fault messages) writes by polling from inside an
exception where the UART interrupt cannot run. Without care a kernel line
could overtake bytes still in the buffer (shell echo, program output). The
new `uart_flush()` (`drivers/uart.c`) sends the waiting bytes by polling, and
`kprintf` calls it first.

## Changes to given files

`kernel/syscall.c` (table entries 11–13), `kernel/task.h` (TCB field),
`kernel/task.c` (region 2 at start and at each switch), `kernel/mpu.c/.h`
(`mpu_set_code_region`), `drivers/uart.c/.h` (`uart_flush`),
`kernel/kprintf.c` (flush first), `src/tasks.h` (`shell_main`), `Makefile`
(program, image and test rules). The given life cycle (`task_program_create`,
SVC 14, `task_finish_current`, `task_fault_current`, `fault_dispatch`) is
unchanged.

## Known limits

- At most 16 program headers per ELF; programs must fit in 3072 bytes.
- Only the three relocation types required by the assignment.
- The shell has no line editing.

## Demo procedure

1. `make image && make run`, then `help` and `ls`.
2. Normal loading: `run print_plain`, `run global_state` (data, BSS, const).
3. Relocation in a slot other than 0: `run nonzero_slot` (child `thumb_ptr`
   in slot 1, base `0x20003000`, id 5). Show the relocations with
   `arm-none-eabi-readelf -r build/programs/thumb_ptr.elf`; in GDB
   (`make debug`, then `gdb-multiarch build/scratch-os.axf`,
   `target remote :1234`) use
   `add-symbol-file build/programs/thumb_ptr.elf 0x20003000`.
4. Refusal of bad input: `make test-image`, then
   `qemu-system-arm -machine mps2-an385 -monitor null -nographic -serial stdio -kernel build/scratch-os.axf -device loader,file=build/test-kit/big/fs.img,addr=0x00200000,force-raw=on`
   and `run bad_magic`, `run truncated_elf`, `run bad_rel_type`, `run too_large`.
5. Fault recovery: `run kernel_store`, then `run print_plain` (slot 0
   reused, id 8).
6. W^X: `run wx_write_code` (CFSR=0x82) and `run wx_exec_data` (CFSR=0x1).
7. `make test`: 14/14.
