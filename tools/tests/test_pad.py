# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors
"""The pages made for the player's keys (ui/pad.c, home.c, music.c) in the simulator, on a small
library of tagged files: Home and what A and B do on its tiles, the artists and their letters,
an artist's albums beside their songs, Start to what plays from everywhere, Select as each
page's one direct action, the way back from the play screen, and the memory after many visits."""
import shutil
import struct
import subprocess
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[2]
SIM = ROOT / "build/host/ap30-sim"
TOOL = ROOT / "build/host/ap30-lib"
pytestmark = [pytest.mark.skipif(not SIM.is_file(), reason="host build not present (cmake --preset host)"),
              pytest.mark.skipif(not shutil.which("flac"), reason="the flac encoder is not installed")]

# artist, album, year, titles in track order
LIBRARY = [("Abba", "One", 1971, ["Ring", "Waterloo"]),
           ("Bach", "Cantatas", 1950, ["Wachet auf", "Jesu", "Ich habe genug"]),
           ("Bach", "Suites", 1960, ["Air", "Badinerie"]),
           ("Zappa", "Hot", 1969, ["Peaches"])]


@pytest.fixture(scope="module")
def image(tmp_path_factory):
    d = tmp_path_factory.mktemp("padlib")
    music = d / "music"
    music.mkdir()
    data = bytes(8000 * 4)
    wav = d / "s.wav"
    wav.write_bytes(b"RIFF" + struct.pack("<I", 36 + len(data)) + b"WAVEfmt " +
                    struct.pack("<IHHIIHH", 16, 1, 2, 44100, 176400, 4, 16) + b"data" + struct.pack("<I", len(data)) + data)
    n = 0
    for artist, album, year, titles in LIBRARY:
        for k, title in enumerate(titles, 1):
            n += 1
            subprocess.run(["flac", "-s", "-f", f"--tag=ARTIST={artist}", f"--tag=ALBUM={album}", f"--tag=DATE={year}",
                            f"--tag=TITLE={title}", f"--tag=TRACKNUMBER={k}", wav, "-o", music / f"f{n:02}.flac"],
                           check=True, capture_output=True)
    img = d / "int.img"
    subprocess.run([TOOL, "mkdisk", img, "64", music], check=True, capture_output=True)
    subprocess.run([TOOL, "build", img], check=True, capture_output=True)
    return img


def sim(tmp_path, image, script):
    shutil.copy(image, tmp_path / "int.img")
    (tmp_path / "s.txt").write_text(script)
    r = subprocess.run([SIM, "--no-bezel", "--int", "int.img", "--rw", "s.txt"], cwd=tmp_path, check=True, capture_output=True, text=True)
    return [b.splitlines() for b in r.stdout.split("\n\n")]


def pad(block):
    """A `pad` line as (page, top bar, keys, what the page shows)"""
    line = next(x for x in block if x.startswith("pad "))
    head, top, keys, rest = [p.strip() for p in line.split(" | ", 3)]
    return head.split()[1], top, keys, rest


def test_home(tmp_path, image):
    out = sim(tmp_path, image, "pad\nkey DOWN\npad\nkey RIGHT\npad\nkey RIGHT\nkey RIGHT\npad\nkey LEFT\nkey UP\npad\nkey DOWN\npad\n"
              "key START\npad\n")
    page, top, keys, shows = pad(out[0])
    assert page == "home" and "nothing" in top and shows == "mark on Music; Music: 8 songs, A=Artists B=Favourites"
    assert keys == "keys: A=Artists B=Favourites SELECT=(shuffle)"   # what A and B do on the Music tile
    assert "mark on Bluetooth" in pad(out[1])[3] and pad(out[1])[2] == "keys: A=Open B=Switch on SELECT=-"
    assert "mark on Equaliser" in pad(out[2])[3] and "B=-" in pad(out[2])[2]
    assert "mark on Settings" in pad(out[3])[3]                 # right at the last tile: it stays
    assert "mark on Music" in pad(out[4])[3]
    assert "mark on Equaliser" in pad(out[5])[3]                  # down again: the small tile it was on
    assert "message: Nothing is playing" in out[6][0]           # Start with nothing playing says so


def test_artists_and_letters(tmp_path, image):
    out = sim(tmp_path, image, "key A\npad\nkey RIGHT\npad\nkey RIGHT\npad\nkey RIGHT\npad\nkey LEFT\npad\nkey LEFT\npad\nkey LEFT\npad\n"
              "key DOWN\nkey DOWN\nkey DOWN\npad\nkey UP\npad\nkey B\npad\nkey A\nkey DOWN 1000\npad\n")
    page, _, keys, shows = pad(out[0])
    assert page == "artists" and keys == "keys: A=Open B=Back SELECT=(shuffle)"
    assert shows == "letter A (none before, B after); 1 of 3; [Abba] Bach / Zappa /"
    assert pad(out[1])[3].startswith("letter B (A before, Z after); 2 of 3;") and "[Bach]" in pad(out[1])[3]
    assert pad(out[2])[3].startswith("letter Z (B before, none after); 3 of 3;") and "[Zappa]" in pad(out[2])[3]
    assert pad(out[3])[3].startswith("letter Z (B before, none after); 3 of 3;")       # no letter after the last
    assert pad(out[4])[3].startswith("letter B (A before, Z after); 2 of 3;")
    assert pad(out[5])[3].startswith("letter A (none before, B after); 1 of 3;")
    assert pad(out[6])[3].startswith("letter A (none before, B after); 1 of 3;")
    assert pad(out[7])[3].startswith("letter A (none before, B after); 1 of 3;")       # down from the last: round to the first
    assert pad(out[8])[3].startswith("letter Z (B before, none after); 3 of 3;")       # up from the first: the last
    assert pad(out[9])[0] == "home"
    assert pad(out[10])[3].startswith("letter Z (B before, none after); 3 of 3;")      # held: it stops at the last, not round


def test_albums_beside_songs(tmp_path, image):
    to_bach = "key A\nkey DOWN\nkey A\n"
    out = sim(tmp_path, image, to_bach + "pad\nkey RIGHT\nkey RIGHT\nkey RIGHT\npad\nkey LEFT\npad\nkey DOWN\npad\nkey DOWN\nkey RIGHT\npad\n"
              "key A\nwait 600\ntext\nkey B\nwait 200\npad\nkey SELECT\nwait 600\ntext\nkey B\nkey UP\npad\nkey B\nkey B\npad\n")
    page, _, keys, shows = pad(out[0])
    assert page == "albums" and keys == "keys: A=(play) B=Back SELECT=Whole album"
    assert shows == "Bach; album 1 of 2; song 1 of 3; albums: [Cantatas] Suites / ; songs: [1 Wachet auf] 2 Jesu / 3 Ich habe genug /"
    assert "song 1 of 3" in pad(out[1])[3] and "[1 Wachet auf]" in pad(out[1])[3]   # right after the last song: the first
    assert "song 3 of 3" in pad(out[2])[3]                      # left before the first: the last
    assert "album 2 of 2; song 1 of 2" in pad(out[3])[3] and "[Suites]" in pad(out[3])[3] and "[1 Air]" in pad(out[3])[3]
    assert "album 1 of 2; song 2 of 3" in pad(out[4])[3]        # down from the last album: the first
    assert "| Jesu" in out[5] and "| 2/3" in out[5]              # A: that song, the album as the queue
    assert pad(out[6])[0] == "albums" and "song 2 of 3" in pad(out[6])[3]       # B on the play screen: back here, as it was
    assert pad(out[6])[1].startswith("top: > Jesu")             # ... and the top bar says what plays
    assert "| Wachet auf" in out[7] and "| 1/3" in out[7]        # Select: the whole album from its first song
    assert "album 2 of 2; song 1 of 2" in pad(out[8])[3]
    assert pad(out[9])[0] == "home"


def test_start_goes_to_what_plays(tmp_path, image):
    play = "key A\nkey A\nkey A\nwait 600\nkey B\n"             # Abba's first song plays; back on its albums page
    out = sim(tmp_path, image, play + "key START\nwait 300\ntext\nkey START\nwait 300\ntext\nkey B\npad\n"     # from a page, and not again there
              "key B\nkey B\nkey START\nwait 300\ntext\nkey B\npad\n"                                           # from Home
              "key DOWN\nkey A\nkey START\nwait 300\ntext\nkey B\nwait 200\ntext\nkey B\npad\n")               # from a list: back to the list
    assert "| Now playing" in out[0] and "| Ring" in out[0]
    assert "| Now playing" in out[1]                            # Start on the play screen does nothing
    assert pad(out[2])[0] == "albums"
    assert "| Now playing" in out[3]
    assert pad(out[4])[0] == "home"
    assert "| Now playing" in out[5]
    assert "| Bluetooth" in out[6] and "| Now playing" not in out[6]
    assert pad(out[7])[0] == "home"


def test_select_shuffles(tmp_path, image):
    out = sim(tmp_path, image, "key SELECT\nwait 600\ntext\nkey B\npad\nkey A\nkey DOWN\nkey SELECT\nwait 600\ntext\n")
    assert "| Now playing" in out[0] and any(x.endswith("/8") for x in out[0])  # Home: every song in the queue
    assert pad(out[1])[0] == "home" and pad(out[1])[1].startswith("top: > ")
    assert "| Now playing" in out[2] and any(x.endswith("/5") for x in out[2]) and "| Bach" in out[2]  # an artist's songs


def test_shuffle_starts_anywhere(tmp_path, image):
    # shuffled, the song started at plays first: it is drawn too, not always the artist's first song
    again = "key B\nwait 137\nkey SELECT\nwait 300\ntext\n"
    out = sim(tmp_path, image, "key A\nkey DOWN\nkey SELECT\nwait 300\ntext\n" + again * 5)
    starts = {next(x for x in block if x.endswith("/5")) for block in out[:6]}
    assert len(starts) >= 3


def test_loader_mode_is_in_settings(tmp_path, image):
    # the last line of Settings: A asks the platform for the loader's USB mode
    r = sim(tmp_path, image, "key DOWN\nkey RIGHT\nkey RIGHT\nkey A\nkey UP\npad\nkey A\n")
    assert "[Loader mode=USB]" in pad(r[0])[3] and "Equaliser" not in pad(r[0])[3]
    assert "USB disk=Music, games / Diagnostics=Usage, battery / Version=" in pad(r[0])[3]
    assert any("loader asked" in line for block in r for line in block)


def test_settings_page(tmp_path, image):
    settings = "key DOWN\nkey RIGHT\nkey RIGHT\nkey A\n"
    out = sim(tmp_path, image, settings + "pad\nkey RIGHT\npad\nkey LEFT\nkey LEFT\npad\nkey RIGHT\nkey RIGHT\nkey SELECT\npad\n"
              "key DOWN\nkey A\nkey DOWN\nkey LEFT\npad\nkey UP\nkey UP\nkey UP\npad\nkey B\npad\nkey UP\nkey LEFT\nkey A\npad\n")
    page, _, keys, shows = pad(out[0])
    assert page == "settings" and keys == "keys: A=- B=Back SELECT=As it was"
    assert shows.startswith("[Play order=In order] Screen off after=30 s / Keys when locked=Asleep / Game picture=Fit /")
    assert "Browse music by" not in shows                       # the music is shown by artist only
    assert "[Play order=Shuffle]" in pad(out[1])[3]
    assert "[Play order=Repeat one]" in pad(out[2])[3]          # left from the first: round to the last
    assert "[Play order=In order]" in pad(out[3])[3]            # Select: as it was when the page was opened
    assert "Screen off after=1 min / " in pad(out[4])[3]        # A changes too; the times in the order of their length
    assert "[Keys when locked=Skip, pause]" in pad(out[4])[3]
    assert "[Loader mode=" in pad(out[5])[3] and pad(out[5])[2] == "keys: A=Restart B=Back SELECT=-"  # up from the first: the last
    assert pad(out[6])[0] == "home" and "A=Artists" in pad(out[6])[3]
    assert pad(out[7])[0] == "artists"                          # Music opens the artists


def test_diagnostics(tmp_path, image):
    # a page of the player (no application of its own: leaving it is not a restart); Left / Right step the views, B goes back,
    # on the hardware view (B is one of the keys tested) only when held
    diag = "key DOWN\nkey RIGHT\nkey RIGHT\nkey A\nkey UP\nkey UP\nkey UP\nkey A\nwait 300\n"
    out = sim(tmp_path, image, "stats demo\n" + diag + "pad\nkey RIGHT\nwait 300\npad\nkey RIGHT\nwait 300\npad\nkey RIGHT\nwait 300\npad\n"
              "key B\nwait 300\npad\nkey B 1500\nwait 300\npad\nkey A\nwait 300\npad\nkey LEFT\nwait 300\nkey B\nwait 300\npad\n")
    page, _, keys, shows = pad(out[0])
    assert page == "diagnostics" and keys == "keys: A=- B=Back SELECT=-"
    assert shows == "view Time; first row: 114 h 32 min"
    assert pad(out[1])[3] == "view Counts; first row: 57"
    assert pad(out[2])[3].startswith("view Battery; first row: 3850 mV, 64 %, on battery")
    assert pad(out[3])[3] == "view Hardware; first row: -  (ADC 1023)" and pad(out[3])[2] == "keys: A=- B=Hold: back SELECT=-"
    assert pad(out[4])[0] == "diagnostics"                      # B pressed: still there
    assert pad(out[5])[0] == "settings" and "[Diagnostics=Usage, battery]" in pad(out[5])[3]    # held: back, on its line
    assert pad(out[6])[3].startswith("view Hardware")           # opened again: the view it was left on
    assert pad(out[7])[0] == "settings"                         # Left: the battery, where B pressed goes back


def test_held_keys_act_once(tmp_path, image):
    # A, B, Select and Start act when they go down, once: held, nothing reaches the screen that comes next
    out = sim(tmp_path, image, "key SELECT 1500\nwait 300\ntext\nkey B 1500\npad\nkey B\nwait 300\ntext\nkey B\n"
              "key A 1500\npad\nkey B\nkey START 1500\nwait 300\ntext\n")
    assert "| Now playing" in out[0] and "| Shuffle" in out[0]  # Select held on Home: shuffled, and nothing more
    assert pad(out[1])[0] == "home"                             # B held on the play screen: back once, Favourites not opened
    assert "| Favourites" in out[2] and "| Nothing here" in out[2]     # ... and the song was not made a favourite
    assert pad(out[3])[0] == "artists" and "1 of 3" in pad(out[3])[3]  # A held: the artists, no artist opened
    assert "| Shuffle" in out[4]                                # Start held: the play screen, its order not stepped


def test_next_goes_round_the_album(tmp_path, image):
    # on the play screen: after the album's last song its first, before its first its last
    out = sim(tmp_path, image, "key A\nkey DOWN\nkey A\nkey LEFT\nkey A\nwait 300\ntext\nkey RIGHT\nwait 300\ntext\n"
              "key LEFT\nwait 300\ntext\nkey RIGHT 1500\nwait 300\ntext\n")
    assert "| Ich habe genug" in out[0] and "| 3/3" in out[0]
    assert "| Wachet auf" in out[1] and "| 1/3" in out[1]
    assert "| Ich habe genug" in out[2] and "| 3/3" in out[2]
    assert "| Wachet auf" in out[3] and "| 1/3" in out[3]       # held: one song, not round and round


def test_keys_when_locked(tmp_path, image):
    play = "key A\nkey DOWN\nkey A\nkey A\nwait 300\n"            # Bach's Cantatas from its first song
    locked = "push\nkey RIGHT\nkey RIGHT\nkey A\nwait 100\npush\nwait 300\ntext\n"
    settings = "key DOWN\nkey RIGHT\nkey RIGHT\nkey A\nkey DOWN\nkey DOWN\nkey RIGHT\npad\nkey B\nkey B\n"
    out = sim(tmp_path, image, play + locked + "key B\nkey B\nkey B\n" + settings + "key START\nwait 300\ntext\n" + locked)
    assert "| Wachet auf" in out[0] and "| A: pause    SELECT: favourite" in out[0]     # asleep: the keys did nothing
    assert "[Keys when locked=Skip, pause]" in pad(out[1])[3]
    assert "| Wachet auf" in out[2]
    assert "| Ich habe genug" in out[3] and "| 3/3" in out[3] and any(x.startswith("| Paused") for x in out[3])  # next twice, paused, dark meanwhile


def test_memory_given_back(tmp_path, image):
    trip = "key A\nkey DOWN\nkey A\nkey DOWN\nkey RIGHT\nkey B\nkey B\n"
    out = sim(tmp_path, image, trip * 2 + "wait 2000\nmem\n" + trip * 20 + "wait 2000\nmem\n")       # (the first visits fill LVGL's small caches)
    assert out[0] == out[1] and out[0][0].startswith("mem free")


def test_start_steps_the_order_on_the_play_screen(tmp_path, image):
    # there Start is free (it brings one there from everywhere else): the order played, as its picture says
    out = sim(tmp_path, image, "key A\nkey A\nkey A\nwait 600\nkey START\nwait 200\ntext\nkey START\nwait 200\ntext\n"
              "key START\nkey START\nwait 200\ntext\nkey B\nkey B\nkey B\nkey DOWN\nkey RIGHT\nkey RIGHT\nkey A\npad\n")
    assert "| Shuffle" in out[0] and "| Now playing" in out[0]
    assert "| Repeat" in out[1]
    assert "| In order" in out[2]                # four presses: round again
    assert "Play order=In order" in out[3][0]   # Settings shows the same setting


def test_most_played_waits_for_a_pause(tmp_path, image):
    # nothing is written while music plays (a write starved the audio at 192 kHz): 80 s of a song, past the
    # old minute's write, and the most played is still empty while it plays
    play = "key A\nkey DOWN\nkey A\nkey A\n" + "wait 20000\nwheel 1\n" * 4
    out = sim(tmp_path, image, play + "key B\nkey B\nkey B\nkey B\nwait 300\nkey SELECT\nwait 300\ntext\n")
    assert "| Most played" in out[0] and "| Wachet auf" not in out[0]


def test_most_played_counts_whole_plays(tmp_path, image):
    # a song heard to its end is one play (its 180 s over its 3:00), whatever its length; it waited in the queue while
    # the next one played, and both are in the list, from RAM, after the pause
    play = "key A\nkey DOWN\nkey A\nkey A\n" + "wait 20000\nwheel 1\n" * 10 + "key A\nwait 300\n"
    out = sim(tmp_path, image, play + "key B\nkey B\nkey B\nkey B\nwait 300\nkey SELECT\nwait 300\ntext\n")
    top = out[0]
    assert "| Most played" in top
    assert top.index("| Wachet auf") < top.index("| 1 play") < top.index("| Jesu") < top.index("| 0.1 plays")


def test_most_played(tmp_path, image):
    # the time each song plays is kept (svc/plays.c): Select on the favourites shows the most played, longest first, and back
    play = "key A\nkey DOWN\nkey A\nkey A\n" + "wait 20000\nwheel 1\n" * 5 + "key RIGHT\n" + "wait 20000\nwheel 1\n" * 2 + "key A\nwait 300\n"
    out = sim(tmp_path, image, play + "key B\nkey B\nkey B\nkey B\nwait 300\ntext\nkey SELECT\nwait 300\ntext\nkey SELECT\nwait 300\ntext\n")
    assert "| Favourites" in out[0] and "| Nothing here" in out[0]
    top = out[1]
    assert "| Most played" in top and "| 1/2" in top
    # the plays: the seconds heard over the song's length (3:00): 100 s, then 40 s
    assert top.index("| Wachet auf") < top.index("| 0.6 plays") < top.index("| Jesu") < top.index("| 0.2 plays")
    assert "| Favourites" in out[2]                             # Select again: the favourites
    # kept in /AP30/PLAYS.BIN: there after a restart, and B, A play the list from the song chosen
    (tmp_path / "s.txt").write_text("key B\nkey SELECT\nwait 300\ntext\nkey DOWN\nkey A\nwait 300\ntext\n")
    r = subprocess.run([SIM, "--no-bezel", "--int", "int.img", "--rw", "s.txt"], cwd=tmp_path, check=True, capture_output=True, text=True)
    out = [b.splitlines() for b in r.stdout.split("\n\n")]
    assert "| Wachet auf" in out[0] and "| 0.2 plays" in out[0]
    assert "| Now playing" in out[1] and "| Jesu" in out[1] and "| 2/2" in out[1]
