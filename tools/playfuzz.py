#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors
"""Damaged music files against the device's decoders (build/host/ap30-play).

usage: playfuzz.py SEED_DIR [ROUNDS] [SEED] [--from]
Each round damages one of the (short) music files under SEED_DIR as tagfuzz.py does and plays
it under the sanitizers; with --from, half of the rounds start in the middle as a seek would.
A file may be refused or played with errors (exit 0 or 1). What counts as a failure: a
sanitizer's report, a signal, the tool's own "cannot happen" (exit 3), or more than
LIMIT seconds (a decoder that does not end). Failing files are kept as
work/playfuzz-fail-N.EXT with what the tool said beside them.
"""
import os
import random
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

from tagfuzz import damage  # (beside this file)

ROOT = Path(__file__).resolve().parent.parent
TOOL = ROOT / "build/host/ap30-play"
EXT = {".flac", ".mp3", ".m4a", ".ogg", ".opus", ".wav", ".aif", ".aiff", ".wv"}
LIMIT = 30
BIG = 64 << 20
ENV = dict(os.environ, ASAN_OPTIONS="detect_leaks=0:abort_on_error=0",
           UBSAN_OPTIONS="halt_on_error=0:print_stacktrace=0")
# Arithmetic that wraps on damaged data (the decoders' own, mostly vendored code) does on the
# Cortex-M3 what the authors meant; it is not what this looks for.
HARMLESS = ("signed integer overflow", "left shift of", "shift exponent", "negation of")


def play(path, out, start):
    """None when the file was played or refused; else what went wrong"""
    args = [TOOL, path, out] + (["--from", str(start)] if start else [])
    try:
        r = subprocess.run(args, capture_output=True, text=True, errors="replace", timeout=LIMIT, env=ENV)
    except subprocess.TimeoutExpired:
        return f"no end after {LIMIT} s"
    finally:
        size = Path(out).stat().st_size if Path(out).is_file() else 0
        Path(out).unlink(missing_ok=True)
    if size > BIG:
        return f"{size} bytes of sound from {Path(path).stat().st_size}"
    bad = [l for l in r.stderr.splitlines() if ("runtime error" in l and not any(h in l for h in HARMLESS)) or "Sanitizer" in l]
    if r.returncode in (0, 1) and not bad:
        return None
    return f"exit {r.returncode}\n" + "\n".join(bad[:5]) + "\n" + r.stderr[-3000:]


def main():
    args = [a for a in sys.argv[1:] if a != "--from"]
    if not args or not TOOL.is_file():
        sys.exit(__doc__)
    rounds = int(args[1]) if len(args) > 1 else 2000
    rng = random.Random(int(args[2]) if len(args) > 2 else 1)
    seeds = sorted(p for p in Path(args[0]).rglob("*") if p.suffix.lower() in EXT and p.is_file())
    if not seeds:
        sys.exit("no music files there")
    base = [(p.suffix, p.read_bytes()) for p in seeds]
    fails = 0
    with tempfile.TemporaryDirectory(dir=ROOT / "work") as td, ThreadPoolExecutor(os.cpu_count() or 4) as pool:
        td = Path(td)
        for done in range(0, rounds, 200):
            jobs = []
            for k in range(200):
                ext, data = base[k % len(base)] if not done and k < len(base) else rng.choice(base)
                p = td / f"m{k}{ext}"
                p.write_bytes(data if not done and k < len(base) else damage(rng, data))
                start = rng.randrange(1, 1500) if "--from" in sys.argv and rng.random() < 0.5 else 0
                jobs.append((p, start, pool.submit(play, p, td / f"o{k}.wav", start)))
            for p, start, job in jobs:
                bad = job.result()
                if bad:
                    fails += 1
                    keep = ROOT / f"work/playfuzz-fail-{fails}{p.suffix}"
                    keep.write_bytes(p.read_bytes())
                    keep.with_suffix(".txt").write_text(f"--from {start}\n{bad}\n")
                    print(f"FAIL {keep} (--from {start}): {bad[:300]}", flush=True)
            print(f"{done + 200} files, {fails} failures", flush=True)
            if fails >= 20:
                break
    sys.exit(1 if fails else 0)


if __name__ == "__main__":
    main()
