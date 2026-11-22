# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors
"""The tag reader and the MP4 reader (open and packet feed) against damaged files, under the
sanitizers. The material is test_art's made-up FLAC, MP3 and M4A files; tools/tagfuzz.py does
the same with real music files (private, not in the repository)."""
import subprocess
from pathlib import Path

import pytest

pytest.importorskip("numpy")
pytest.importorskip("PIL.Image")
from test_art import mutants  # noqa: E402

ROOT = Path(__file__).resolve().parents[2]
FUZZ = ROOT / "build/host/ap30-tagfuzz"


@pytest.mark.skipif(not FUZZ.is_file(), reason="host build not present")
def test_damaged_files_never_crash(tmp_path):
    files = []
    for k, m in enumerate(mutants(5, 600)):
        p = tmp_path / f"m{k}"
        p.write_bytes(m)
        files.append(p)
    r = subprocess.run([FUZZ, *files], capture_output=True, text=True)
    assert r.returncode == 0, r.stderr[-3000:]
    assert "600 files" in r.stdout
