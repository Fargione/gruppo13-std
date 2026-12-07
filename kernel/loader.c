/*
 * Embedded Operating Systems and Architecture course
 * Licensed under the MIT License. See LICENSE in the repository root.
 *
 * Contact: Stefano Di Carlo <stefano.dicarlo@polito.it>
 *
 * Program loader: see kernel/loader.h.
 *
 * `run <name>` (SVC 13) goes through these steps, in this order:
 *   1. read the name from the caller, byte by byte, checking each byte;
 *   2. find the program in the image (kernel/image.c);
 *   3. pick the first free slot;
 *   4. check the whole ELF file (elf_check) and every relocation
 *      (elf_relocate with apply = 0). Nothing is written before this
 *      step has passed, so a bad file changes no slot;
 *   5. zero the program area of the slot, copy the PT_LOAD segments,
 *      add the slot base to every R_ARM_ABS32 word (apply = 1);
 *   6. create the task (given task_program_create) and record which
 *      512-byte subregions hold code, for the W^X MPU region.
 *
 * The ELF file is read in place, in FLASH. Its tables may be anywhere
 * in a damaged file, so every field is read byte by byte (no unaligned
 * word access) and only after its range has been checked against the
 * file size. Every range test is written as "len <= size - off", which
 * cannot overflow.
 */

#include <stdint.h>
#include "kernel/loader.h"
#include "kernel/image.h"
#include "kernel/task.h"
#include "kernel/kprintf.h"

#define SLOT_SIZE       4096u
#define PROGRAM_MAX     3072u   /* code + data + bss; the top 1 KiB is the stack */
#define SUBREGION_SIZE  512u    /* 4 KiB MPU region / 8 subregions */
#define MAX_PHDRS       16u     /* more program headers than this: refused */

#define FLASH_START     0x00000000u
#define FLASH_END       0x00400000u

/* ELF constants (only the ones used). */
#define ET_EXEC         2u
#define EM_ARM          40u
#define PT_LOAD         1u
#define PT_DYNAMIC      2u
#define PT_INTERP       3u
#define PF_X            1u
#define PF_W            2u
#define SHT_SYMTAB      2u
#define SHT_RELA        4u
#define SHT_DYNAMIC     6u
#define SHT_NOBITS      8u
#define SHT_REL         9u
#define SHT_DYNSYM      11u
#define SHF_ALLOC       2u
#define R_ARM_ABS32     2u
#define R_ARM_THM_CALL  10u
#define R_ARM_THM_JUMP24 30u

#define EHDR_SIZE       52u
#define PHDR_SIZE       32u
#define SHDR_SIZE       40u
#define SYM_SIZE        16u
#define REL_SIZE        8u

extern uint32_t __program_slots_start[];

/* What elf_check found out about a valid file. */
struct elf_info {
    uint32_t entry;             /* e_entry (Thumb bit set) */
    uint32_t phoff;             /* program header table */
    uint32_t phnum;
    uint32_t shoff;             /* section header table */
    uint32_t shnum;
    uint32_t code_subregions;   /* 512-byte subregions holding code */
};

/* Little-endian reads, one byte at a time: safe at any alignment. */
static uint32_t rd16( const uint8_t *p )
{
    return (uint32_t) p[0] | ( (uint32_t) p[1] << 8 );
}

static uint32_t rd32( const uint8_t *p )
{
    return (uint32_t) p[0] | ( (uint32_t) p[1] << 8 )
         | ( (uint32_t) p[2] << 16 ) | ( (uint32_t) p[3] << 24 );
}

/* Is [off, off + len) inside [0, size)? Overflow-safe. */
static int fits( uint32_t off, uint32_t len, uint32_t size )
{
    return off <= size && len <= size - off;
}

/* Is [p, p + len) inside [start, end)? Overflow-safe (as in syscall.c). */
static int in_range( uint32_t p, uint32_t len, uint32_t start, uint32_t end )
{
    return p >= start && p <= end && len <= end - p;
}

/* Field `field` of program header i / section header i. Only called
 * after the whole table has been checked to lie inside the file. */
static uint32_t ph( const uint8_t *f, const struct elf_info *in, uint32_t i,
                    uint32_t field )
{
    return rd32( f + in->phoff + i * PHDR_SIZE + field );
}

static uint32_t sh( const uint8_t *f, const struct elf_info *in, uint32_t i,
                    uint32_t field )
{
    return rd32( f + in->shoff + i * SHDR_SIZE + field );
}

/* Program header fields. */
#define P_TYPE   0u
#define P_OFFSET 4u
#define P_VADDR  8u
#define P_FILESZ 16u
#define P_MEMSZ  20u
#define P_FLAGS  24u
/* Section header fields. */
#define SH_TYPE    4u
#define SH_FLAGS   8u
#define SH_ADDR    12u
#define SH_OFFSET  16u
#define SH_SIZE    20u
#define SH_LINK    24u
#define SH_INFO    28u
#define SH_ENTSIZE 36u

/* Check the ELF header and the program headers. 0 if valid, -1 if not. */
static int elf_check( const uint8_t *f, uint32_t size, struct elf_info *in )
{
    if ( size < EHDR_SIZE )
        return -1;
    /* e_ident: magic, 32-bit, little-endian, version 1. */
    if ( f[0] != 0x7f || f[1] != 'E' || f[2] != 'L' || f[3] != 'F'
         || f[4] != 1 || f[5] != 1 || f[6] != 1 )
        return -1;
    if ( rd16( f + 16 ) != ET_EXEC || rd16( f + 18 ) != EM_ARM
         || rd32( f + 20 ) != 1 || rd16( f + 40 ) != EHDR_SIZE
         || rd16( f + 42 ) != PHDR_SIZE || rd16( f + 46 ) != SHDR_SIZE )
        return -1;

    in->entry = rd32( f + 24 );
    in->phoff = rd32( f + 28 );
    in->shoff = rd32( f + 32 );
    in->phnum = rd16( f + 44 );
    in->shnum = rd16( f + 48 );

    /* Both tables must lie completely inside the file. phnum and shnum
     * are 16-bit values, so the products cannot overflow. */
    if ( in->phnum < 1 || in->phnum > MAX_PHDRS
         || !fits( in->phoff, in->phnum * PHDR_SIZE, size ) )
        return -1;
    if ( !fits( in->shoff, in->shnum * SHDR_SIZE, size ) )
        return -1;

    /* Pass 1 over the segments: each PT_LOAD is consistent, inside the
     * file and inside the 3 KiB program area, and never W and X. */
    uint32_t loads = 0, code_end = 0;
    for ( uint32_t i = 0; i < in->phnum; i++ )
    {
        uint32_t type = ph( f, in, i, P_TYPE );
        if ( type == PT_DYNAMIC || type == PT_INTERP )
            return -1;
        if ( type != PT_LOAD )
            continue;
        uint32_t off = ph( f, in, i, P_OFFSET ), vaddr = ph( f, in, i, P_VADDR );
        uint32_t filesz = ph( f, in, i, P_FILESZ ), memsz = ph( f, in, i, P_MEMSZ );
        uint32_t flags = ph( f, in, i, P_FLAGS );
        if ( filesz > memsz || !fits( off, filesz, size )
             || !fits( vaddr, memsz, PROGRAM_MAX ) )
            return -1;
        if ( ( flags & PF_W ) && ( flags & PF_X ) )
            return -1;                      /* W^X: never both */
        if ( ( flags & PF_X ) && vaddr + memsz > code_end )
            code_end = vaddr + memsz;
        loads++;
    }
    if ( loads == 0 || code_end == 0 )
        return -1;

    /* The code subregions: everything below code_limit is mapped
     * read-only + executable for the program. */
    in->code_subregions = ( code_end + SUBREGION_SIZE - 1 ) / SUBREGION_SIZE;
    uint32_t code_limit = in->code_subregions * SUBREGION_SIZE;

    /* Pass 2: no two segments overlap in memory, and writable segments
     * start above the code subregions. */
    for ( uint32_t i = 0; i < in->phnum; i++ )
    {
        if ( ph( f, in, i, P_TYPE ) != PT_LOAD || ph( f, in, i, P_MEMSZ ) == 0 )
            continue;
        uint32_t a = ph( f, in, i, P_VADDR ), a_end = a + ph( f, in, i, P_MEMSZ );
        if ( ( ph( f, in, i, P_FLAGS ) & PF_W ) && a < code_limit )
            return -1;
        for ( uint32_t j = 0; j < i; j++ )
        {
            if ( ph( f, in, j, P_TYPE ) != PT_LOAD || ph( f, in, j, P_MEMSZ ) == 0 )
                continue;
            uint32_t b = ph( f, in, j, P_VADDR ), b_end = b + ph( f, in, j, P_MEMSZ );
            if ( a < b_end && b < a_end )
                return -1;
        }
    }

    /* The entry point: a Thumb address inside the file-backed part of an
     * executable segment. */
    if ( ( in->entry & 1u ) == 0 )
        return -1;
    uint32_t e = in->entry & ~1u;
    int entry_ok = 0;
    for ( uint32_t i = 0; i < in->phnum; i++ )
    {
        uint32_t vaddr = ph( f, in, i, P_VADDR ), filesz = ph( f, in, i, P_FILESZ );
        if ( ph( f, in, i, P_TYPE ) == PT_LOAD && ( ph( f, in, i, P_FLAGS ) & PF_X )
             && e >= vaddr && filesz >= 2 && e - vaddr <= filesz - 2 )
            entry_ok = 1;
    }
    return entry_ok ? 0 : -1;
}

/* File offset of the len bytes at program address `site`, if they lie in
 * the file-backed part of one PT_LOAD segment; otherwise -1 (as uint32_t). */
static uint32_t site_in_file( const uint8_t *f, const struct elf_info *in,
                              uint32_t site, uint32_t len )
{
    for ( uint32_t i = 0; i < in->phnum; i++ )
    {
        if ( ph( f, in, i, P_TYPE ) != PT_LOAD )
            continue;
        uint32_t vaddr = ph( f, in, i, P_VADDR ), filesz = ph( f, in, i, P_FILESZ );
        if ( site >= vaddr && fits( site - vaddr, len, filesz ) )
            return ph( f, in, i, P_OFFSET ) + ( site - vaddr );
    }
    return 0xffffffffu;
}

/* Go through every relocation section. With apply = 0 only check:
 * section types, REL tables, symbol tables, symbols, relocation types
 * and sites, and that base + word does not overflow for R_ARM_ABS32.
 * With apply = 1 (only after a check pass succeeded, and after the
 * segments were copied to base) add base to every R_ARM_ABS32 word.
 * Returns 0, or -1 for an invalid file. */
static int elf_relocate( const uint8_t *f, uint32_t size,
                         const struct elf_info *in, uint32_t base, int apply )
{
    for ( uint32_t s = 0; s < in->shnum; s++ )
    {
        uint32_t type = sh( f, in, s, SH_TYPE );
        if ( type == SHT_RELA || type == SHT_DYNAMIC || type == SHT_DYNSYM )
            return -1;                      /* not in the accepted ELF subset */
        if ( type != SHT_REL )
            continue;

        /* The REL table itself. */
        uint32_t rel_off = sh( f, in, s, SH_OFFSET ), rel_size = sh( f, in, s, SH_SIZE );
        if ( sh( f, in, s, SH_ENTSIZE ) != REL_SIZE || rel_size % REL_SIZE != 0
             || !fits( rel_off, rel_size, size ) )
            return -1;

        /* sh_link: its symbol table. */
        uint32_t link = sh( f, in, s, SH_LINK ), target = sh( f, in, s, SH_INFO );
        if ( link >= in->shnum || target >= in->shnum )
            return -1;
        uint32_t sym_off = sh( f, in, link, SH_OFFSET ), sym_size = sh( f, in, link, SH_SIZE );
        if ( sh( f, in, link, SH_TYPE ) != SHT_SYMTAB
             || sh( f, in, link, SH_ENTSIZE ) != SYM_SIZE
             || !fits( sym_off, sym_size, size ) )
            return -1;
        uint32_t nsyms = sym_size / SYM_SIZE;

        /* sh_info: the section the records apply to. Records for a
         * section that is not loaded (debug information) are ignored. */
        if ( ( sh( f, in, target, SH_FLAGS ) & SHF_ALLOC ) == 0 )
            continue;
        if ( sh( f, in, target, SH_TYPE ) == SHT_NOBITS )
            return -1;                      /* no relocations in BSS */
        uint32_t t_addr = sh( f, in, target, SH_ADDR ), t_size = sh( f, in, target, SH_SIZE );

        for ( uint32_t r = 0; r < rel_size; r += REL_SIZE )
        {
            uint32_t site = rd32( f + rel_off + r );
            uint32_t info = rd32( f + rel_off + r + 4 );
            uint32_t rtype = info & 0xffu, sym = info >> 8;

            /* The symbol must exist and be defined (st_shndx != 0). */
            if ( sym >= nsyms || rd16( f + sym_off + sym * SYM_SIZE + 14 ) == 0 )
                return -1;

            uint32_t align;
            if ( rtype == R_ARM_ABS32 )
                align = 4;
            else if ( rtype == R_ARM_THM_CALL || rtype == R_ARM_THM_JUMP24 )
                align = 2;
            else
            {
                if ( !apply )
                    kprintf( "loader: unsupported relocation type %u\n", rtype );
                return -1;
            }

            /* In an ET_EXEC file r_offset is a program address. The 4
             * bytes must be aligned, inside the target section and inside
             * the file-backed part of a loaded segment. */
            if ( ( site & ( align - 1 ) ) != 0 || site < t_addr
                 || !fits( site - t_addr, 4, t_size ) )
                return -1;
            uint32_t word_off = site_in_file( f, in, site, 4 );
            if ( word_off == 0xffffffffu )
                return -1;

            if ( rtype == R_ARM_ABS32 )
            {
                /* Branches are PC-relative and need no change; absolute
                 * addresses get the slot base added. Adding base keeps
                 * bit 0 (Thumb) of a function pointer as it is. */
                if ( rd32( f + word_off ) > 0xffffffffu - base )
                    return -1;              /* base + word would overflow */
                if ( apply )
                    *(uint32_t *) ( base + site ) += base;   /* site is 4-aligned */
            }
        }
    }
    return 0;
}

/* Copy the checked program into the slot at base. */
static void elf_load( const uint8_t *f, const struct elf_info *in, uint32_t base )
{
    /* Zero the whole program area: BSS, padding, and whatever the
     * previous program left there. */
    for ( uint32_t *p = (uint32_t *) base; p < (uint32_t *) ( base + PROGRAM_MAX ); p++ )
        *p = 0;

    /* Copy the file-backed part of every PT_LOAD segment. */
    for ( uint32_t i = 0; i < in->phnum; i++ )
    {
        if ( ph( f, in, i, P_TYPE ) != PT_LOAD )
            continue;
        const uint8_t *src = f + ph( f, in, i, P_OFFSET );
        uint8_t *dst = (uint8_t *) ( base + ph( f, in, i, P_VADDR ) );
        uint32_t n = ph( f, in, i, P_FILESZ );
        for ( uint32_t k = 0; k < n; k++ )
            dst[k] = src[k];
    }
}

uint32_t sys_image_count_impl( uint32_t a0, uint32_t a1, uint32_t a2 )
{
    (void) a0;
    (void) a1;
    (void) a2;
    return (uint32_t) image_count();
}

uint32_t sys_image_name_impl( uint32_t a0, uint32_t a1, uint32_t a2 )
{
    const struct tcb *t = tcb_current;
    const char *name = image_name( a0 );
    /* The destination must lie in the caller's own partition (FLASH is
     * not writable, so it is not accepted). */
    if ( t == 0 || name == 0 || a2 < 1 || a2 > 16
         || !in_range( a1, a2, t->part_start, t->part_end ) )
        return (uint32_t) -1;

    char *dst = (char *) a1;
    uint32_t i = 0;
    while ( i + 1 < a2 && name[i] != '\0' )
    {
        dst[i] = name[i];
        i++;
    }
    dst[i] = '\0';
    return name[i] == '\0' ? 0 : (uint32_t) -1;     /* -1: name cut short */
}

uint32_t sys_program_run_impl( uint32_t a0, uint32_t a1, uint32_t a2 )
{
    (void) a1;
    (void) a2;
    const struct tcb *t = tcb_current;
    if ( t == 0 )
        return (uint32_t) -1;

    /* 1. Copy the name, one byte at a time: each byte must be in the
     * caller's partition or in FLASH, and a NUL must come within 16
     * bytes. The characters themselves are not checked: a name that
     * cannot exist is simply not found. */
    char name[16];
    uint32_t n = 0;
    for ( ;; )
    {
        uint32_t p = a0 + n;
        if ( p < a0 )
            return (uint32_t) -1;           /* wrapped around */
        if ( !in_range( p, 1, t->part_start, t->part_end )
             && !in_range( p, 1, FLASH_START, FLASH_END ) )
            return (uint32_t) -1;
        name[n] = *(const char *) p;
        if ( name[n] == '\0' )
            break;
        if ( ++n == sizeof( name ) )
            return (uint32_t) -1;           /* no NUL within 16 bytes */
    }
    if ( n == 0 )
        return (uint32_t) -1;               /* empty name */

    /* 2. Find it in the image (-1: invalid image, -2: not found). */
    const uint8_t *file;
    uint32_t size;
    int found = image_find( name, &file, &size );
    if ( found < 0 )
        return (uint32_t) found;

    /* 3. First free slot, in the order 0, 1, 2, 3. */
    unsigned slot = 0;
    while ( slot < PROGRAM_SLOT_COUNT && !task_program_slot_free( slot ) )
        slot++;
    if ( slot == PROGRAM_SLOT_COUNT )
        return (uint32_t) -3;
    uint32_t base = (uint32_t) __program_slots_start + slot * SLOT_SIZE;

    /* 4. Check everything before touching the slot. */
    struct elf_info info;
    if ( elf_check( file, size, &info ) != 0
         || elf_relocate( file, size, &info, base, 0 ) != 0 )
        return (uint32_t) -4;

    /* 5. Load and relocate. */
    elf_load( file, &info, base );
    elf_relocate( file, size, &info, base, 1 );

    /* 6. Start it. The slot (region 1) is read-write and never
     * executable (executable = 0); the code subregions get the W^X code
     * region at each switch to this task (kernel/mpu.c). We are inside
     * SVCall, so PendSV cannot switch to the new task before the field
     * below is set. */
    int id = task_program_create( slot, name, (void ( * )( void )) ( base + info.entry ),
                                  (uint32_t *) ( base + SLOT_SIZE ), 0 );
    if ( id >= 0 )
        tasks[PROGRAM_TASK_FIRST + slot].code_subregions = (uint8_t) info.code_subregions;
    return (uint32_t) id;
}
