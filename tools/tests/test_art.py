# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors
"""Cover art end to end on the host: pictures made here, put into FLAC and MP3 stubs on a disk
image, indexed, decoded by the device's code (ap30-lib art) and compared with Pillow's decode.
Skipped when the host build or Pillow/numpy is missing."""
import io
import struct
import subprocess
from pathlib import Path

import pytest

np = pytest.importorskip("numpy")
Image = pytest.importorskip("PIL.Image")
ImageDraw = pytest.importorskip("PIL.ImageDraw")

ROOT = Path(__file__).resolve().parents[2]
TOOL = ROOT / "build/host/ap30-lib"
pytestmark = pytest.mark.skipif(not TOOL.is_file(), reason="host build not present (cmake --preset host)")
T = 104
BG = (0x20, 0x20, 0x20)         # the tool's background, 0x2104 in RGB565


def picture(w, h, seed):
    """Smooth colours with a few shapes: what a cover looks like to a JPEG coder."""
    y, x = np.mgrid[0:h, 0:w]
    a = np.stack([(x * 255 // w + seed * 40) % 256, (y * 255 // h), ((x + y) * 255 // (w + h))], axis=2).astype(np.uint8)
    im = Image.fromarray(a, "RGB")
    d = ImageDraw.Draw(im)
    d.ellipse((w // 5, h // 5, w // 2, h // 2), fill=(250, 240, 30))
    d.rectangle((w // 2, h // 2, w * 9 // 10, h * 8 // 10), fill=(20, 30, 200))
    return im


def jpeg(im, **kw):
    b = io.BytesIO()
    im.save(b, "JPEG", quality=88, **kw)
    return b.getvalue()


def flac(album, data, mime=b"image/jpeg", pic_type=3):
    info = struct.pack(">HH", 4096, 4096) + b"\0" * 6 + ((44100 << 44) | (1 << 41) | (15 << 36) | 441000).to_bytes(8, "big") + b"\0" * 16
    tags = [f"ALBUM={album}", "ARTIST=Test", f"TITLE={album}", "TRACKNUMBER=1"]
    vc = struct.pack("<I", 4) + b"test" + struct.pack("<I", len(tags))
    for t in tags:
        vc += struct.pack("<I", len(t.encode())) + t.encode()
    out = b"fLaC" + bytes([0]) + len(info).to_bytes(3, "big") + info + bytes([4]) + len(vc).to_bytes(3, "big") + vc
    if data is not None:
        pic = struct.pack(">II", pic_type, len(mime)) + mime + struct.pack(">I", 0) + struct.pack(">IIII", 0, 0, 24, 0)
        pic += struct.pack(">I", len(data)) + data
        out += bytes([0x86]) + len(pic).to_bytes(3, "big") + pic
    else:
        out = out[:4 + 4 + len(info)] + bytes([0x84]) + out[4 + 4 + len(info) + 1:]
    return out + b"\xff\xf8\xc9\x18" + b"\0" * 4096


def syncsafe(n):
    return bytes([(n >> 21) & 127, (n >> 14) & 127, (n >> 7) & 127, n & 127])


def mp3(album, data):
    def frame(fid, body):
        return fid + struct.pack(">I", len(body)) + b"\0\0" + body
    body = frame(b"TALB", b"\0" + album.encode()) + frame(b"TIT2", b"\0" + album.encode()) + frame(b"TPE1", b"\0Test")
    body += frame(b"APIC", b"\0image/jpeg\0\x03cover\0" + data)
    return b"ID3\x03\0\0" + syncsafe(len(body)) + body + (b"\xff\xfb\x90\x64" + b"\0" * 413) * 40


def box(name, body):
    return struct.pack(">I", 8 + len(body)) + name + body


def m4a(data, kind=13, big_mdat=False):
    """An MP4 as far as the cover reader goes: ftyp, mdat, then moov with the picture at its end."""
    ilst = box(b"\xa9alb", box(b"data", struct.pack(">II", 1, 0) + b"Album"))
    ilst += box(b"covr", box(b"data", struct.pack(">II", kind, 0) + data))
    meta = box(b"meta", b"\0\0\0\0" + box(b"hdlr", b"\0" * 25) + box(b"ilst", ilst))
    moov = box(b"moov", box(b"mvhd", b"\0" * 100) + box(b"udta", meta))
    audio = b"\0" * 3000
    mdat = struct.pack(">I", 1) + b"mdat" + struct.pack(">Q", 16 + len(audio)) + audio if big_mdat else box(b"mdat", audio)
    return box(b"ftyp", b"M4A \0\0\0\0M4A mp42") + mdat + moov


def reference(im):
    m = max(im.size)
    w, h = max(1, im.size[0] * T // m), max(1, im.size[1] * T // m)
    ref = Image.new("RGB", (T, T), BG)
    ref.paste(im.convert("RGB").resize((w, h), Image.BOX), ((T - w) // 2, (T - h) // 2))
    return np.asarray(ref).astype(np.int16)


# name (the album: the sheet is in this order), picture, how it is coded, largest mean error allowed
def cases():
    big, wide, small, tall = picture(500, 500, 0), picture(640, 400, 1), picture(80, 80, 2), picture(300, 480, 3)
    huge = picture(1280, 1280, 4)
    return [
        ("A00 baseline 420", big, jpeg(big, subsampling=2), 8),
        ("A01 baseline 444 wide", wide, jpeg(wide, subsampling=0), 8),
        ("A02 baseline 422 tall", tall, jpeg(tall, subsampling=1), 8),
        ("A03 baseline small", small, jpeg(small, subsampling=2), 10),
        ("A04 baseline grey", big.convert("L"), jpeg(big.convert("L")), 8),
        ("A05 baseline restart", big, jpeg(big, subsampling=2, restart_marker_blocks=7), 8),
        ("A06 baseline large", huge, jpeg(huge, subsampling=2), 8),
        ("A07 progressive 420", huge, jpeg(huge, subsampling=2, progressive=True), 14),
        ("A08 progressive 444 wide", wide, jpeg(wide, subsampling=0, progressive=True), 20),
        ("A09 progressive grey", huge.convert("L"), jpeg(huge.convert("L"), progressive=True), 14),
        ("A10 progressive restart", huge, jpeg(huge, subsampling=2, progressive=True, restart_marker_blocks=5), 14),
        ("A11 progressive 422 tall", tall, jpeg(tall, subsampling=1, progressive=True), 20),
    ]


@pytest.fixture(scope="module")
def sheet(tmp_path_factory):
    d = tmp_path_factory.mktemp("art")
    music = d / "music"
    music.mkdir()
    cs = cases()
    for name, _, data, _ in cs:
        (music / (name.replace(" ", "_") + ".flac")).write_bytes(flac(name, data))
    (music / "B00.mp3").write_bytes(mp3("B00 id3 apic", cs[0][2]))
    (music / "C00.flac").write_bytes(flac("C00 no picture", None))
    png = io.BytesIO()
    cs[0][1].save(png, "PNG")
    (music / "C01.flac").write_bytes(flac("C01 png", png.getvalue(), mime=b"image/png"))
    (music / "C02.flac").write_bytes(flac("C02 truncated", cs[0][2][:3000]))
    (music / "C03.flac").write_bytes(flac("C03 garbage", b"\xff\xd8" + bytes(range(256)) * 20))
    img, out = d / "int.img", d / "sheet.ppm"
    subprocess.run([TOOL, "mkdisk", img, "64", music], check=True, capture_output=True)
    subprocess.run([TOOL, "build", img], check=True, capture_output=True)
    r = subprocess.run([TOOL, "art", img, out], check=True, capture_output=True, text=True)
    px = np.asarray(Image.open(out).convert("RGB")).astype(np.int16)
    return px, r.stdout


def tile(px, k):
    y, x = (k // 16) * T, (k % 16) * T
    return px[y:y + T, x:x + T]


def test_counts(sheet):
    _, text = sheet
    assert "17 albums: 13 decoded, 1 without a picture, 0 read errors, 3 not decodable, 0 too large" in text


@pytest.mark.parametrize("k", range(12))
def test_decoded_like_pillow(sheet, k):
    px, _ = sheet
    name, im, _, limit = cases()[k]
    err = np.abs(tile(px, k) - reference(im)).mean()
    assert err < limit, f"{name}: mean error {err:.1f}"


def test_id3_picture(sheet):
    px, _ = sheet
    assert np.abs(tile(px, 12) - reference(cases()[0][1])).mean() < 8


FUZZ = ROOT / "build/host/ap30-artfuzz"


def mutants(seed, rounds):
    """Damaged copies of the test files: bytes changed, runs cut out, repeated or cut short."""
    import random
    rng = random.Random(seed)
    cs = cases()
    base = [flac(n, d) for n, _, d, _ in cs] + [mp3("x", cs[0][2]), mp3("y", cs[7][2]), m4a(cs[0][2]), m4a(cs[7][2], big_mdat=True)]
    for _ in range(rounds):
        b = bytearray(rng.choice(base))
        b = b[:rng.randrange(200, len(b))] if rng.random() < 0.3 else b[:min(len(b), 60000)]
        for _ in range(rng.choice((1, 1, 2, 4, 16))):
            i = rng.randrange(len(b))
            how = rng.random()
            if how < 0.5:
                b[i] = rng.choice((0, 0xff, 0x7f, 0x80, rng.randrange(256)))
            elif how < 0.7:
                del b[i:i + rng.randrange(1, 64)]
            elif how < 0.85:
                b[i:i] = b[i:i + rng.randrange(1, 64)]
            else:                                   # the first 1.5 KiB hold the tables and sizes
                j = rng.randrange(min(len(b), 1500))
                b[j] = rng.randrange(256)
            if not b:
                b = bytearray(b"x")
        yield bytes(b)


@pytest.mark.skipif(not FUZZ.is_file(), reason="host build not present")
def test_damaged_files_never_crash(tmp_path):
    files = []
    for k, m in enumerate(mutants(1, 600)):
        p = tmp_path / f"m{k}"
        p.write_bytes(m)
        files.append(p)
    r = subprocess.run([FUZZ, *files], capture_output=True, text=True)
    assert r.returncode == 0, r.stderr[-3000:]


@pytest.mark.skipif(not FUZZ.is_file(), reason="host build not present")
def test_mp4_cover(tmp_path):
    cs = cases()
    png = io.BytesIO()
    cs[0][1].save(png, "PNG")
    files = {"a.m4a": m4a(cs[0][2]), "b.m4a": m4a(cs[7][2], big_mdat=True), "c.m4a": m4a(png.getvalue(), kind=14),
             "d.m4a": m4a(cs[0][2])[:-2000]}
    for n, b in files.items():
        (tmp_path / n).write_bytes(b)
    r = subprocess.run([FUZZ, *(tmp_path / n for n in files)], capture_output=True, text=True)
    # two decoded; the PNG is found but not read; the cut file's boxes run past its end
    assert "4 files: 2 decoded, 1 none, 0 read, 1 format, 0 too large" in r.stdout, r.stdout + r.stderr
