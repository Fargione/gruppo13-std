/*
 * Embedded Operating Systems and Architecture course
 * Licensed under the MIT License. See LICENSE in the repository root.
 *
 * Contact: Stefano Di Carlo <stefano.dicarlo@polito.it>
 *
 * The read-only IMG1 image that QEMU places in FLASH at 0x00200000.
 * The kernel reads it in place: it never writes it and never copies it.
 */
#ifndef IMAGE_H
#define IMAGE_H

#include <stdint.h>

/* Check the whole image (header, directory, names, file ranges).
 * Return the number of programs (1..32), or -1 if the image is invalid. */
int image_count( void );

/* Name of entry index (NUL-terminated, at most 15 characters), or 0 if
 * the image or the index is invalid. */
const char *image_name( unsigned index );

/* Find a program by name. On success store where its file is (in
 * FLASH) and its size, and return 0. Return -1 for an invalid image and
 * -2 if no entry has this name. */
int image_find( const char *name, const uint8_t **file, uint32_t *size );

#endif /* IMAGE_H */
