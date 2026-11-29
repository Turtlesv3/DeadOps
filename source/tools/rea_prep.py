#!/usr/bin/env python3
"""Prepare a PS4 ELF/SELF/SPRX/PRX for REA.

- fake-signed SELF (4f 15 3d 1d) -> raw ELF via unfself.py
- raw ELF (7f 45 4c 46) with a broken section table -> strip the table

Usage: python rea_prep.py <input> [output]
"""
import pathlib
import struct
import subprocess
import sys

HERE = pathlib.Path(__file__).resolve().parent
UNFSELF = HERE / "unfself.py"
SELF_MAGIC = b"\x4f\x15\x3d\x1d"
ELF_MAGIC = b"\x7f\x45\x4c\x46"


def main(src: pathlib.Path, dst: pathlib.Path) -> int:
    data = src.read_bytes()
    if data.startswith(SELF_MAGIC):
        print("fake SELF -> raw ELF")
        subprocess.check_call([sys.executable, str(UNFSELF), str(src), str(dst)])
    elif data.startswith(ELF_MAGIC):
        dst.write_bytes(data)
        print("raw ELF")
    else:
        print("unknown magic: " + data[:8].hex(" "))
        return 1

    raw = bytearray(dst.read_bytes())
    if len(raw) < 0x40:
        print("too small to be an ELF")
        return 1
    shoff = struct.unpack_from("<Q", raw, 0x28)[0]
    shentsize = struct.unpack_from("<H", raw, 0x3A)[0]
    shnum = struct.unpack_from("<H", raw, 0x3C)[0]
    shstrndx = struct.unpack_from("<H", raw, 0x3E)[0]
    end = shoff + shnum * shentsize if shoff and shentsize else 0
    if shoff == 0 or end > len(raw):
        struct.pack_into("<Q", raw, 0x28, 0)
        struct.pack_into("<H", raw, 0x3A, 0)
        struct.pack_into("<H", raw, 0x3C, 0)
        struct.pack_into("<H", raw, 0x3E, 0)
        dst.write_bytes(bytes(raw))
        print("stripped broken section table (declared end %#x, file %#x)" % (end, len(raw)))
    print("ready:", dst, "(%d bytes)" % dst.stat().st_size)
    return 0


if __name__ == "__main__":
    if len(sys.argv) < 2:
        print(__doc__)
        raise SystemExit(2)
    src = pathlib.Path(sys.argv[1]).resolve()
    dst = pathlib.Path(sys.argv[2]).resolve() if len(sys.argv) > 2 else src.with_suffix(".rea.elf")
    raise SystemExit(main(src, dst))
