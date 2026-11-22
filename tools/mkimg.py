#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later AND MIT
# SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors
# SPDX-FileCopyrightText: 2026 berettavexee (echo-mini-newfw, MIT)
# Origin: echo-mini-newfw@b979178:fw/tools/mkimg.py
"""Build an RKnanoFW image from a firmware ELF (docs/03-plan.md section 10.1).

  mkimg.py fw.elf OUT.img [--date YYYY-MM-DD] [--model TEXT]
  mkimg.py shim.elf OUT.img --app main=app.elf [--app emu=emu.elf ...] [--pack codecs.bin]

The first form makes an image the stock loader starts directly. The second makes a container
with the boot shim as stage entry 0 and applications the shim loads (firmware/boot/shim.h):
after the stage, one directory sector ("3APK", found through header +0x1e0), then each
application's load block, 512-aligned, with its CRC-32.

  0x000    header: BCD date, "RKnanoFW" at 0x1f8, FwEnd at 0x1f4, the code stage at 0x6c
  0x200    code stage: {base, 3, 3 x 8 words}, then at +0x200 the code. Entry 0: code at
           0x03050000 (text, then the load copy of .data), data at 0x03004000 (the same bytes,
           vector table first), BSS. Entries 1 and 2, also copied by the loader, are empty.
  FwEnd    copy of the header (the loader and the stock updater compare it with the header)
  size     (FwEnd + 0x104000) rounded down to 1 MiB, as the stock updater expects,
           then the Rockchip CRC32 of everything before.
The result is checked with the same validator the flashing tool uses.
"""
import datetime
import struct
import sys
import zlib
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import ap30flash  # noqa: E402
import rknanofw  # noqa: E402

BASE = 0x03050000
CODE_IN_PART = 0x200


def load_elf(path):
    e = Path(path).read_bytes()
    if e[:4] != b"\x7fELF" or e[4] != 1 or e[5] != 1:
        sys.exit("not an ELF32 little-endian file")
    phoff, shoff = struct.unpack_from("<II", e, 0x1C)
    phentsize, phnum, shentsize, shnum, shstrndx = struct.unpack_from("<HHHHH", e, 0x2A)
    segs = [struct.unpack_from("<8I", e, phoff + i * phentsize) for i in range(phnum)]
    sh = [struct.unpack_from("<10I", e, shoff + i * shentsize) for i in range(shnum)]
    names = sh[shstrndx]
    secs = {e[names[4] + s[0]:].split(b"\0")[0].decode(): s for s in sh}
    return e, segs, secs


def flatten(e, segs, lo_min, hi_max, what):
    """Every PT_LOAD at its load address, as one block: (first address, bytes)."""
    loads = [s for s in segs if s[0] == 1 and s[4]]
    lo = min(s[3] for s in loads)
    hi = max(s[3] + s[4] for s in loads)
    if lo < lo_min or hi > hi_max:
        sys.exit(f"{what}: load addresses {lo:#010x}-{hi:#010x} outside {lo_min:#010x}-{hi_max:#010x}")
    blob = bytearray(hi - lo)
    for _, off, _vaddr, paddr, filesz, *_ in loads:
        blob[paddr - lo:paddr - lo + filesz] = e[off:off + filesz]
    blob += bytes(-len(blob) % 4)
    return lo, blob, loads


def stage_part(elf_path):
    """The code stage for the stock loader, from an ELF linked as stage entry 0."""
    e, segs, secs = load_elf(elf_path)
    lo, code, loads = flatten(e, segs, BASE, ap30flash.LOADER_STACK, elf_path)
    if lo != BASE:
        sys.exit(f"{elf_path}: the code must start at {BASE:#010x}")
    data = secs[".data"]
    d_vma, d_size = data[3], data[5]
    d_lma = next(s[3] for s in loads if s[2] == d_vma)
    b_vma, b_size = (secs[".bss"][3], secs[".bss"][5]) if ".bss" in secs else (d_vma + d_size, 0)
    code_load = BASE + CODE_IN_PART
    ent0 = (code_load, BASE, len(code), code_load + d_lma - lo, d_vma, d_size, b_vma, b_size)
    table = struct.pack("<2I", BASE, 3) + struct.pack("<8I", *ent0) + bytes(64)
    vec = struct.unpack_from("<2I", code, d_lma - lo)
    info = (f"entry 0: code {BASE:#010x}+{len(code):#x}, data {d_vma:#010x}+{d_size:#x}, "
            f"bss {b_vma:#010x}+{b_size:#x}, SP {vec[0]:#010x} reset {vec[1]:#010x}")
    return table + bytes(CODE_IN_PART - len(table)) + code, info


SHIM_BASE = 0x0309C000
PACK_MAGIC = 0x4B504133            # "3APK", firmware/boot/shim.h
PACK_HDR_SLOT = 0x1E0


def app_blob(name, elf_path):
    """An application for the shim: its load block, where it goes, and its vector table."""
    e, segs, secs = load_elf(elf_path)
    lo, blob, loads = flatten(e, segs, 0x03000000, SHIM_BASE, elf_path)
    for nm, s in secs.items():                  # nothing it owns may reach the shim
        if s[2] & 2 and s[5] and nm and (s[3] < 0x03000000 or s[3] + s[5] > SHIM_BASE):
            sys.exit(f"{elf_path}: section {nm} at {s[3]:#010x}+{s[5]:#x} is outside "
                     f"0x03000000-{SHIM_BASE:#010x} (the shim lives above)")
    d_vma = secs[".data"][3]
    vectors = next(s[3] for s in loads if s[2] == d_vma)    # load copy of .data: vector table first
    sp, reset = struct.unpack_from("<2I", blob, vectors - lo)
    if not reset & 1 or not lo <= reset & ~1 < lo + len(blob):
        sys.exit(f"{elf_path}: reset vector {reset:#x} is not a Thumb address in its code")
    if len(name.encode()) > 7:
        sys.exit(f"application name {name!r} is longer than 7 bytes")
    return dict(name=name, load=lo, blob=bytes(blob), vectors=vectors,
                info=f"app {name}: {len(blob)} bytes at {lo:#010x}, vectors {vectors:#010x}, reset {reset:#010x}")


def build(stage_elf, date, model, apps=(), codecs=b""):
    part, info = stage_part(stage_elf)
    pos = (0x200 + len(part) + 511) & ~511
    pack = b""
    infos = [info]
    if apps:
        dir_off = pos
        pos += 512
        entries = []
        for a in apps:
            entries.append(struct.pack("<8s6I", a["name"].encode(), pos, len(a["blob"]), zlib.crc32(a["blob"]),
                                       a["load"], a["vectors"], 0))
            a["offset"] = pos
            pos += (len(a["blob"]) + 511) & ~511
            infos.append(a["info"])
        d = struct.pack("<4I", PACK_MAGIC, 1, len(apps), 0) + b"".join(entries)
        pack = d + bytes(512 - len(d))
        for a in apps:
            pack += a["blob"] + bytes(-len(a["blob"]) % 512)
    codecs_off = pos
    pos += (len(codecs) + 511) & ~511
    if codecs:
        infos.append(f"codec pack: {len(codecs)} bytes at {codecs_off:#x}")
    fw_end = (pos + 0x3FFF) & ~0x3FFF
    size = (fw_end + 0x104000) & ~0xFFFFF

    def bcd(v):
        return int(str(v), 16)

    hdr = bytearray(0x200)
    struct.pack_into("<HBB", hdr, 0, bcd(date.year), bcd(date.day), bcd(date.month))
    struct.pack_into("<I", hdr, 0x0C, 0x76543210)
    hdr[0x10:0x10 + 10] = b"AP30 altfw"
    m = model.encode()[:31]
    hdr[0x30:0x30 + len(m)] = m
    struct.pack_into("<I", hdr, 0x50, 4)
    for i in range(4):
        struct.pack_into("<2I", hdr, 0x54 + 8 * i, 0x200, len(part) if i == 3 else 0)
    if apps:
        struct.pack_into("<2I", hdr, PACK_HDR_SLOT, dir_off, 512)
    if codecs:                                  # the core B codec pack: {1, offset, length}
        struct.pack_into("<3I", hdr, 0x148, 1, codecs_off, len(codecs))
    struct.pack_into("<I", hdr, 0x1F4, fw_end)
    hdr[0x1F8:0x200] = b"RKnanoFW"

    img = bytearray(size)
    img[0:0x200] = hdr
    img[0x200:0x200 + len(part)] = part
    if apps:
        img[dir_off:dir_off + len(pack)] = pack
    img[codecs_off:codecs_off + len(codecs)] = codecs
    img[fw_end:fw_end + 0x200] = hdr
    img += struct.pack("<I", rknanofw.rkcrc32(bytes(img)))
    ap30flash.validate_image(bytes(img), ours=True)
    return bytes(img), "; ".join(infos) + f"; FwEnd {fw_end:#x}"


def main():
    a = sys.argv[1:]
    opts = {"--date": None, "--model": "altfw", "--pack": None}
    apps, pos = [], []
    i = 0
    while i < len(a):
        if a[i] in opts:
            opts[a[i]] = a[i + 1]
            i += 2
        elif a[i] == "--app":
            name, _, path = a[i + 1].partition("=")
            apps.append(app_blob(name, path))
            i += 2
        else:
            pos.append(a[i])
            i += 1
    if len(pos) != 2:
        sys.exit(__doc__)
    date = datetime.date.fromisoformat(opts["--date"]) if opts["--date"] else datetime.date.today()
    try:
        codecs = Path(opts["--pack"]).read_bytes() if opts["--pack"] else b""
        img, info = build(pos[0], date, opts["--model"], apps, codecs)
    except ap30flash.Refused as e:
        sys.exit(f"mkimg: the image breaks a rule: {e}")
    Path(pos[1]).write_bytes(img)
    print(f"mkimg: {pos[1]}: {len(img)} bytes; {info}")


if __name__ == "__main__":
    main()
