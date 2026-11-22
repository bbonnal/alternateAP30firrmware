#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors
"""Parse and unpack a Rockchip RKnanoFW firmware image (e.g. HIDIZS AP30 HIFIYF18.IMG).

Header layout follows the structure documented in Rockbox's
utils/rknanoutils/rkboottool/rkboottool.c (Amaury Pouly, GPLv2), re-implemented here.

usage: rknanofw.py info   <image>
       rknanofw.py unpack <image> <outdir> [--images]   (--images needs Pillow)
"""
import struct
import sys
from pathlib import Path

HDR_SIZE = 0x200
GROUPS = [("stage", 4), ("font", 10), ("gbk", 5), ("strtbl", 10), ("imageres", 10), ("unk", 10)]


def bcd(v):
    return int(f"{v:x}")


def parse_header(d):
    if d[0x1F8:0x200] != b"RKnanoFW":
        raise ValueError("RKnanoFW magic not found at 0x1f8")
    year, mday, month = struct.unpack_from("<HBB", d, 0)
    ver = struct.unpack_from("<3H", d, 4)
    hdr = {
        "date": f"{bcd(year):04d}-{bcd(month):02d}-{bcd(mday):02d}",
        "version": ".".join(str(bcd(v)) for v in ver),
        "unk6": d[10:16].hex(),
        "vendor": d[0x10:0x30].split(b"\0")[0].decode(errors="replace"),
        "model": d[0x30:0x50].split(b"\0")[0].decode(errors="replace"),
        "groups": {},
    }
    off = 0x50
    for name, maxn in GROUPS:
        n = struct.unpack_from("<I", d, off)[0]
        blobs = [struct.unpack_from("<II", d, off + 4 + 8 * i) for i in range(maxn)]
        hdr["groups"][name] = (n, blobs[:n])
        off += 4 + 8 * maxn
    hdr["pad"], hdr["size"] = struct.unpack_from("<II", d, off)
    return hdr


def _rkcrc_table():
    tab = []
    for i in range(256):
        c = i << 24
        for _ in range(8):
            c = ((c << 1) ^ 0x04C10DB7) if c & 0x80000000 else (c << 1)
            c &= 0xFFFFFFFF
        tab.append(c)
    return tab


_RKTAB = _rkcrc_table()


def rkcrc32(buf, crc=0):
    """Rockchip CRC32: poly 0x04C10DB7, init 0, MSB-first, no final xor (same as rkcrc)."""
    for b in buf:
        crc = ((crc << 8) & 0xFFFFFFFF) ^ _RKTAB[((crc >> 24) ^ b) & 0xFF]
    return crc


def check_layout(d, hdr):
    """Observed file layout (AP30 V1.7.8):
    [0, size)            header (0x200) + blobs
    [size, size+0x200)   backup copy of the header
    [.., len-4)          zero padding up to 28 MiB
    [len-4, len)         rkcrc32 of everything before it, little-endian
    """
    size = hdr["size"]
    backup_ok = d[size : size + HDR_SIZE] == d[:HDR_SIZE]
    stored = struct.unpack("<I", d[-4:])[0]
    return backup_ok, stored, rkcrc32(d[:-4])


def main():
    if len(sys.argv) < 3:
        print(__doc__)
        return 1
    cmd, img = sys.argv[1], Path(sys.argv[2])
    d = img.read_bytes()
    h = parse_header(d)
    print(f"file      : {img.name}  {len(d)} bytes ({len(d):#x})")
    print(f"date      : {h['date']}   version: {h['version']}   unk6: {h['unk6']}")
    print(f"vendor    : {h['vendor']!r}   model: {h['model']!r}")
    print(f"body size : {h['size']:#x}   pad: {h['pad']:#x}")
    for name, (_, blobs) in h["groups"].items():
        for i, (o, s) in enumerate(blobs):
            if s:
                print(f"  {name}{i:<2} {o:#010x} .. {o+s:#010x}  size {s:#x} ({s/1024:.0f} KiB)")
    backup_ok, stored, calc = check_layout(d, h)
    print(f"backup hdr: {'identical copy at %#x' % h['size'] if backup_ok else 'MISSING/DIFFERENT'}")
    print(f"crc       : stored {stored:#010x}  computed {calc:#010x}  {'OK' if stored == calc else 'BAD'}")
    if cmd == "unpack":
        out = Path(sys.argv[3])
        out.mkdir(parents=True, exist_ok=True)
        (out / "header.bin").write_bytes(d[:HDR_SIZE])
        for name, (_, blobs) in h["groups"].items():
            for i, (o, s) in enumerate(blobs):
                if s:
                    blob = d[o : o + s]
                    (out / f"{name}{i}.bin").write_bytes(blob)
                    if name == "stage":
                        unpack_stage(blob, out / f"stage{i}_sections")
                    if name == "imageres" and "--images" in sys.argv:
                        export_images(blob, out / f"imageres{i}_png")
        print(f"unpacked to {out}")
    return 0


def parse_stage(blob) -> tuple[int, list[dict[str, int]]]:
    """Code stage: u32 base, u32 count, then count x 8 u32 section descriptors.
    'va' fields are addresses inside the stage image (offset = va - base);
    'pa' fields are where the section runs. Many sections share a pa: they are overlays."""
    base, count = struct.unpack_from("<II", blob, 0)
    keys = ("code_va", "code_pa", "code_sz", "data_va", "data_pa", "data_sz", "bss_pa", "bss_sz")
    return base, [dict(zip(keys, struct.unpack_from("<8I", blob, 8 + 32 * i))) for i in range(count)]


def unpack_stage(blob, out):
    out.mkdir(parents=True, exist_ok=True)
    base, secs = parse_stage(blob)
    lines = [f"# stage base {base:#x}, {len(secs)} sections", "# idx code_pa code_sz data_pa data_sz bss_pa bss_sz"]
    for i, s in enumerate(secs):
        for kind in ("code", "data"):
            va, pa, sz = s[f"{kind}_va"], s[f"{kind}_pa"], s[f"{kind}_sz"]
            if sz:
                (out / f"s{i:03d}_{kind}_{pa:08x}.bin").write_bytes(blob[va - base : va - base + sz])
        if s["code_sz"] or s["data_sz"] or s["bss_sz"]:
            lines.append(
                f"{i:3d} {s['code_pa']:08x} {s['code_sz']:6x} {s['data_pa']:08x} {s['data_sz']:6x}"
                f" {s['bss_pa']:08x} {s['bss_sz']:6x}"
            )
    (out / "sections.txt").write_text("\n".join(lines) + "\n")


def parse_imageres(blob):
    """'ROCK26IMAGERES' + pad, u32 count at 0x10, entries at 0x20:
    u16 w, u16 h, u16 x, u16 y, u32 size (= w*h*2), u32 offset. Pixels: RGB565 big-endian."""
    if not blob.startswith(b"ROCK26IMAGERES"):
        raise ValueError("not a ROCK26IMAGERES blob")
    n = struct.unpack_from("<I", blob, 0x10)[0]
    return [struct.unpack_from("<4HII", blob, 0x20 + 16 * i) for i in range(n)]


def export_images(blob, out):
    from PIL import Image  # optional dependency, only for --images

    out.mkdir(parents=True, exist_ok=True)
    for i, (w, h, x, y, _, off) in enumerate(parse_imageres(blob)):
        px = struct.unpack_from(f">{w*h}H", blob, off)
        im = Image.new("RGB", (w, h))
        im.putdata([(((p >> 11) & 31) * 255 // 31, ((p >> 5) & 63) * 255 // 63, (p & 31) * 255 // 31) for p in px])
        im.save(out / f"{i:03d}_{w}x{h}_at{x}_{y}.png")


if __name__ == "__main__":
    sys.exit(main())
