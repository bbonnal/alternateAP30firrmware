# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors
"""The screen's time-out in the simulator: dark after the time set, back on a key that does
nothing else, the wheel's push for off and on, the wheel's turn not waking it."""
import subprocess
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[2]
SIM = ROOT / "build/host/ap30-sim"
pytestmark = pytest.mark.skipif(not SIM.is_file(), reason="host build not present (cmake --preset host)")

SCRIPT = """
key DOWN
key RIGHT
key RIGHT
key A
key DOWN
key DOWN
key A
key A
key A
key A
shot set.ppm
wait 14000
shot before.ppm
wait 1500
shot dark.ppm
key UP
shot woken.ppm
key UP
shot moved.ppm
push
shot pushed.ppm
key UP
key A
wait 200
shot locked.ppm
wheel 3
shot wheel.ppm
push
shot back.ppm
wait 14000
wheel 1
wait 14000
shot kept.ppm
"""


def dark(ppm):
    return not any(ppm[-296 * 240 * 3:])


def test_screen_timeout(tmp_path):
    (tmp_path / "s.txt").write_text(SCRIPT)
    subprocess.run([SIM, "--no-bezel", "s.txt"], cwd=tmp_path, check=True, capture_output=True)
    s = {p.stem: p.read_bytes() for p in tmp_path.glob("*.ppm")}
    assert not dark(s["set"])
    assert s["before"] == s["set"]              # 14 s of the 15: still lit
    assert dark(s["dark"])
    assert s["woken"] == s["set"]               # the key that woke it moved nothing
    assert s["moved"] != s["woken"] and not dark(s["moved"])
    assert dark(s["pushed"])
    assert dark(s["locked"])                    # locked by the wheel: no key brings the light back
    assert dark(s["wheel"])                     # the volume changes in the dark
    assert not dark(s["back"]) and s["back"] != s["moved"]      # ... and its message shows after
    assert not dark(s["kept"])                  # the wheel turned: the time started again
