/*
 * Embedded Operating Systems and Architecture course
 * Licensed under the MIT License. See LICENSE in the repository root.
 *
 * Contact: Stefano Di Carlo <stefano.dicarlo@polito.it>
 *
 * IMG1 reader: see kernel/image.h.
 *
 * Layout (little-endian u32 fields):
 *   header, 20 bytes: magic "IMG1", version, image_size, count,
 *                     directory_offset
 *   directory: count entries of 24 bytes: name[16], offset, size
 *
 * The image is checked completely every time it is used. It is small
 * (at most 32 entries), and being read-only it cannot change, so
 * checking again is cheap and needs no state. The header and the
 * directory entries are word-aligned (directory_offset is a multiple
 * of 4, entries are 24 bytes), so plain word reads are safe once the
 * ranges are checked.
 */

#include <stdint.h>
#include "kernel/image.h"

#define IMAGE_MAGIC     0x31474d49u     /* "IMG1" */
#define IMAGE_VERSION   1u
#define IMAGE_MAX_SIZE  0x00200000u     /* 0x00200000..0x003fffff */
#define HEADER_SIZE     20u
#define ENTRY_SIZE      24u
#define MAX_ENTRIES     32u
#define MIN_FILE_SIZE   40u
#define NAME_SIZE       16u

/* Linker symbol: where QEMU loads build/fs.img. */
extern const uint8_t __fs_image_start[];

struct img_header {
    uint32_t magic;
    uint32_t version;
    uint32_t image_size;
    uint32_t count;
    uint32_t directory_offset;
};

struct img_entry {
    char name[NAME_SIZE];
    uint32_t offset;
    uint32_t size;
};

static const struct img_header *header( void )
{
    return ( const struct img_header * ) __fs_image_start;
}

static const struct img_entry *entry( unsigned index )
{
    return ( const struct img_entry * )
        ( __fs_image_start + header()->directory_offset + index * ENTRY_SIZE );
}

/* Length of a valid name (1..15 characters from A-Z a-z 0-9 _ -,
 * then NUL), or 0 if the name is invalid. */
static unsigned name_length( const char *name )
{
    unsigned n = 0;
    while ( n < NAME_SIZE && name[n] != '\0' )
    {
        char c = name[n];
        if ( !( ( c >= 'A' && c <= 'Z' ) || ( c >= 'a' && c <= 'z' )
                || ( c >= '0' && c <= '9' ) || c == '_' || c == '-' ) )
            return 0;
        n++;
    }
    return n < NAME_SIZE ? n : 0;   /* no NUL in 16 bytes: invalid */
}

/* Compare two names up to their NUL (both at most 16 bytes). */
static int name_equal( const char *a, const char *b )
{
    for ( unsigned i = 0; i < NAME_SIZE; i++ )
    {
        if ( a[i] != b[i] )
            return 0;
        if ( a[i] == '\0' )
            return 1;
    }
    return 1;
}

int image_count( void )
{
    const struct img_header *h = header();

    if ( h->magic != IMAGE_MAGIC || h->version != IMAGE_VERSION )
        return -1;
    if ( h->image_size < HEADER_SIZE || h->image_size > IMAGE_MAX_SIZE )
        return -1;
    if ( h->count < 1 || h->count > MAX_ENTRIES )
        return -1;
    if ( h->directory_offset < HEADER_SIZE || ( h->directory_offset & 3u ) != 0 )
        return -1;
    /* count <= 32, so count * 24 cannot overflow; the sum is written as
     * "fits in what is left" so it cannot overflow either. */
    uint32_t dir_size = h->count * ENTRY_SIZE;
    if ( h->directory_offset > h->image_size
         || dir_size > h->image_size - h->directory_offset )
        return -1;
    uint32_t contents_start = ( h->directory_offset + dir_size + 3u ) & ~3u;

    for ( unsigned i = 0; i < h->count; i++ )
    {
        const struct img_entry *e = entry( i );
        if ( name_length( e->name ) == 0 )
            return -1;
        if ( ( e->offset & 3u ) != 0 || e->size < MIN_FILE_SIZE )
            return -1;
        if ( e->offset < contents_start || e->offset > h->image_size
             || e->size > h->image_size - e->offset )
            return -1;
        for ( unsigned j = 0; j < i; j++ )
        {
            const struct img_entry *o = entry( j );
            if ( name_equal( e->name, o->name ) )
                return -1;          /* duplicate name */
            /* Both ranges are inside the image, so the ends cannot
             * overflow. Two ranges overlap when each starts before the
             * other ends. */
            if ( e->offset < o->offset + o->size
                 && o->offset < e->offset + e->size )
                return -1;          /* overlapping files */
        }
    }
    return (int) h->count;
}

const char *image_name( unsigned index )
{
    int count = image_count();
    if ( count < 0 || index >= (unsigned) count )
        return 0;
    return entry( index )->name;
}

int image_find( const char *name, const uint8_t **file, uint32_t *size )
{
    int count = image_count();
    if ( count < 0 )
        return -1;
    for ( unsigned i = 0; i < (unsigned) count; i++ )
    {
        const struct img_entry *e = entry( i );
        if ( name_equal( name, e->name ) )
        {
            *file = __fs_image_start + e->offset;
            *size = e->size;
            return 0;
        }
    }
    return -2;
}
