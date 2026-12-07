# Programs

Place the source and build inputs for loadable programs here. `make image` does not read this directory by itself: list each program as `NAME=PROGRAM.elf` in the `PROGRAMS` variable of the `Makefile`, and add the rules that build the ELF files. `NAME` is the name that the shell shows and runs. It has at most 15 characters, so it can differ from the name of the source file.
