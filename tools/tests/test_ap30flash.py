# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors
"""Guards of ap30flash, against an in-memory device. The tests that need the stock image
or the backup skip when those private files are absent."""
import struct
import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
import ap30flash as F  # noqa: E402
import rknanofw  # noqa: E402

ROOT = Path(__file__).resolve().parents[2]
STOCK = ROOT / "HIFIYF18.IMG"
need_stock = pytest.mark.skipif(not STOCK.is_file(), reason="stock image not present")
need_backup = pytest.mark.skipif(not F.BACKUP.is_file(), reason="backup not present")


class FakeDev:
    def __init__(self, fill=None, fail_at=None, corrupt_at=None):
        self.mem = {}
        self.writes = []
        self.fill = fill
        self.fail_at, self.corrupt_at = fail_at, corrupt_at

    def _get(self, lba):
        if lba in self.mem:
            return self.mem[lba]
        return self.fill(lba) if self.fill else bytes(F.SECTOR)

    def read(self, lba, count):
        assert 0 < count <= F.CHUNK
        return b"".join(self._get(lba + i) for i in range(count))

    def write(self, lba, data):
        assert len(data) % F.SECTOR == 0 and 0 < len(data) // F.SECTOR <= F.CHUNK
        assert lba >= 0
        if self.fail_at is not None and lba <= self.fail_at < lba + len(data) // F.SECTOR:
            raise IOError("injected write failure")
        self.writes.append((lba, len(data) // F.SECTOR))
        for i in range(len(data) // F.SECTOR):
            blk = data[i * F.SECTOR:(i + 1) * F.SECTOR]
            if self.corrupt_at == lba + i:
                blk = bytes(b ^ 0xFF for b in blk)
            self.mem[lba + i] = blk


def make_image(code_pa=F.ENTRY0_CODE, data_pa=F.ENTRY0_DATA, bss=(0x03005000, 0x100), reset=None,
               code=b"\x00\xbf" * 64, pad=True):
    """A minimal valid image: header, one-entry stage, end copy, padding, CRC."""
    vec = struct.pack("<II", 0x03004000, (code_pa | 1) if reset is None else reset)
    base = 0x03050000
    desc_end = 8 + 32
    stage = struct.pack("<II", base, 1)
    stage += struct.pack("<8I", base + desc_end, code_pa, len(code), base + desc_end + len(code), data_pa,
                         len(vec), bss[0], bss[1])
    stage += code + vec
    stage += bytes(-len(stage) % 512)
    hdr = bytearray(0x200)
    struct.pack_into("<HBB3H", hdr, 0, 0x2026, 0x20, 0x11, 1, 0, 0)
    hdr[0x10:0x18] = b"Rockchip"
    struct.pack_into("<I", hdr, 0x50, 4)
    struct.pack_into("<II", hdr, 0x6C, 0x200, len(stage))
    fwend = 0x200 + len(stage)
    struct.pack_into("<I", hdr, 0x1F4, fwend)
    hdr[0x1F8:0x200] = b"RKnanoFW"
    body = bytes(hdr) + stage + bytes(hdr)
    if pad:
        body += bytes(((fwend + 0x104000) & ~0xFFFFF) - len(body))
    return body + struct.pack("<I", rknanofw.rkcrc32(body))


@pytest.fixture
def no_backup_check(monkeypatch):
    monkeypatch.setattr(F, "check_backup", lambda *a, **k: F.BACKUP)
    monkeypatch.setattr(F, "log", lambda m: None)


def test_header_offsets_match_parser():
    h = rknanofw.parse_header(make_image())
    assert h["size"] == 0x200 + 0x200 and h["groups"]["stage"][1][3] == (0x200, 0x200)


def test_minimal_image_is_valid():
    F.validate_image(make_image())


@pytest.mark.parametrize("lba,count,region", [
    (-1, 1, "fw1"), (0, 0, "fw1"), (0xEFFF, 2, "fw1"), (0xEFFF, 1, "fw2"), (0x1DFFF, 2, "fw2"),
    (0x1E000, 1, "fw2"), (0x1E000, 4, "user"), (0x82040 - 1, 1, "user"), (0xEDFFF, 2, "user"),
    (0, 1, "boot"), (0x20000, 1, "sys"),
])
def test_range_fence_refuses(lba, count, region):
    with pytest.raises(F.Refused):
        F.check_range(lba, count, region)


def test_no_region_contains_the_save_block():
    s0, sn = F.SAVE_BLOCK
    for first, size in F.REGIONS.values():
        assert first + size <= s0 or first >= s0 + sn


def test_range_fence_accepts_whole_regions():
    for name, (first, size) in F.REGIONS.items():
        F.check_range(first, size, name)


@pytest.mark.parametrize("kw,why", [
    (dict(code_pa=0x03060000), "entry 0 must run"),
    (dict(data_pa=0x03008000), "entry 0 must run"),
    (dict(reset=0x03050000), "reset vector"),
    (dict(reset=0x03070001), "reset vector"),
    (dict(bss=(0x03049000, 0x2000)), "loader runs from there"),
    (dict(bss=(0x03087000, 0x2000)), "loader's stack"),
    (dict(pad=False), "file length"),
])
def test_image_rules(kw, why):
    with pytest.raises(F.Refused, match=why):
        F.validate_image(make_image(**kw))


def test_image_damage_is_refused():
    img = bytearray(make_image())
    for off, why in ((0x1F8, "RKnanoFW"), (0x400 + 5, "end copy"), (len(img) - 1, "CRC"), (0x300, "CRC")):
        bad = bytearray(img)
        bad[off] ^= 1
        with pytest.raises(F.Refused, match=why):
            F.validate_image(bytes(bad))


def test_flash_order_and_content(no_backup_check):
    img = make_image()
    dev = FakeDev(fill=lambda lba: b"\xAA" * 512)
    F.flash_slot(dev, "fw2", img)
    first = F.REGIONS["fw2"][0]
    assert dev.writes[0] == (first, 1) and dev.writes[-1] == (first, 1)       # header zeroed first, written last
    assert all(first <= lba and lba + n <= first + 3 for lba, n in dev.writes)  # header, stage, end copy only
    assert F.read_range(dev, first, 3) == img[:3 * 512]
    assert dev.read(first + 3, 1) == b"\xAA" * 512                            # rest of the slot untouched


def test_flash_leaves_no_valid_header_when_interrupted(no_backup_check):
    img = make_image()
    first = F.REGIONS["fw1"][0]
    dev = FakeDev(fail_at=first + 2)
    with pytest.raises(IOError):
        F.flash_slot(dev, "fw1", img)
    assert dev.read(first, 1) == bytes(512)


def test_flash_detects_bad_readback(no_backup_check):
    dev = FakeDev(corrupt_at=F.REGIONS["fw1"][0] + 1)
    with pytest.raises(IOError, match="read-back"):
        F.flash_slot(dev, "fw1", make_image())


def test_flash_dry_run_and_identical_write_nothing(no_backup_check):
    img = make_image()
    dev = FakeDev()
    F.flash_slot(dev, "fw1", img, dry_run=True)
    assert dev.writes == []
    F.flash_slot(dev, "fw1", img)
    n = len(dev.writes)
    F.flash_slot(dev, "fw1", img)
    assert len(dev.writes) == n


def test_flash_refuses_other_regions(no_backup_check):
    with pytest.raises(F.Refused):
        F.flash_slot(FakeDev(), "user", make_image())


def test_backup_check_refuses_wrong_or_missing(tmp_path):
    with pytest.raises(F.Refused, match="not found"):
        F.check_backup(tmp_path / "nope.bin")
    p = tmp_path / "b.bin"
    p.write_bytes(b"x" * 1000)
    with pytest.raises(F.Refused, match="no recorded hash"):
        F.check_backup(p)
    import hashlib
    side = tmp_path / "b.bin.sha256"
    side.write_text("0" * 64 + "  b.bin\n")
    with pytest.raises(F.Refused, match="mismatch"):
        F.check_backup(p)
    assert F.check_backup(p, hashlib.sha256(b"x" * 1000).hexdigest()) == p
    side.write_text(hashlib.sha256(b"x" * 1000).hexdigest() + "  b.bin\n")   # as `rockusb.py backup` records it
    assert F.check_backup(p) == p


@need_stock
def test_stock_image_passes_as_vendor_image():
    h = F.validate_image(STOCK.read_bytes(), ours=False)
    assert h["size"] == 0x1B90000


@need_backup
def test_backup_is_the_recorded_one_and_slots_hold_stock():
    F.check_backup()
    for slot in ("fw1", "fw2"):
        first, size = F.REGIONS[slot]
        assert F.validate_image_in_slot(F.backup_slice(first, size))["size"] == 0x1B90000


@need_backup
def test_rehearsal_and_restore_against_a_device_that_matches_the_backup(monkeypatch):
    monkeypatch.setattr(F, "log", lambda m: None)
    f = open(F.BACKUP, "rb")

    def fill(lba):
        f.seek(lba * 512)
        return f.read(512)

    dev = FakeDev(fill=fill)
    assert F.rehearse(dev, 1) == F.CHUNK
    lba, n = dev.writes[0]
    first, size = F.REGIONS["fw2"]
    assert first + 0xDC81 <= lba and lba + n <= first + 0xE000 and dev.read(lba, n) == bytes(n * 512)
    dev.writes.clear()
    F.restore_slot(dev, "fw1")
    assert dev.writes == []                    # already identical: nothing to write
    dev.mem[5] = b"\x55" * 512                 # damage one sector of fw1
    F.restore_slot(dev, "fw1")
    assert dev.writes == [(0, 1), (1, 32), (0, 1)]
    assert dev.read(5, 1) == fill(5)


@need_backup
def test_rehearsal_refuses_when_device_differs(monkeypatch):
    monkeypatch.setattr(F, "log", lambda m: None)
    dev = FakeDev(fill=lambda lba: b"\x11" * 512)
    with pytest.raises(F.Refused):
        F.rehearse(dev, 1)
    with pytest.raises(F.Refused):
        F.rehearse(dev, 2)
    assert dev.writes == []
