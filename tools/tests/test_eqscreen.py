# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors
"""The equaliser's screen in the simulator: the presets in turn, the user's own curve band by
band, what the sound path is given, the settings kept, LVGL's memory given back."""
import re
import subprocess
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[2]
SIM = ROOT / "build/host/ap30-sim"
TOOL = ROOT / "build/host/ap30-lib"
pytestmark = pytest.mark.skipif(not SIM.is_file(), reason="host build not present (cmake --preset host)")

TILE = "key DOWN\nkey RIGHT\n"              # Home: down to the small tiles, right once: the equaliser's
OPEN = TILE + "key A\nwait 100\n"
NAMES = ["Off", "Bass", "More bass", "Treble", "Bass and treble", "Voice", "Soft", "Car", "My own"]


def sim(tmp_path, script, *args):
    (tmp_path / "s.txt").write_text(script)
    r = subprocess.run([SIM, "--no-bezel", *args, "s.txt"], cwd=tmp_path, check=True, capture_output=True, text=True)
    return [b.splitlines() for b in r.stdout.split("\n\n")]


def labels(block):
    return [line[2:] for line in block if line.startswith("| ")]


def given(block):
    m = re.match(r"eq given (\d+) times, (\d+) bands:(.*)", block[0])
    return int(m[1]), [tuple(int(x) for x in b.split("/")) for b in m[3].split()]


def test_presets_in_turn(tmp_path):
    out = sim(tmp_path, TILE + "text\neq\nkey A\nwait 100\ntext\n" + "key RIGHT\ntext\neq\n" * 9 + "key LEFT\ntext\n")
    assert any("mark on Equaliser" in x for x in labels(out[0]))
    assert given(out[1]) == (1, [])                             # at the start: the settings' curve, none
    assert labels(out[2]) == ["Equaliser", "<  Off  >", "Nothing is changed", "Left/Right curve   B back"]
    for i in range(1, 10):
        name = NAMES[i % 9]
        text, (times, bands) = labels(out[1 + 2 * i]), given(out[2 + 2 * i])
        assert text[1] == f"<  {name}  >" and times == 1 + i
        if name == "Off":
            assert bands == [] and text[2] == "Nothing is changed"
        elif name == "My own":
            assert [g for _, g in bands] == [0] * 10 and text[2] == "Flat" and "A bands" in text[3]
        else:
            assert bands and any(g for _, g in bands)
            boost = any(g > 0 for _, g in bands)
            assert text[2].startswith("Level -") == boost and (boost or text[2] == "Level unchanged")
    assert given(out[6])[1] == [(100, 80), (300, -15)]          # "More bass" as its table says
    assert labels(out[5])[2] == "Level -8.1 dB, to make room"
    assert labels(out[21])[1] == "<  My own  >"                 # left from Off: round to the end


def test_own_curve(tmp_path):
    edit = OPEN + "key LEFT\nkey A\n"
    out = sim(tmp_path, edit + "text\n" + "key UP\n" * 14 + "text\neq\nkey RIGHT\n" + "key DOWN\n" * 14 +
              "text\neq\nkey LEFT\nkey LEFT\ntext\nkey RIGHT\nkey B\ntext\nkey LEFT\ntext\nkey RIGHT\ntext\neq\nkey B\ntext\n")
    assert labels(out[0])[2:] == ["31 Hz   0 dB", "Left/Right band   Up/Down gain   B done"]
    assert labels(out[1])[2] == "31 Hz   +12 dB"                # 14 presses: it stops at 12
    assert given(out[2])[1][0] == (31, 120)
    assert labels(out[3])[2] == "62 Hz   -12 dB"
    times, bands = given(out[4])
    assert bands == [(31, 120), (62, -120)] + [(hz, 0) for hz in (125, 250, 500, 1000, 2000, 4000, 8000, 16000)]
    assert times == 2 + 12 + 12                                 # the start, the preset, each real change
    assert labels(out[5])[2] == "16000 Hz   0 dB"               # left from the first band: the last one
    assert "A bands" in labels(out[6])[3]                       # B closed the bands, not the screen
    assert labels(out[7])[1] == "<  Car  >"                     # and Left is a preset again
    assert labels(out[8])[1] == "<  My own  >" and given(out[9])[1] == bands   # the curve was kept meanwhile
    assert any("mark on Equaliser" in x for x in labels(out[10]))   # back on Home


def test_kept_and_memory(tmp_path):
    music = tmp_path / "music"
    music.mkdir()
    (music / "a.wav").write_bytes(b"RIFF")
    subprocess.run([TOOL, "mkdisk", "int.img", "64", music], cwd=tmp_path, check=True, capture_output=True)
    sim(tmp_path, OPEN + "key LEFT\nkey A\nkey UP\nkey UP\nkey UP\nkey B\nkey B\nwait 2000\n", "--int", "int.img", "--rw")
    out = sim(tmp_path, "eq\n" + OPEN + "text\nkey LEFT\nkey LEFT\nkey B\nwait 2000\n", "--int", "int.img", "--rw")
    assert given(out[0]) == (1, [(31, 30)] + [(hz, 0) for hz in (62, 125, 250, 500, 1000, 2000, 4000, 8000, 16000)])
    assert labels(out[1])[1] == "<  My own  >"
    out = sim(tmp_path, "eq\n" + OPEN + "text\n", "--int", "int.img", "--rw")
    assert given(out[0])[1] == [(3500, -25), (9000, -30)]       # two left of "My own": "Soft"
    assert labels(out[1])[1] == "<  Soft  >"

    # shown and left twenty times, with the play screen visited between: nothing is lost
    out = sim(tmp_path, TILE + "mem\n" + "key A\nwait 100\nkey RIGHT\nkey B\n" * 20 + "mem\nkey A\nwait 100\nmem\n")
    free = [int(re.search(r"free (\d+)", b[0])[1]) for b in out[:3]]
    assert abs(free[1] - free[0]) <= 64 and free[0] - free[2] < 4000


def chain(block):
    m = re.match(r"eq chain: seq (\d+), (\d+) filters, state (\d+)", block[1])
    return int(m[1]), int(m[2]), int(m[3])


def test_track_rate(tmp_path):
    """The curve becomes a chain for the rate of the track that plays; one that costs too much
    at that rate is left out, and the screen says so by itself when the track changes."""
    own = OPEN + "key LEFT\nkey A\n" + "key UP\nkey RIGHT\n" * 6 + "key B\n"    # six of the ten bands at 1 dB
    out = sim(tmp_path, own + "eq\ntext\neq rate 44100\neq\ntext\neq rate 96000\neq\ntext\neq rate 192000\neq\n"
              "key RIGHT\nkey RIGHT\ntext\neq\neq rate 96000\neq\ntext\neq rate 0\neq\ntext\n")
    assert chain(out[0]) == (0, 0, 0)                           # no track: nothing written, nothing said
    assert labels(out[1])[2] == "Level -1.5 dB, to make room"       # the bands overlap
    seq1, n, state = chain(out[2])
    assert (n, state) == (6, 1) and seq1 and seq1 % 2 == 0
    assert labels(out[3])[2] == "Level -1.5 dB, to make room"
    seq2, n, state = chain(out[4])
    assert (n, state) == (0, 2) and seq2 > seq1                 # six filters at 96 kHz (five fit): none
    assert labels(out[5])[2] == "Not used at this track's rate"
    assert chain(out[6])[1:] == (0, 2)
    assert labels(out[7])[1:3] == ["<  Bass  >", "Not used at this track's rate"]   # at 192 kHz nothing is
    assert chain(out[8])[1:] == (0, 2)
    seq3, n, state = chain(out[9])
    assert (n, state) == (2, 1) and seq3 > seq2 and seq3 % 2 == 0   # two filters at 96 kHz
    assert labels(out[10])[2].startswith("Level -")
    assert chain(out[11])[2] == 0 and labels(out[12])[2].startswith("Level -")     # stopped: as chosen
