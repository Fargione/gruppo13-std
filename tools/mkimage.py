#!/usr/bin/env python3
# Embedded Operating Systems and Architecture course
# Licensed under the MIT License. See LICENSE in the repository root.
#
# Contact: Stefano Di Carlo <stefano.dicarlo@polito.it>
#
# Host tool: pack program ELF files, unchanged, into one IMG1 image.
#
#   python3 tools/mkimage.py image build/fs.img NAME=PROGRAM.elf [...]
#
# IMG1 layout (all numbers little-endian u32):
#   header (20 bytes): magic "IMG1", version 1, image_size, count,
#                      directory_offset (always 20 here)
#   directory: count entries of 24 bytes: name[16] (NUL padded),
#              offset, size
#   contents: the files, in command-line order, each one starting at a
#             multiple of 4 (zero padding in between)
# Every check is done before the output file is written. Errors go
# through argparse: "mkimage.py: error: <reason>" and exit status 2.

import argparse
import re
import struct
import sys

IMAGE_MAGIC = 0x31474D49        # "IMG1"
IMAGE_VERSION = 1
HEADER_SIZE = 20
ENTRY_SIZE = 24
MAX_PROGRAMS = 32
MAX_IMAGE_SIZE = 0x00200000     # 2 MiB: 0x00200000..0x003fffff
MIN_FILE_SIZE = 40
NAME_RE = re.compile(r"[A-Za-z0-9_-]{1,15}")


def check_elf(parser, path, data):
    """Refuse files that are clearly not 32-bit little-endian ARM ELF
    executables. The kernel does the complete check when it loads them."""
    if len(data) < MIN_FILE_SIZE:
        parser.error(f"{path}: file is smaller than {MIN_FILE_SIZE} bytes")
    if data[0:4] != b"\x7fELF":
        parser.error(f"{path}: not an ELF file")
    if data[4] != 1 or data[5] != 1:
        parser.error(f"{path}: not a 32-bit little-endian ELF file")
    e_type, e_machine = struct.unpack_from("<HH", data, 16)
    if e_type != 2 or e_machine != 40:
        parser.error(f"{path}: not an ARM executable (ET_EXEC, EM_ARM)")


def pack(programs):
    """Build the IMG1 bytes from a list of (name, file bytes)."""
    contents_start = HEADER_SIZE + len(programs) * ENTRY_SIZE
    directory = bytearray()
    contents = bytearray()
    for name, data in programs:
        while (contents_start + len(contents)) % 4:
            contents.append(0)
        offset = contents_start + len(contents)
        directory += name.encode("ascii").ljust(16, b"\0")
        directory += struct.pack("<II", offset, len(data))
        contents += data
    size = contents_start + len(contents)
    header = struct.pack("<5I", IMAGE_MAGIC, IMAGE_VERSION, size,
                         len(programs), HEADER_SIZE)
    return header + directory + contents


def cmd_image(parser, args):
    if not args.programs:
        parser.error("no programs given")
    if len(args.programs) > MAX_PROGRAMS:
        parser.error(f"too many programs ({len(args.programs)}, at most {MAX_PROGRAMS})")

    programs = []
    names = set()
    for item in args.programs:
        if "=" not in item:
            parser.error(f"expected NAME=PROGRAM.elf, got {item!r}")
        name, path = item.split("=", 1)
        if not NAME_RE.fullmatch(name):
            parser.error(f"invalid program name {name!r} "
                         "(1 to 15 characters from A-Z a-z 0-9 _ -)")
        if name in names:
            parser.error(f"duplicate program name {name!r}")
        names.add(name)
        try:
            with open(path, "rb") as f:
                data = f.read()
        except OSError as error:
            parser.error(f"cannot read {path}: {error.strerror}")
        check_elf(parser, path, data)
        programs.append((name, data))

    image = pack(programs)
    if len(image) > MAX_IMAGE_SIZE:
        parser.error(f"image too large ({len(image)} bytes, at most {MAX_IMAGE_SIZE})")
    try:
        with open(args.output, "wb") as f:
            f.write(image)
    except OSError as error:
        parser.error(f"cannot write {args.output}: {error.strerror}")
    print(f"IMG1: {args.output} ({len(image)} bytes, {len(programs)} programs)")


def main():
    parser = argparse.ArgumentParser(prog="mkimage.py",
                                     description="Pack program ELF files into an IMG1 image.")
    sub = parser.add_subparsers(dest="command", required=True)
    image = sub.add_parser("image", help="pack ELF files into an IMG1 image")
    image.add_argument("output", help="output image, e.g. build/fs.img")
    image.add_argument("programs", nargs="*", metavar="NAME=PROGRAM.elf")
    args = parser.parse_args()
    # Errors are reported through the top-level parser, so they read
    # "mkimage.py: error: <reason>".
    if args.command == "image":
        cmd_image(parser, args)
    return 0


if __name__ == "__main__":
    sys.exit(main())
