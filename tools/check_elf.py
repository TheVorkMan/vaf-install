#!/usr/bin/env python3
"""Check that vue-unzip.elf is the shape elfldr will load.

elfldr (ps4-payload-dev/elfldr) reads the file over the socket, maps every
PT_LOAD segment at its p_vaddr, applies the SHT_RELA entries of type
R_X86_64_RELATIVE and jumps to e_entry. Anything else -- a PLT, a GOT entry, an
undefined symbol, an interpreter -- is silently not handled there, so it is
checked here instead of showing up as a console that does nothing.

    python3 tests/check_elf.py vue-unzip.elf
"""

import struct
import sys

ET_DYN = 3
EM_X86_64 = 62
PT_LOAD = 1
PT_INTERP = 3
SHT_REL = 9
SHT_RELA = 4
SHT_SYMTAB = 2
SHT_DYNSYM = 11
R_X86_64_RELATIVE = 8
DT_NEEDED = 1
PAGE = 0x1000
MAX_BSS = 1024 * 1024

SHN_UNDEF = 0


def fail(problems, message):
    problems.append(message)


def parse(data, problems):
    if data[:4] != b"\x7fELF":
        fail(problems, "not an ELF file")
        return None
    if data[4] != 2 or data[5] != 1:
        fail(problems, "not a 64-bit little-endian ELF")

    (e_type, e_machine) = struct.unpack_from("<HH", data, 16)
    (e_entry,) = struct.unpack_from("<Q", data, 24)
    (e_phoff, e_shoff) = struct.unpack_from("<QQ", data, 32)
    (e_phentsize, e_phnum, e_shentsize, e_shnum, e_shstrndx) = struct.unpack_from(
        "<HHHHH", data, 54
    )

    if e_type != ET_DYN:
        fail(problems, f"e_type is {e_type}, elfldr needs ET_DYN (3) for a payload")
    if e_machine != EM_X86_64:
        fail(problems, f"e_machine is {e_machine}, expected x86-64 (62)")
    if e_entry == 0:
        fail(problems, "e_entry is 0")

    if e_phnum == 0 or e_phentsize < 56 or e_phoff + e_phnum * 56 > len(data):
        fail(problems, "the program headers are missing or cut short")
        return None

    phdrs = []
    for index in range(e_phnum):
        fields = struct.unpack_from("<IIQQQQQQ", data, e_phoff + index * 56)
        phdrs.append(
            {
                "type": fields[0],
                "flags": fields[1],
                "offset": fields[2],
                "vaddr": fields[3],
                "filesz": fields[5],
                "memsz": fields[6],
            }
        )

    shdrs = []
    if e_shoff == 0 or e_shnum == 0 or e_shentsize < 64:
        fail(problems, "there are no section headers; elfldr reads relocations from them")
    elif e_shoff + e_shnum * 64 > len(data):
        fail(problems, "the section headers are cut short")
    else:
        for index in range(e_shnum):
            fields = struct.unpack_from("<IIQQQQIIQQ", data, e_shoff + index * 64)
            shdrs.append(
                {
                    "name": fields[0],
                    "type": fields[1],
                    "offset": fields[4],
                    "size": fields[5],
                    "link": fields[6],
                    "entsize": fields[9],
                }
            )

    return {
        "entry": e_entry,
        "phdrs": phdrs,
        "shdrs": shdrs,
        "shstrndx": e_shstrndx,
    }


def string_at(data, table_offset, index):
    end = data.index(b"\0", table_offset + index)
    return data[table_offset + index : end].decode("ascii", "replace")


def check(data, elf, problems):
    phdrs = elf["phdrs"]
    shdrs = elf["shdrs"]

    loads = [phdr for phdr in phdrs if phdr["type"] == PT_LOAD]
    if not loads:
        fail(problems, "there is no PT_LOAD segment")
        return 0

    # elfldr builds its copy of the image from min(p_vaddr) and writes segments
    # at offset p_vaddr inside it. For a payload that only works when the lowest
    # address is 0.
    lowest = min(phdr["vaddr"] for phdr in loads)
    if lowest != 0:
        fail(problems, f"the first PT_LOAD starts at 0x{lowest:x}, elfldr needs 0")

    for phdr in loads:
        if (phdr["vaddr"] - phdr["offset"]) % PAGE != 0:
            fail(
                problems,
                f"a PT_LOAD has vaddr 0x{phdr['vaddr']:x} and offset 0x{phdr['offset']:x}, "
                "which are not page congruent",
            )

    if any(phdr["type"] == PT_INTERP for phdr in phdrs):
        fail(problems, "there is a PT_INTERP: a payload has no dynamic loader")

    relocations = 0
    for shdr in shdrs:
        if shdr["type"] == SHT_REL:
            fail(problems, "there is a SHT_REL section; elfldr only applies SHT_RELA")
        if shdr["type"] != SHT_RELA:
            continue
        entsize = shdr["entsize"] or 24
        for index in range(shdr["size"] // entsize):
            (_offset, info, _addend) = struct.unpack_from(
                "<QQq", data, shdr["offset"] + index * 24
            )
            kind = info & 0xFFFFFFFF
            relocations += 1
            if kind != R_X86_64_RELATIVE:
                fail(problems, f"relocation type {kind} is not R_X86_64_RELATIVE")
                return relocations

    filesz = len(data)
    tables = []
    if shdrs and elf["shstrndx"] < len(shdrs):
        names = shdrs[elf["shstrndx"]]
        for shdr in shdrs:
            shdr["section"] = string_at(data, names["offset"], shdr["name"])
            if shdr["type"] == SHT_SYMTAB or shdr["type"] == SHT_DYNSYM:
                tables.append(shdr)

    for table in tables:
        if table["link"] >= len(shdrs):
            continue
        strings = shdrs[table["link"]]
        entsize = table["entsize"] or 24
        for index in range(table["size"] // entsize):
            fields = struct.unpack_from("<IBBHQQ", data, table["offset"] + index * 24)
            if fields[3] == SHN_UNDEF and fields[0] != 0:
                name = string_at(data, strings["offset"], fields[0])
                fail(problems, f"undefined symbol {name}: elfldr cannot resolve it")
            if table["type"] == SHT_SYMTAB:
                name = string_at(data, strings["offset"], fields[0])
                if name == "_start" and fields[3] != SHN_UNDEF:
                    if fields[4] != elf["entry"]:
                        fail(
                            problems,
                            f"_start is at 0x{fields[4]:x} but e_entry is 0x{elf['entry']:x}",
                        )

    bss = 0
    for shdr in shdrs:
        if shdr.get("section") == ".bss":
            bss = shdr["size"]

    if bss > MAX_BSS:
        fail(problems, f".bss is {bss} bytes; elfldr copies the whole image, keep it small")

    for phdr in phdrs:
        if phdr["offset"] + phdr["filesz"] > filesz:
            fail(problems, "a PT_LOAD points past the end of the file")

    return relocations


def main(argv):
    if len(argv) != 2:
        print(f"usage: {argv[0]} <payload.elf>", file=sys.stderr)
        return 2

    with open(argv[1], "rb") as handle:
        data = handle.read()

    problems = []
    elf = parse(data, problems)
    relocations = 0
    if elf is not None:
        relocations = check(data, elf, problems)

    if problems:
        for problem in problems:
            print(f"error: {problem}", file=sys.stderr)
        return 1

    print(
        f"ok: ET_DYN, entry 0x{elf['entry']:x}, "
        f"{sum(1 for p in elf['phdrs'] if p['type'] == PT_LOAD)} PT_LOAD segments, "
        f"{relocations} R_X86_64_RELATIVE relocation(s), "
        f"{len(data)} bytes"
    )
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
