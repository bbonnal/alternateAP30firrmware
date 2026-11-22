# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors
"""Guarded writes to the AP30's eMMC through the loader (docs/03-plan.md section 10.4).

Everything here works on a "device" object with read(lba, count) -> bytes and
write(lba, data): the Rockusb link, or an in-memory fake in the tests. All addresses are
loader LBAs (loader LBA 0 = physical sector 0x2000); the boot area below it cannot be
expressed, by construction.
"""
import hashlib
import json
import struct
import time
from pathlib import Path

import rknanofw

SECTOR = 512
CHUNK = 32  # sectors per transfer: 64 or more wedges the USB link on this loader family

SLOT_SECTORS = 0xF000
REGIONS = {  # name: (first LBA, sector count)
    "fw1": (0x00000, SLOT_SECTORS),
    "fw2": (0x0F000, SLOT_SECTORS),
    "user": (0x82040, 0xEE000 - 0x82040),
}
SAVE_BLOCK = (0x1E000, 4)  # stock formats the internal volume if this block is invalid
TOTAL_SECTORS = 0xEE000

BACKUP = Path(__file__).resolve().parent.parent / "work/backup/ap30_emmc_loader_lba0_full.bin"
SESSION_LOG = Path(__file__).resolve().parent.parent / "work/usb_session.log"

# Loader contract for the stage (docs/03-plan.md section 10.1)
ENTRY0_CODE, ENTRY0_DATA = 0x03050000, 0x03004000
LOADER_COPY, LOADER_STACK = 0x0304A000, 0x03088000
FWEND_MAX = 0x1DFC000


class Refused(Exception):
    """A guard said no. Nothing was written."""


def log(msg):
    line = f"{time.strftime('%Y-%m-%d %H:%M:%S')} ap30flash: {msg}"
    print(line)
    try:
        SESSION_LOG.parent.mkdir(parents=True, exist_ok=True)
        with open(SESSION_LOG, "a") as f:
            f.write(line + "\n")
    except OSError:
        pass


# ---------------------------------------------------------------- fences

def check_range(lba, count, region, allow_save=False):
    """Refuse any write that is not wholly inside the named region."""
    if region not in REGIONS:
        raise Refused(f"unknown region {region!r} (known: {', '.join(REGIONS)})")
    first, size = REGIONS[region]
    if count <= 0 or lba < first or lba + count > first + size:
        raise Refused(f"LBA {lba:#x}+{count:#x} is outside region {region} ({first:#x}+{size:#x})")
    s0, sn = SAVE_BLOCK
    if not allow_save and lba < s0 + sn and s0 < lba + count:
        raise Refused("range touches the stock SAVE block (0x1E000-0x1E003)")
    if lba + count > TOTAL_SECTORS:
        raise Refused("range runs past the end of the eMMC")


def check_backup(path=BACKUP, expect=None):
    """The full backup must exist and match its recorded hash before anything is written. The
    hash was recorded beside it when it was made (`rockusb.py backup` writes <file>.sha256):
    every device has its own. The hash of the 476 MiB file is cached next to it, keyed by size
    and mtime."""
    path = Path(path)
    if not path.is_file():
        raise Refused(f"backup not found: {path} (make it first: rockusb.py backup)")
    if expect is None:
        try:
            expect = path.with_suffix(path.suffix + ".sha256").read_text().split()[0]
        except (OSError, IndexError):
            raise Refused(f"no recorded hash beside the backup ({path}.sha256): make the backup with rockusb.py backup")
    st = path.stat()
    cache = path.with_suffix(path.suffix + ".hashcache")
    key = [st.st_size, st.st_mtime_ns]
    try:
        c = json.loads(cache.read_text())
        if c["key"] == key:
            digest = c["sha256"]
        else:
            raise KeyError
    except (OSError, ValueError, KeyError):
        h = hashlib.sha256()
        with open(path, "rb") as f:
            while blk := f.read(1 << 22):
                h.update(blk)
        digest = h.hexdigest()
        try:
            cache.write_text(json.dumps({"key": key, "sha256": digest}))
        except OSError:
            pass
    if digest != expect:
        raise Refused(f"backup hash mismatch: {digest} (expected {expect})")
    return path


def validate_image(d, ours=True):
    """Checks every RKnanoFW image must pass before it may go to a firmware slot.
    ours=True adds the layout rules of our own builds; ours=False is for vendor images."""
    try:
        h = rknanofw.parse_header(d)
    except (ValueError, struct.error) as e:
        raise Refused(f"not an RKnanoFW image: {e}")
    fwend = h["size"]
    if fwend % SECTOR or fwend < 0x400:
        raise Refused(f"FwEnd {fwend:#x} is not sector-aligned")
    if fwend >= FWEND_MAX or fwend + SECTOR > SLOT_SECTORS * SECTOR:
        raise Refused(f"FwEnd {fwend:#x} is too large for a slot")
    if len(d) < fwend + SECTOR or d[fwend:fwend + SECTOR] != d[:SECTOR]:
        raise Refused("end copy of the header is missing or different")
    need = (fwend + 0x104000) & ~0xFFFFF
    if len(d) != need + 4:
        raise Refused(f"file length {len(d):#x}, expected {need + 4:#x} (padding rule of the stock updater)")
    if struct.unpack("<I", d[-4:])[0] != rknanofw.rkcrc32(d[:-4]):
        raise Refused("trailer CRC does not match")
    # The loader reads the code stage through header offset 0x6C: the fourth "stage" slot.
    off, size = struct.unpack_from("<II", d, 0x6C)
    if not size or off < SECTOR or off + size > fwend:
        raise Refused("no code stage at header offset 0x6C, or it runs past FwEnd")
    base, secs = rknanofw.parse_stage(d[off:off + size])
    if not secs:
        raise Refused("code stage has no section")
    for i, s in enumerate(secs[:3]):  # the loader copies entries 0 to 2
        for kind in ("code", "data"):
            va, sz = s[f"{kind}_va"], s[f"{kind}_sz"]
            if sz and not (base <= va and va - base + sz <= size):
                raise Refused(f"entry {i} {kind} lies outside the stage")
        for pa, sz in ((s["code_pa"], s["code_sz"]), (s["data_pa"], s["data_sz"]), (s["bss_pa"], s["bss_sz"])):
            if sz and pa + sz > LOADER_STACK and pa < 0x03090000:
                raise Refused(f"entry {i} loads above {LOADER_STACK:#x}: the loader's stack is there")
    e0 = secs[0]
    if e0["code_pa"] != ENTRY0_CODE or e0["data_pa"] != ENTRY0_DATA:
        raise Refused(f"entry 0 must run at {ENTRY0_CODE:#x} with data at {ENTRY0_DATA:#x}")
    if e0["data_sz"] < 8:
        raise Refused("entry 0 has no vector table")
    dv = e0["data_va"] - base
    sp, reset = struct.unpack_from("<II", d, off + dv)
    if not reset & 1 or not (e0["code_pa"] <= reset < e0["code_pa"] + e0["code_sz"]):
        raise Refused(f"reset vector {reset:#x} is not a Thumb address inside entry 0's code")
    if not 0x03000000 < sp <= 0x030A0000:
        raise Refused(f"initial stack pointer {sp:#x} is outside core A's RAM")
    if ours:
        for i, s in enumerate(secs[:3]):
            for pa, sz in ((s["data_pa"], s["data_sz"]), (s["bss_pa"], s["bss_sz"])):
                if sz and pa < ENTRY0_CODE and pa + sz > LOADER_COPY:
                    raise Refused(f"entry {i} data/BSS reaches {LOADER_COPY:#x}: the loader runs from there")
    return h


# ---------------------------------------------------------------- transfers

def read_range(dev, lba, count):
    out = bytearray()
    for pos in range(lba, lba + count, CHUNK):
        out += dev.read(pos, min(CHUNK, lba + count - pos))
    return bytes(out)


def write_verified(dev, lba, data, region, skip_same=True, progress=None):
    """Write sectors with a read-back compare of every chunk. Returns (written, skipped)."""
    if len(data) % SECTOR:
        raise Refused("data is not a whole number of sectors")
    count = len(data) // SECTOR
    check_range(lba, count, region)
    written = skipped = 0
    for i in range(0, count, CHUNK):
        n = min(CHUNK, count - i)
        want = data[i * SECTOR:(i + n) * SECTOR]
        if skip_same and dev.read(lba + i, n) == want:
            skipped += n
        else:
            dev.write(lba + i, want)
            if dev.read(lba + i, n) != want:
                raise IOError(f"read-back mismatch at LBA {lba + i:#x}; stop and re-enter loader mode before any boot")
            written += n
        if progress:
            progress(i + n, count)
    return written, skipped


def flash_slot(dev, slot, image, ours=True, dry_run=False, progress=None):
    """Install an image into fw1 or fw2: header sector zeroed first, body, header last.
    Only FwEnd + one sector is written; the rest of the slot is left as it is."""
    if slot not in ("fw1", "fw2"):
        raise Refused("slot must be fw1 or fw2")
    h = validate_image(image, ours=ours)
    check_backup()
    first, _ = REGIONS[slot]
    body = image[SECTOR:h["size"] + SECTOR]  # includes the end copy of the header
    nsec = 1 + len(body) // SECTOR
    check_range(first, nsec, slot)
    cur = read_range(dev, first, nsec)
    same = cur == image[:nsec * SECTOR]
    log(f"flash {slot}: image dated {h['date']} v{h['version']}, {nsec} sectors at LBA {first:#x}"
        f"{' (already identical)' if same else ''}{' [dry run]' if dry_run else ''}")
    if dry_run or same:
        return 0
    write_verified(dev, first, bytes(SECTOR), slot, skip_same=False)          # 1. no valid header
    w, s = write_verified(dev, first + 1, body, slot, progress=progress)       # 2. body + end copy
    write_verified(dev, first, image[:SECTOR], slot, skip_same=False)          # 3. header last
    if read_range(dev, first, nsec) != image[:nsec * SECTOR]:
        raise IOError(f"final verify of {slot} failed")
    log(f"flash {slot}: done, {w + 2} sectors written, {s} unchanged, verified")
    return w + 2


def backup_slice(lba, count, path=None):
    path = check_backup() if path is None else Path(path)
    with open(path, "rb") as f:
        f.seek(lba * SECTOR)
        d = f.read(count * SECTOR)
    if len(d) != count * SECTOR:
        raise Refused("backup is shorter than the requested range")
    return d


def restore_slot(dev, slot, dry_run=False, progress=None):
    """Put back the whole slot exactly as it is in the backup (stock V1.7.8), header last."""
    first, size = REGIONS[slot]
    data = backup_slice(first, size)
    validate_image_in_slot(data)
    log(f"restore {slot} from backup: {size} sectors at LBA {first:#x}{' [dry run]' if dry_run else ''}")
    if dry_run:
        return 0
    if read_range(dev, first, size) == data:
        log(f"restore {slot}: already identical to the backup")
        return 0
    write_verified(dev, first, bytes(SECTOR), slot, skip_same=False)   # no valid header meanwhile
    w, s = write_verified(dev, first + 1, data[SECTOR:], slot, progress=progress)
    w2, _ = write_verified(dev, first, data[:SECTOR], slot, skip_same=False)
    log(f"restore {slot}: done, {w + w2} sectors written, {s} unchanged, verified")
    return w + w2


def validate_image_in_slot(data):
    """A slot as stored on the eMMC: header, body, end copy; no file padding or CRC."""
    h = rknanofw.parse_header(data)
    if data[h["size"]:h["size"] + SECTOR] != data[:SECTOR]:
        raise Refused("slot content has no matching end copy of the header")
    return h


def rehearse(dev, step, progress=None):
    """Prove the write path with data that is already there (plan section 10.4).
    step 1: 32 zero sectors over zeros in unused padding of fw2. step 2: all of fw2 from the
    backup. step 3: a pattern into that padding, then the zeros again."""
    first, size = REGIONS["fw2"]
    slot = backup_slice(first, size)
    h = validate_image_in_slot(slot)
    if step == 1:
        lba = first + h["size"] // SECTOR + 1 + 0x100  # past the end copy of the header
        want = backup_slice(lba, CHUNK)
        if any(want) or lba + CHUNK > first + size:
            raise Refused("the chosen part of fw2 is not unused zero padding in the backup")
        if dev.read(lba, CHUNK) != want:
            raise Refused("device differs from the backup in the rehearsal range; not writing")
        log(f"rehearsal 1: writing {CHUNK} zero sectors over zeros at LBA {lba:#x}")
        write_verified(dev, lba, want, "fw2", skip_same=False)
        log("rehearsal 1: read-back identical")
        return CHUNK
    if step == 2:
        if read_range(dev, first, 1) != slot[:SECTOR]:
            raise Refused("fw2 header on the device differs from the backup; not rehearsing over it")
        log(f"rehearsal 2: rewriting all of fw2 ({size} sectors) with its own bytes")
        w, _ = write_verified(dev, first, slot, "fw2", skip_same=False, progress=progress)
        log(f"rehearsal 2: {w} sectors written and verified")
        return w
    if step == 3:
        # A write that really changes the medium: a pattern into the same unused padding,
        # read back, then the zeros put back and read back.
        lba = first + h["size"] // SECTOR + 1 + 0x100
        zeros = backup_slice(lba, CHUNK)
        if any(zeros) or dev.read(lba, CHUNK) != zeros:
            raise Refused("the rehearsal range is not zero padding on both the backup and the device")
        pattern = bytes((i * 7 + (i >> 8) * 13 + 0x5A) & 0xFF for i in range(CHUNK * SECTOR))
        log(f"rehearsal 3: writing a pattern at LBA {lba:#x}")
        try:
            write_verified(dev, lba, pattern, "fw2", skip_same=False)
            log("rehearsal 3: pattern read back identical: writes land")
        finally:
            write_verified(dev, lba, zeros, "fw2", skip_same=False)
            log("rehearsal 3: zeros restored and verified")
        return CHUNK
    raise Refused("step must be 1, 2 or 3")
