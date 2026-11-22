# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors
"""The emulator on the PC with our own classic Game Boy test program (tools/mkgbtest.py): the
core's line drawing and ours (emu/gbline.h) must give the same pictures, frame after frame."""
import re
import subprocess
import sys
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[2]
GB = ROOT / "build/host/ap30-gb"
sys.path.insert(0, str(ROOT / "tools"))


def run(rom, frames, *opts):
    out = subprocess.run([GB, rom, str(frames), *opts], capture_output=True, text=True, check=True).stdout
    return out, re.search(r"pictures' hash ([0-9a-f]{8})", out).group(1)


@pytest.mark.skipif(not GB.exists(), reason="host build missing")
def test_classic_game_boy_lines(tmp_path):
    import mkgbtest
    rom = tmp_path / "ap30test.gb"
    rom.write_bytes(mkgbtest.build())
    out, ours = run(rom, 600)
    assert "title 'AP30TEST', Game Boy," in out          # the classic path, not Color
    _, core = run(rom, 600, "--core-lines")
    assert ours == core
    _, single = run(rom, 600, "--classic")               # the core's one-opcode dispatch
    assert single == ours
    assert ours == "c749f831"                            # the pictures themselves, as first checked by eye
    _, shorter = run(rom, 300)
    assert shorter != ours                               # (the picture moves)


@pytest.mark.skipif(not GB.exists(), reason="host build missing")
def test_sound(tmp_path):
    """The sound chip (minigb_apu behind emu/gbe.c) with the sound variant of our test program:
    the same samples whichever way the processor and the lines are run, and a WAV file of the
    right length that is not silence."""
    import mkgbtest
    import wave
    rom = tmp_path / "ap30snd.gb"
    rom.write_bytes(mkgbtest.build(sound=True))
    wav = tmp_path / "s.wav"
    out, pic = run(rom, 600, "--wav", wav)
    assert "title 'AP30SND', Game Boy," in out
    assert pic == "c749f831"                             # the sound code leaves the pictures alone
    m = re.search(r"sound's hash ([0-9a-f]{8}), peak (\d+), (\d+) samples not zero of (\d+)", out)
    assert m.group(1) == "496e005a"                      # as first written; checked by its spectrum, not by ear
    assert 8000 < int(m.group(2)) < 32767                # loud, and not clipped
    assert int(m.group(3)) > int(m.group(4)) // 2
    for opt in ("--classic", "--core-lines"):
        assert re.search(r"sound's hash ([0-9a-f]{8})", run(rom, 600, "--sound", opt)[0]).group(1) == m.group(1)
    with wave.open(str(wav)) as w:
        assert (w.getframerate(), w.getnchannels(), w.getsampwidth(), w.getnframes()) == (44100, 2, 2, 600 * 738)
        pcm = w.readframes(w.getnframes())
    left = [int.from_bytes(pcm[i:i + 2], "little", signed=True) for i in range(0, len(pcm), 4)]
    assert abs(sum(left) / len(left)) < 200              # no steady level left in it
    (tmp_path / "plain.gb").write_bytes(mkgbtest.build())
    plain = run(tmp_path / "plain.gb", 300, "--sound")[0]
    assert re.search(r"peak (\d+)", plain).group(1) == "0"   # the program without sound code is silent


@pytest.mark.skipif(not GB.exists(), reason="host build missing")
def test_state(tmp_path):
    """The whole machine written to a file in the middle of a run and read back by a new run:
    from there on the same pictures and the same samples as the run that was never stopped. A
    state of another game is refused, and so is one cut short."""
    import mkgbtest
    rom = tmp_path / "ap30snd.gb"
    rom.write_bytes(mkgbtest.build(sound=True))
    st, a_wav, b_wav = tmp_path / "s.state", tmp_path / "a.wav", tmp_path / "b.wav"
    run(rom, 600, "--wav", a_wav, "--save-state", "299", st, "--shot", "599", tmp_path / "a.ppm",
        "--shot", "299", tmp_path / "mid.ppm")
    out, _ = run(rom, 300, "--load-state", st, "--wav", b_wav, "--shot", "299", tmp_path / "b.ppm")
    assert "state loaded: 0" in out
    assert (tmp_path / "a.ppm").read_bytes() == (tmp_path / "b.ppm").read_bytes()
    assert (tmp_path / "a.ppm").read_bytes() != (tmp_path / "mid.ppm").read_bytes()
    a, b = a_wav.read_bytes()[44:], b_wav.read_bytes()[44:]
    assert len(b) == 300 * 738 * 4 and a[len(b):] == b and a[:len(b)] != b

    other = tmp_path / "plain.gb"
    other.write_bytes(mkgbtest.build())
    r = subprocess.run([GB, other, "10", "--load-state", st], capture_output=True, text=True)
    assert r.returncode == 1 and "state loaded: -1" in r.stdout
    cut = tmp_path / "cut.state"
    cut.write_bytes(st.read_bytes()[:-100])
    r = subprocess.run([GB, rom, "10", "--load-state", cut], capture_output=True, text=True)
    assert r.returncode == 1 and "state loaded: -2" in r.stdout
    bent = bytearray(st.read_bytes())
    bent[len(bent) // 2] ^= 1
    cut.write_bytes(bent)
    r = subprocess.run([GB, rom, "10", "--load-state", cut], capture_output=True, text=True)
    assert r.returncode == 1 and "state loaded: -2" in r.stdout
