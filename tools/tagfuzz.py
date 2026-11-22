#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors
"""Damaged music files against the tag reader and the MP4 reader (build/host/ap30-tagfuzz).

usage: tagfuzz.py SEED_DIR [ROUNDS] [SEED]
The heads of the music files under SEED_DIR are the material; each round damages one (bytes
changed, runs cut out or repeated, the file cut short, a size field made huge) and the tool
reads it under the sanitizers. Stops at the first file that makes it fail and keeps that file
as work/tagfuzz-fail-N.bin.
"""
import random
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
TOOL = ROOT / "build/host/ap30-tagfuzz"
EXT = {".flac", ".mp3", ".m4a", ".ogg", ".opus", ".wav", ".aif", ".aiff", ".mpc", ".wv"}
HEAD = 96 * 1024


def damage(rng, b):
    b = bytearray(b)
    if rng.random() < 0.3:
        b = b[:rng.randrange(1, len(b) + 1)]
    for _ in range(rng.choice((1, 1, 2, 4, 16))):
        if not b:
            return b"x"
        i = rng.randrange(len(b)) if rng.random() < 0.5 else rng.randrange(min(len(b), 2048))
        how = rng.random()
        if how < 0.45:
            b[i] = rng.choice((0, 0xff, 0x7f, 0x80, rng.randrange(256)))
        elif how < 0.6:
            del b[i:i + rng.randrange(1, 64)]
        elif how < 0.75:
            b[i:i] = b[i:i + rng.randrange(1, 64)]
        else:                                       # a size field, likely: four bytes at once
            b[i:i + 4] = rng.choice((b"\xff\xff\xff\xff", b"\x7f\xff\xff\xff", b"\x00\x00\x00\x00",
                                     b"\x80\x00\x00\x00", b"\x00\x00\x00\x01", bytes(rng.randrange(256) for _ in range(4))))
    return bytes(b)


def seeds(d, rng, most=120):
    files = sorted(p for p in Path(d).rglob("*") if p.suffix.lower() in EXT and p.is_file())
    rare = [p for p in files if p.suffix.lower() != ".flac"]
    flac = [p for p in files if p.suffix.lower() == ".flac"]
    rng.shuffle(flac)
    out = []
    for p in rare[:most] + flac[:40]:
        with open(p, "rb") as f:
            out.append(f.read(HEAD))
    return out


def run(files):
    return subprocess.run([TOOL, *files], capture_output=True, text=True)


def main():
    if len(sys.argv) < 2 or not TOOL.is_file():
        sys.exit(__doc__)
    rounds = int(sys.argv[2]) if len(sys.argv) > 2 else 20000
    rng = random.Random(int(sys.argv[3]) if len(sys.argv) > 3 else 1)
    base = seeds(sys.argv[1], rng)
    if not base:
        sys.exit("no music files there")
    fails = 0
    with tempfile.TemporaryDirectory() as td:
        td = Path(td)
        for done in range(0, rounds, 400):
            files = []
            for k in range(400):
                p = td / f"m{k}"
                p.write_bytes(damage(rng, rng.choice(base)) if done or k >= len(base) else base[k])
                files.append(p)
            r = run(files)
            if r.returncode:
                for p in files:                     # which one
                    r1 = run([p])
                    if r1.returncode:
                        fails += 1
                        keep = ROOT / f"work/tagfuzz-fail-{fails}.bin"
                        keep.write_bytes(p.read_bytes())
                        print(f"FAIL {keep}\n{r1.stderr[-2500:]}")
                        if fails >= 5:
                            sys.exit(1)
            else:
                print(f"{done + 400}: {r.stdout.strip()}", flush=True)
    sys.exit(1 if fails else 0)


if __name__ == "__main__":
    main()
