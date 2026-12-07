/*
 * Embedded Operating Systems and Architecture course
 * Licensed under the MIT License. See LICENSE in the repository root.
 *
 * Contact: Stefano Di Carlo <stefano.dicarlo@polito.it>
 *
 * The shell: a static task, unprivileged, in its own 4 KiB partition
 * (0x20000000..0x20000fff). It uses only system calls and the small
 * library, never kernel code. Its variables (none static: everything is
 * on its stack) would go to its partition because this file becomes
 * shell.o (see scripts/mps2_m3.ld).
 *
 * Commands: `help`, `ls`, `run <name>`. Anything else, the empty line
 * included, is an unknown command.
 */

#include "src/tasks.h"
#include "lib/printf.h"
#include "lib/syscalls.h"

#define LINE_MAX 31     /* characters stored and echoed per line */

/* Read one line: echo each stored character, keep at most LINE_MAX,
 * drop the rest without echo, end at CR or LF with one newline. */
static unsigned read_line( char *line )
{
    unsigned len = 0;
    for ( ;; )
    {
        int c = sys_read();
        if ( c < 0 )
        {
            task_delay( 1 );            /* nothing yet: sleep one tick */
            continue;
        }
        if ( c == '\r' || c == '\n' )
        {
            write_all( "\n", 1 );
            break;
        }
        if ( len < LINE_MAX )
        {
            line[len++] = (char) c;
            write_all( &line[len - 1], 1 );   /* echo */
        }
    }
    line[len] = '\0';
    return len;
}

static int equal( const char *a, const char *b )
{
    while ( *a != '\0' && *a == *b )
    {
        a++;
        b++;
    }
    return *a == *b;
}

static void cmd_ls( void )
{
    int count = sys_image_count();
    if ( count < 0 )
    {
        printf( "error: no valid image\n" );
        return;
    }
    for ( int i = 0; i < count; i++ )
    {
        char name[16];
        if ( sys_image_name( (unsigned) i, name, sizeof( name ) ) == 0 )
            printf( "%s\n", name );
    }
}

static void cmd_run( const char *name )
{
    int id = sys_program_run( name );
    if ( id >= 0 )
        sys_program_wait( id );         /* the kernel prints how it ended */
    else if ( id == -2 )
        printf( "error: program not found\n" );
    else if ( id == -3 )
        printf( "error: no free slot\n" );
    else
        printf( "error: program cannot be loaded\n" );
}

void shell_main( void )
{
    char line[LINE_MAX + 1];

    for ( ;; )
    {
        printf( "scratch> " );
        unsigned len = read_line( line );

        if ( equal( line, "help" ) )
            printf( "help - show commands\nls - list programs\nrun <name> - run a program\n" );
        else if ( equal( line, "ls" ) )
            cmd_ls();
        else if ( len > 4 && line[0] == 'r' && line[1] == 'u' && line[2] == 'n'
                  && line[3] == ' ' )
            cmd_run( line + 4 );        /* everything after "run " is the name */
        else
            printf( "error: unknown command\n" );
    }
}
