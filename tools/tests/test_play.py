# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors
"""The device's decoder glue (FLAC, MP3, AAC and ALAC in M4A, Opus, Vorbis, WavPack,
WAV, AIFF) and its equaliser in
the output, run on the PC by ap30-play: without a curve every sample of a lossless file comes
out as it went in, and a lossy one comes out of the source's length, in step with it and close
to it; with a curve, tones come out changed by what the design says, measured."""
import math
import random
import re
import shutil
import struct
import subprocess
import sys
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[2]
PLAY = ROOT / "build/host/ap30-play"
pytestmark = pytest.mark.skipif(not PLAY.is_file(), reason="host build not present (cmake --preset host)")
needs_flac = pytest.mark.skipif(not shutil.which("flac"), reason="the flac encoder is not installed")
needs_lame = pytest.mark.skipif(not shutil.which("lame"), reason="the lame encoder is not installed")
needs_ffmpeg = pytest.mark.skipif(not shutil.which("ffmpeg"), reason="ffmpeg is not installed")


def wav(path, rate, bits, channels, samples):
    """samples: integers of 'bits' bits, the channels in turn"""
    width = bits // 8
    data = b"".join(s.to_bytes(width, "little", signed=True) for s in samples)
    path.write_bytes(b"RIFF" + struct.pack("<I", 36 + len(data)) + b"WAVEfmt " +
                     struct.pack("<IHHIIHH", 16, 1, channels, rate, rate * channels * width, channels * width, bits) +
                     b"data" + struct.pack("<I", len(data)) + data)


def aiff(path, rate, bits, channels, samples):
    width = bits // 8
    data = b"".join(s.to_bytes(width, "big", signed=True) for s in samples)
    e = rate.bit_length() - 1
    rate80 = struct.pack(">HQ", 16383 + e, rate << (63 - e))
    comm = struct.pack(">hIh", channels, len(samples) // channels, bits) + rate80
    body = b"AIFF" + b"COMM" + struct.pack(">I", len(comm)) + comm + b"SSND" + struct.pack(">III", len(data) + 8, 0, 0) + data
    path.write_bytes(b"FORM" + struct.pack(">I", len(body)) + body)


def flac(src):
    dst = src.with_suffix(".flac")
    subprocess.run(["flac", "-s", "-f", src, "-o", dst], check=True, capture_output=True)
    return dst


def play(src, *args):
    """What the tool says, and the samples it wrote as the ring holds them (left-justified in
    16 or 32 bits), the two channels in turn"""
    out = src.parent / "out.wav"
    said = subprocess.run([PLAY, src, out, *args], check=True, capture_output=True, text=True).stdout
    raw = out.read_bytes()
    channels, rate, _, _, bits = struct.unpack("<HIIHH", raw[22:36])
    assert raw[:4] == b"RIFF" and channels == 2 and struct.unpack("<I", raw[40:44])[0] == len(raw) - 44
    fmt = "<%d%s" % ((len(raw) - 44) // (bits // 8), "h" if bits == 16 else "i")
    return said, rate, bits, list(struct.unpack(fmt, raw[44:]))


def noise(n, bits, seed):
    r = random.Random(seed)
    top = 1 << (bits - 1)
    return [r.randrange(-top, top) for _ in range(n)]


@needs_flac
@pytest.mark.parametrize("rate,bits", [(44100, 16), (48000, 24), (96000, 24), (22050, 16), (192000, 24)])
def test_flac_untouched(tmp_path, rate, bits):
    src = noise(2 * 9000, bits, rate + bits)
    wav(tmp_path / "a.wav", rate, bits, 2, src)
    for f in (flac(tmp_path / "a.wav"), tmp_path / "a.wav"):
        said, r, b, got = play(f)
        assert r == rate and b == (16 if bits == 16 else 32) and "untouched" in said
        assert got == [s << (b - bits) for s in src], f.name
    assert f"{rate} Hz, 2 channels, {bits} bits, 9000 frames from 0 of 9000" in said


@needs_flac
def test_mono_and_aiff(tmp_path):
    src = noise(5000, 16, 3)
    wav(tmp_path / "m.wav", 44100, 16, 1, src)
    twice = [s for s in src for _ in (0, 1)]
    assert play(flac(tmp_path / "m.wav"))[3] == twice           # one channel: the same on both sides
    assert play(tmp_path / "m.wav")[3] == twice
    src = noise(2 * 4000, 24, 4)
    aiff(tmp_path / "b.aiff", 48000, 24, 2, src)
    said, rate, bits, got = play(tmp_path / "b.aiff")
    assert (rate, bits) == (48000, 32) and got == [s << 8 for s in src] and "PCM: 48000 Hz" in said


def level(samples, rate, hz, full):
    """The level of a tone in the last second of one channel, against full scale, in dB"""
    part = samples[-rate:]
    re_ = sum(s * math.cos(2 * math.pi * hz * i / rate) for i, s in enumerate(part))
    im = sum(s * math.sin(2 * math.pi * hz * i / rate) for i, s in enumerate(part))
    return 20 * math.log10(2 * math.hypot(re_, im) / len(part) / full)


@needs_flac
@pytest.mark.parametrize("rate,bits,args", [
    (44100, 16, ["--eq", "More bass"]), (48000, 24, ["--eq", "Voice"]), (44100, 16, ["--own", "6,-3,0,4,-12"]),
    (96000, 24, ["--eq", "Car"]), (8000, 16, ["--eq", "Soft"])])
def test_curve_measured(tmp_path, rate, bits, args):
    """Three tones of -20 dB go in; what comes out has the levels the design gives for them"""
    tones = [50, 1000, 3000] if rate < 16000 else [50, 1000, 7000]
    full = 1 << (bits - 1)
    src = []
    for i in range(2 * rate):
        v = round(sum(0.1 * full * math.sin(2 * math.pi * hz * i / rate) for hz in tones))
        src += [v, v]
    wav(tmp_path / "t.wav", rate, bits, 2, src)
    said, _, out_bits, got = play(flac(tmp_path / "t.wav"), *args, "--at", ",".join(map(str, tones)))
    assert "at work" in said
    want = {int(hz): float(db) for hz, db in re.findall(r"at (\d+) Hz: ([-+.\d]+) dB", said)}
    assert sorted(want) == tones and max(want.values()) - min(want.values()) > 0.5  # the curve does something
    for side in (0, 1):
        for hz in tones:
            measured = level(got[side::2], rate, hz, 1 << (out_bits - 1)) + 20
            assert abs(measured - want[hz]) < 0.02, (side, hz, measured, want[hz])
    assert max(abs(s) for s in got) < (1 << (out_bits - 1)) - 1                 # nothing reached the end of the scale


@needs_flac
def test_left_out_at_a_high_rate(tmp_path):
    """Six filters at 96 kHz are more than the device affords: the track is not touched"""
    src = noise(2 * 6000, 24, 9)
    wav(tmp_path / "h.wav", 96000, 24, 2, src)
    said, _, _, got = play(flac(tmp_path / "h.wav"), "--own", "3,3,3,3,3,3")
    assert "left out at this rate" in said and got == [s << 8 for s in src]
    said, _, _, got = play(flac(tmp_path / "h.wav"), "--eq", "Bass")             # two filters fit
    assert "at work, 2 filters" in said and got != [s << 8 for s in src]


def test_refused(tmp_path):
    (tmp_path / "x.wav").write_bytes(b"RIFF" + bytes(100))
    r = subprocess.run([PLAY, tmp_path / "x.wav", tmp_path / "o.wav"], capture_output=True, text=True)
    assert r.returncode == 1 and "refuses" in r.stderr
    src = noise(6 * 100, 16, 1)
    wav(tmp_path / "six.wav", 44100, 16, 6, src)
    r = subprocess.run([PLAY, tmp_path / "six.wav", tmp_path / "o.wav"], capture_output=True, text=True)
    assert r.returncode == 1 and "refuses" in r.stderr


# ---- MP3, and M4A through core A's container reader ----

def music(rate, frames, channels=2):
    """Tones that differ on the two sides, at a third of full scale: what a lossy encoder keeps well"""
    out = []
    for i in range(frames):
        l = sum(math.sin(2 * math.pi * hz * i / rate) for hz in (220, 1000, 3100))
        r = sum(math.sin(2 * math.pi * hz * i / rate) for hz in (330, 1500, 2300))
        out += [round(3500 * l), round(3500 * r)][:channels]
    return out


def error_db(got, src, first=0):
    """The difference between two signals in step, against the source's level, in dB"""
    assert len(got) == len(src)
    diff = sum((a - b) ** 2 for a, b in zip(got[first:], src[first:]))
    return 10 * math.log10((diff + 1e-9) / sum(b * b for b in src[first:]))


def ffmpeg(src, dst, *args):
    subprocess.run(["ffmpeg", "-loglevel", "error", "-y", "-i", src, *args, dst], check=True, capture_output=True)
    return dst


def reference(src, *decoder):
    """ffmpeg's decode of a lossy file, 16 bits, the channels as they are"""
    raw = subprocess.run(["ffmpeg", "-loglevel", "error", *decoder, "-i", src, "-f", "s16le", "-"], check=True, capture_output=True).stdout
    return list(struct.unpack("<%dh" % (len(raw) // 2), raw))


def close_to(got, src, ref, channels, limit=-60):
    """Our decode against the source (what the encoder kept of it) and against another decoder"""
    both = src if channels == 2 else [s for s in src for _ in (0, 1)]
    assert error_db(got, both) < -20
    assert error_db(got[2:], both[:-2]) > -15                   # (one frame out of step would show)
    ref = ref if channels == 2 else [s for s in ref for _ in (0, 1)]
    assert error_db(got, ref) < limit
    return both


def start_frame(said):
    return int(re.search(r"frames from (\d+) of", said).group(1))


@needs_lame
@needs_ffmpeg
@pytest.mark.parametrize("rate,channels,args", [
    (44100, 2, ["-b", "192"]), (44100, 2, ["-V", "2"]), (48000, 1, ["-b", "128"]), (22050, 2, ["-b", "96"]),
    (11025, 2, ["-b", "64"])])
def test_mp3(tmp_path, rate, channels, args):
    """Encoder and decoder delays are taken off: the length is the source's and the samples in step"""
    frames = rate * 3 // 2 + 77
    src = music(rate, frames, channels)
    wav(tmp_path / "a.wav", rate, 16, channels, src)
    subprocess.run(["lame", "--quiet", *args, tmp_path / "a.wav", tmp_path / "a.mp3"], check=True)
    said, r, bits, got = play(tmp_path / "a.mp3")
    assert f"MP3: {rate} Hz, {channels} channels, 16 bits, {frames} frames from 0 of {frames}" in said and ", 0 errors" in said
    assert (r, bits) == (rate, 16)
    close_to(got, src, reference(tmp_path / "a.mp3"), channels)


@needs_lame
def test_mp3_tag_and_seek(tmp_path):
    """A tag with a picture before the stream is jumped over; a start in the middle lands on the
    source's samples of that place"""
    rate, frames = 44100, 44100 * 4
    src = music(rate, frames)
    wav(tmp_path / "a.wav", rate, 16, 2, src)
    (tmp_path / "c.jpg").write_bytes(b"\xff\xd8\xff\xe0" + bytes(random.Random(5).randrange(256) for _ in range(40000)))
    subprocess.run(["lame", "--quiet", "-V", "4", "--tt", "Title", "--ta", "Artist", "--ti", tmp_path / "c.jpg",
                    tmp_path / "a.wav", tmp_path / "a.mp3"], check=True)
    assert (tmp_path / "a.mp3").read_bytes()[:3] == b"ID3"
    said, _, _, got = play(tmp_path / "a.mp3")
    assert f"{frames} frames from 0 of {frames}" in said and error_db(got, src) < -20
    said, _, _, part = play(tmp_path / "a.mp3", "--from", "2500")
    at = start_frame(said)
    assert at == 110250 and f"of {frames}" in said and len(part) == 2 * (frames - at)
    # the place is a frame boundary near the target (the table of contents has 100 points):
    # once the decoder has its past, the samples are those of the whole decode, a few
    # milliseconds from where the position says
    piece = part[2 * 6000:2 * 6300]
    def miss(off):
        return sum((x - y) ** 2 for x, y in zip(piece, got[2 * (off + 6000):2 * (off + 6300)]))
    off = min(range(at - 2000, at + 2000), key=miss)            # (the signal repeats every 4410 frames)
    assert abs(off - at) < 1152
    n = frames - off - 1200                                     # (the end: what the encoder added)
    assert error_db(part[2 * 6000:2 * n], got[2 * (off + 6000):2 * (off + n)]) < -60


@needs_ffmpeg
@pytest.mark.parametrize("rate,channels", [(44100, 2), (48000, 2), (44100, 1), (22050, 2)])
def test_aac(tmp_path, rate, channels):
    frames = rate * 3 // 2 + 77
    src = music(rate, frames, channels)
    wav(tmp_path / "a.wav", rate, 16, channels, src)
    ffmpeg(tmp_path / "a.wav", tmp_path / "a.m4a", "-c:a", "aac", "-b:a", "160k")
    said, r, bits, got = play(tmp_path / "a.m4a")
    assert f"AAC: {rate} Hz, {channels} channels, 16 bits, {frames} frames from 0 of {frames}" in said and ", 0 errors" in said
    assert (r, bits) == (rate, 16)
    # (this decoder computes in 16-bit steps: a little further from ffmpeg's than the MP3 one)
    both = close_to(got, src, reference(tmp_path / "a.m4a"), channels, -50)
    said, _, _, tail = play(tmp_path / "a.m4a", "--from", "700")
    at = start_frame(said)
    assert at == rate * 7 // 10 and len(tail) == 2 * (frames - at)
    # a seek is exact: after the decoder's overlap, the samples of the whole decode to a step
    # (not to the bit: the decoder's noise generator is where its past left it)
    assert error_db(tail[2 * 2048:], got[2 * (at + 2048):]) < -50


@needs_ffmpeg
@pytest.mark.parametrize("rate,bits,channels", [(44100, 16, 2), (48000, 24, 2), (96000, 24, 2), (44100, 16, 1), (192000, 24, 2)])
def test_alac(tmp_path, rate, bits, channels):
    frames = 30000
    src = noise(channels * frames, bits, rate + bits + channels)
    wav(tmp_path / "a.wav", rate, bits, channels, src)
    ffmpeg(tmp_path / "a.wav", tmp_path / "a.m4a", "-c:a", "alac", *(["-sample_fmt", "s32p"] if bits == 24 else []))
    said, r, out_bits, got = play(tmp_path / "a.m4a")
    assert f"ALAC: {rate} Hz, {channels} channels, {bits} bits, {frames} frames from 0 of {frames}" in said
    both = src if channels == 2 else [s for s in src for _ in (0, 1)]
    want = [s << (out_bits - bits) for s in both]
    assert r == rate and out_bits == (16 if bits == 16 else 32) and got == want
    said, _, _, tail = play(tmp_path / "a.m4a", "--from", "150")
    at = start_frame(said)
    assert at == rate * 15 // 100 and tail == want[2 * at:]


@needs_flac
def test_flac_seek(tmp_path):
    rate, frames = 44100, 60000
    src = noise(2 * frames, 16, 11)
    wav(tmp_path / "a.wav", rate, 16, 2, src)
    said, _, _, tail = play(flac(tmp_path / "a.wav"), "--from", "1000")
    assert start_frame(said) == 44100 and tail == src[2 * 44100:]
    said, _, _, tail = play(tmp_path / "a.wav", "--from", "1000")
    assert start_frame(said) == 44100 and tail == src[2 * 44100:]


@needs_lame
def test_curve_on_mp3(tmp_path):
    src = music(44100, 44100)
    wav(tmp_path / "a.wav", 44100, 16, 2, src)
    subprocess.run(["lame", "--quiet", "-b", "192", tmp_path / "a.wav", tmp_path / "a.mp3"], check=True)
    plain = play(tmp_path / "a.mp3")[3]
    said, _, _, got = play(tmp_path / "a.mp3", "--eq", "Bass")
    assert "at work" in said and len(got) == len(plain) and got != plain


# ---- Ogg: Opus and Vorbis, the length and the seek's page found by core A's code ----

def encoders():
    if not shutil.which("ffmpeg"):
        return ""
    return subprocess.run(["ffmpeg", "-hide_banner", "-encoders"], capture_output=True, text=True).stdout


needs_ogg = pytest.mark.skipif("libopus" not in encoders() or "libvorbis" not in encoders(),
                               reason="ffmpeg with libopus and libvorbis is not installed")


@needs_ogg
@pytest.mark.parametrize("kind,rate,channels,args", [
    ("Opus", 48000, 2, ["-c:a", "libopus", "-b:a", "128k"]), ("Opus", 48000, 1, ["-c:a", "libopus", "-b:a", "64k"]),
    ("Opus", 48000, 2, ["-c:a", "libopus", "-b:a", "24k", "-frame_duration", "60"]),
    ("Vorbis", 44100, 2, ["-c:a", "libvorbis", "-q:a", "5"]), ("Vorbis", 48000, 1, ["-c:a", "libvorbis", "-q:a", "3"]),
    ("Vorbis", 22050, 2, ["-c:a", "libvorbis", "-q:a", "4"])])
def test_ogg(tmp_path, kind, rate, channels, args):
    frames = rate * 7 // 2 + 77
    src = music(rate, frames, channels)
    wav(tmp_path / "a.wav", rate, 16, channels, src)
    f = ffmpeg(tmp_path / "a.wav", tmp_path / ("a.opus" if kind == "Opus" else "a.ogg"), *args)
    said, r, bits, got = play(f)
    assert f"{kind}: {rate} Hz, {channels} channels, 16 bits, {frames} frames from 0 of {frames}" in said and ", 0 errors" in said
    assert (r, bits) == (rate, 16)
    low = "24k" in args                         # (little is left of the source at that rate: only
    both = src if channels == 2 else [s for s in src for _ in (0, 1)]       # the other decoder says)
    if not low:
        assert error_db(got, both) < -20
        assert error_db(got[2:], both[:-2]) > -15
    # (Opus: libopus's own decoder; ffmpeg's other one is 20 dB from it on speech-mode frames)
    ref = reference(f, *(["-c:a", "libopus"] if kind == "Opus" else []))
    assert error_db(got, ref if channels == 2 else [s for s in ref for _ in (0, 1)]) < -60
    # a start in the middle: decoded from the end of the page before the target (core A finds
    # it), or from the stream's start when the target is in the first page, and played from the
    # target's own frame; from there the samples of the whole decode (Opus: the page is
    # looked for 80 ms before the target, which its decoder needs to settle)
    for ms in (300, 900, 2500, 3400):
        said, _, _, tail = play(f, "--from", str(ms))
        at, want = start_frame(said), rate * ms // 1000
        assert at == want and len(tail) == 2 * (frames - at), (ms, at)
        assert error_db(tail, got[2 * at:]) < -60, ms


# ---- WavPack ----

needs_wavpack = pytest.mark.skipif(not shutil.which("wavpack"), reason="the wavpack encoder is not installed")


def wv(src, *args):
    dst = src.with_suffix(".wv")
    subprocess.run(["wavpack", "-q", "-y", *args, src, "-o", dst], check=True, capture_output=True)
    return dst


@needs_wavpack
@pytest.mark.parametrize("rate,bits,channels,args", [
    (44100, 16, 2, []), (44100, 16, 2, ["-hh"]), (44100, 16, 1, ["-f"]), (96000, 24, 2, []), (48000, 24, 1, ["-h", "-x2"]),
    (22050, 8, 2, [])])
def test_wavpack(tmp_path, rate, bits, channels, args):
    frames = 50000
    src = noise(channels * frames, bits, rate + bits + channels)
    if bits == 8:                               # (a WAV file's 8 bits are unsigned)
        (tmp_path / "a.wav").write_bytes(b"RIFF" + struct.pack("<I", 36 + len(src)) + b"WAVEfmt " +
                                         struct.pack("<IHHIIHH", 16, 1, channels, rate, rate * channels, channels, 8) +
                                         b"data" + struct.pack("<I", len(src)) + bytes(v + 128 for v in src))
    else:
        wav(tmp_path / "a.wav", rate, bits, channels, src)
    f = wv(tmp_path / "a.wav", *args)
    said, r, out_bits, got = play(f)
    assert f"WavPack: {rate} Hz, {channels} channels, {bits} bits, {frames} frames from 0 of {frames}" in said and ", 0 errors" in said
    both = src if channels == 2 else [s for s in src for _ in (0, 1)]
    want = [s << (out_bits - bits) for s in both]
    assert r == rate and out_bits == (16 if bits <= 16 else 32) and got == want
    said, _, _, tail = play(f, "--from", "300")
    at = start_frame(said)
    assert at == rate * 300 // 1000 and tail == want[2 * at:]


@needs_wavpack
def test_wavpack_float_and_hybrid(tmp_path):
    """Floats come out as 32-bit samples, clipped at full scale; a hybrid file plays its lossy part"""
    rate, frames = 44100, 30000
    r = random.Random(8)
    vals = [r.uniform(-1.2, 1.2) for _ in range(2 * frames)]
    data = struct.pack("<%df" % len(vals), *vals)
    (tmp_path / "f.wav").write_bytes(b"RIFF" + struct.pack("<I", 36 + len(data)) + b"WAVEfmt " +
                                     struct.pack("<IHHIIHH", 16, 3, 2, rate, rate * 8, 8, 32) + b"data" +
                                     struct.pack("<I", len(data)) + data)
    said, _, bits, got = play(wv(tmp_path / "f.wav"))
    assert "WavPack: 44100 Hz, 2 channels, 32 bits" in said and bits == 32
    stored = struct.unpack("<%df" % len(vals), data)            # (as single precision keeps them)
    for g, v in zip(got, stored):
        want = max(-0x7fffffff, min(0x7fffffff, round(v * 2 ** 31)))
        assert abs(g - want) <= 1, (g, v)
    src = music(rate, frames)
    wav(tmp_path / "h.wav", rate, 16, 2, src)
    said, _, _, got = play(wv(tmp_path / "h.wav", "-b256"))
    assert f"{frames} frames from 0 of {frames}" in said and got != src and error_db(got, src) < -30


@needs_wavpack
def test_wavpack_too_heavy(tmp_path):
    """What the second core cannot decode in time is refused with its reason, not played with gaps"""
    wav(tmp_path / "a.wav", 192000, 24, 2, noise(2 * 20000, 24, 2))
    r = subprocess.run([PLAY, wv(tmp_path / "a.wav", "-hh"), tmp_path / "o.wav"], capture_output=True, text=True)
    assert r.returncode == 1 and "refuses" in r.stderr
    said, _, _, _ = play(wv(tmp_path / "a.wav", "-f"))          # the fast mode at that rate is played
    assert "WavPack: 192000 Hz" in said


def test_damaged_files_end(tmp_path):
    """tools/playfuzz.py on short files from every encoder present: a damaged file is refused or
    played with errors; no access outside the decoder's memory, no decoder that does not end"""
    seeds = tmp_path / "seeds"
    seeds.mkdir()
    src = seeds / "a.wav"
    wav(src, 44100, 16, 2, music(44100, 9000))
    aiff(seeds / "a.aiff", 22050, 16, 1, music(22050, 4000, 1))
    if shutil.which("flac"):
        flac(src)
    if shutil.which("lame"):
        subprocess.run(["lame", "--quiet", "-V4", src, seeds / "a.mp3"], check=True, capture_output=True)
    if shutil.which("ffmpeg"):
        ffmpeg(src, seeds / "aac.m4a", "-c:a", "aac", "-b:a", "96k")
        ffmpeg(src, seeds / "alac.m4a", "-c:a", "alac")
        if "libopus" in encoders() and "libvorbis" in encoders():
            ffmpeg(src, seeds / "a.opus", "-ar", "48000", "-c:a", "libopus")
            ffmpeg(src, seeds / "a.ogg", "-c:a", "libvorbis")
    if shutil.which("wavpack"):
        wv(src)
    r = subprocess.run([sys.executable, ROOT / "tools/playfuzz.py", seeds, "400", "3", "--from"], capture_output=True, text=True)
    assert r.returncode == 0, r.stdout[-3000:] + r.stderr[-1000:]
    assert "400 files, 0 failures" in r.stdout
