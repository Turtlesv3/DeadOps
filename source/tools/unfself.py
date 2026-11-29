#!/usr/bin/env python3
"""Extract a raw ELF from a fake-signed PS4 SELF (the format make_fself.py emits).

Fake SELFs store the ELF header inline and the (unencrypted) segment data at the
offsets listed in their entry table. We rebuild a flat ELF by:
  1. parsing the common + extended SELF headers,
  2. reading the entry table (props/offset/filesz/memsz),
  3. reading the inline ELF Ehdr+Phdrs,
  4. giving each PT_LOAD a fresh contiguous file offset and copying its bytes.
Produces a valid raw ELF suitable for make_fself.py again.
"""
import sys, struct

SELF_MAGIC = b'\x4F\x15\x3D\x1D'  # raw bytes as stored on disk
COMMON_FMT = '<4s4B'                 # magic, version, mode, endian, attribs
EXT_FMT    = '<I2HQ2H4x'             # key_type, header_size, meta_size, file_size, num_entries, flags
ENTRY_FMT  = '<4Q'                   # props, offset, filesz, memsz
EHDR_FMT   = '<4s5B6xB'
EX_FMT     = '<2HI3QI6H'
PHDR_FMT   = '<2I6Q'
PT_LOAD    = 0x1


def align_up(x, a):
    return (x + a - 1) & ~(a - 1)


def main(inp, out):
    data = open(inp, 'rb').read()
    if data[:4] != SELF_MAGIC:
        print('ERROR: not a SELF (magic %s)' % data[:4].hex())
        return 1

    csize = struct.calcsize(COMMON_FMT)
    esize = struct.calcsize(EXT_FMT)
    magic, ver, mode, endian, attribs = struct.unpack_from(COMMON_FMT, data, 0)
    key_type, header_size, meta_size, file_size, num_entries, flags = \
        struct.unpack_from(EXT_FMT, data, csize)

    # entries start right after common+extended header
    ent_start = csize + esize
    entries = []
    for i in range(num_entries):
        props, off, filesz, memsz = struct.unpack_from(
            ENTRY_FMT, data, ent_start + i * struct.calcsize(ENTRY_FMT))
        entries.append((props, off, filesz, memsz))

    # ELF header is stored inline after the entry table.
    elf_hdr_start = ent_start + num_entries * struct.calcsize(ENTRY_FMT)
    # ELF Ehdr (64 bytes total: ident 16 + EX 48)
    ehdr_ident = data[elf_hdr_start:elf_hdr_start + struct.calcsize(EHDR_FMT)]
    ehdr_ex = struct.unpack_from(EX_FMT, data, elf_hdr_start + struct.calcsize(EHDR_FMT))
    (e_type, e_machine, e_version, e_entry, e_phoff, e_shoff, e_flags,
     e_ehsize, e_phentsize, phnum, e_shentsize, e_shnum, e_shstrndx) = ehdr_ex

    phdr_abs = elf_hdr_start + e_phoff
    print('ELF: type=0x%X machine=%d entry=0x%X phoff=%d phnum=%d phentsize=%d'
          % (e_type, e_machine, e_entry, e_phoff, phnum, e_phentsize))

    # Build new ELF: Ehdr + Phdr table, then recompute PT_LOAD offsets.
    new_phoff = e_ehsize if e_ehsize else struct.calcsize(EHDR_FMT) + struct.calcsize(EX_FMT)
    hdr_len = new_phoff + phnum * e_phentsize
    out_off = align_up(hdr_len, 0x1000)

    result = bytearray()
    result += data[elf_hdr_start:elf_hdr_start + new_phoff]  # Ehdr (ident+EX)
    # patch e_phoff in the new Ehdr
    struct.pack_into('<Q', result, struct.calcsize(EHDR_FMT) + 16, new_phoff)  # e_phoff position in EX_FMT

    phdrs = []
    for i in range(phnum):
        p = phdr_abs + i * e_phentsize
        p_type, p_flags, p_offset, p_vaddr, p_paddr, p_filesz, p_memsz, p_align = \
            struct.unpack_from(PHDR_FMT, data, p)
        phdrs.append([p_type, p_flags, p_offset, p_vaddr, p_paddr, p_filesz, p_memsz, p_align])

    # Assign new offsets for PT_LOAD segments (in order of vaddr), copy segment bytes.
    load_idxs = [i for i, p in enumerate(phdrs) if p[0] == PT_LOAD and p[5] > 0]
    load_idxs.sort(key=lambda i: phdrs[i][3])
    seg_blob = bytearray()
    for li in load_idxs:
        p = phdrs[li]
        # original segment data lives at SELF offset = entry.offset for this segment's entry.
        # Match by filesz/vaddr to an entry.
        src = None
        for (props, off, filesz, memsz) in entries:
            if filesz == p[5] and memsz == p[6]:
                src = off
                break
        if src is None:
            # fallback: use p_offset (rare)
            src = p[2]
        newoff = out_off + len(seg_blob)
        p[2] = newoff
        seg_blob += data[src:src + p[5]]
        # pad to alignment
        pad = (-p[5]) % 8
        if pad:
            seg_blob += b'\0' * pad

    # write phdrs into the header region
    for i, p in enumerate(phdrs):
        pos = new_phoff + i * e_phentsize
        result += b'\0' * (pos - len(result))
        result += struct.pack(PHDR_FMT, *p)

    # append segment data
    result += b'\0' * (out_off - len(result))
    result += seg_blob

    open(out, 'wb').write(bytes(result))
    print('wrote %d bytes to %s' % (len(result), out))
    return 0


if __name__ == '__main__':
    if len(sys.argv) != 3:
        print('usage: unfself.py <input.sprx> <output.prx>')
        sys.exit(1)
    sys.exit(main(sys.argv[1], sys.argv[2]))
