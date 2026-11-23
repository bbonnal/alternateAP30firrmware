# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors
"""The Bluetooth list in the simulator, against the simulator's made-up module: on, a search,
a connection, the remote device's keys, a lost link, a device that connects by itself, a module
that stops answering, the device remembered in its file."""
import subprocess
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[2]
SIM = ROOT / "build/host/ap30-sim"
TOOL = ROOT / "build/host/ap30-lib"
pytestmark = pytest.mark.skipif(not SIM.is_file(), reason="host build not present (cmake --preset host)")

OPEN = "key DOWN\nkey A\n"                    # Home: the mark down to the Bluetooth tile, A opens its list
ON = OPEN + "key A\nwait 2000\n"
SEARCH = ON + "key DOWN\nkey A\nwait 6500\n"    # the three devices have answered


def sim(tmp_path, script, *args):
    """Runs the script; returns what it printed, cut at the empty line after each `text`."""
    (tmp_path / "s.txt").write_text(script)
    r = subprocess.run([SIM, "--no-bezel", *args, "s.txt"], cwd=tmp_path, check=True, capture_output=True, text=True)
    return [b.splitlines() for b in r.stdout.split("\n\n")]


def rows(block):
    """The list's rows of a `text` block (without the two bars' texts)."""
    t = [line[2:] for line in block if line.startswith("| ")]
    return t[3:-2] if t[-2:-1] == ["mark"] else t[3:]          # (without where the page's mark is)


def state(block):
    line = next(x for x in block if x.startswith("bt "))
    head, sent = line.split(" sent:")
    words = head.split()
    return words[1], dict(w.split("=", 1) for w in words[2:]), sent.split()


def test_home_tile_and_off(tmp_path):
    # Home's Bluetooth tile says what B does there; the list is off until switched on
    out = sim(tmp_path, "key DOWN\npad\nkey A\ntext\nbt state\n")
    assert "mark on Bluetooth" in out[0][0] and "A=Open B=Switch on" in out[0][0]
    assert rows(out[1]) == ["Bluetooth", "Off"]
    assert state(out[2])[0] == "Off" and state(out[2])[2] == []


def test_home_tile_switches_it(tmp_path):
    # B on the tile: on (the top bar's mark follows), and off again
    out = sim(tmp_path, "key DOWN\nkey B\nwait 2500\nbt state\npad\nkey B\nwait 300\nbt state\npad\n")
    assert state(out[0])[0] == "Ready" and "B=Switch off" in out[1][0]
    assert state(out[2])[0] == "Off" and "B=Switch on" in out[3][0]


def test_search_and_connect(tmp_path):
    out = sim(tmp_path, SEARCH + "text\nbt state\nkey DOWN\nkey A\nwait 300\ntext\nkey A\nwait 700\nbt state\n"
              "wait 5000\ntext\nbt state\nkey B\npad\n")
    # (a device without a name: its address, highest byte first; the module sends the lowest first)
    assert rows(out[0]) == ["Bluetooth", "On", "Searching", "Stop", "WH-1000XM4", "f5:e4:d3:c2:b1:a0", "Car-Kit"]
    st, f, sent = state(out[1])
    assert st == "Searching" and f["found"] == "3" and sent == ["on", "S0"]
    # connecting: the device's line is selected, so the second A did not cancel
    assert rows(out[2]) == ["Bluetooth", "On", "WH-1000XM4", "Connecting", "Cancel"]
    st, f, sent = state(out[3])
    assert st == "Connecting" and f["peer"] == "WH-1000XM4" and sent == ["P0", "L6"]
    assert rows(out[4]) == ["Bluetooth", "On", "WH-1000XM4", "Connected", "Disconnect"]
    st, f, sent = state(out[5])
    assert st == "Connected" and f["error"] == "0" and sent == ["Y-"]
    assert out[6][0].startswith("pad home")     # B at the top of the list: Home again


def test_slow_pairing_is_waited_for(tmp_path):
    # the car answers after 40 s (stock gives up at 30 s)
    out = sim(tmp_path, SEARCH + "key DOWN\nkey DOWN\nkey DOWN\nkey A\nwait 38000\nbt state\nwait 4000\ntext\nbt state\n")
    st, f, sent = state(out[0])
    assert st == "Connecting" and "T0" not in sent and sent.count("L6") == 1
    assert rows(out[1]) == ["Bluetooth", "On", "Car-Kit", "Connected", "Disconnect"]
    assert state(out[2])[0] == "Connected"


def test_refused(tmp_path):
    # a refusal is tried again (four attempts in all), the try shown; the user is told after the last
    out = sim(tmp_path, SEARCH + "key DOWN\nkey DOWN\nkey A\nwait 9000\ntext\nwait 40000\ntext\nbt state\n")
    assert "Try 2" in rows(out[0]) or "Try 3" in rows(out[0])
    r = rows(out[1])
    assert r[:3] == ["Bluetooth", "On", "Search for devices"] and "The device did not accept the connection" in r
    assert state(out[2])[0] == "Ready"


def test_remote_keys_drive_the_player(tmp_path):
    img = tmp_path / "int.img"
    music = tmp_path / "music"
    music.mkdir()
    for i in range(3):
        (music / f"t{i}.wav").write_bytes(wav())
    subprocess.run([TOOL, "mkdisk", img, "64", music], check=True, capture_output=True)
    subprocess.run([TOOL, "build", img], check=True, capture_output=True)
    # Home: Music, the first artist, its album, the first song plays; B three times: Home again.
    # Then the Bluetooth tile: its list, on, search, the first device found
    play = "key A\nkey A\nkey A\nwait 500\nkey B\nkey B\nkey B\n"
    bt = "key DOWN\nkey A\nkey A\nwait 2000\nkey DOWN\nkey A\nwait 6500\nkey DOWN\nkey A\nwait 6000\n"
    out = sim(tmp_path, play + bt + "bt state\nbt CP\nwait 1000\npad\nbt state\nbt CC\nwait 1000\npad\nbt state\n"
              "bt CB\nwait 1000\npad\nbt CU\nwait 500\ntext\nbt state\n", "--int", "int.img", "--rw")
    st, f, sent = state(out[0])
    assert st == "Connected" and f["streaming"] == "1" and sent[-2:] == ["Y-", "Y+"]
    assert "top: || t0" in out[1][0]                            # paused by the remote key (the top bar says so)
    assert state(out[2])[1]["streaming"] == "0" and state(out[2])[2] == ["Y-"]
    assert "top: > t0" in out[3][0]                             # and playing again
    assert state(out[4])[1]["streaming"] == "1"
    assert "top: > t1" in out[5][0]                             # the next track
    assert rows(out[6])[-2:] == ["Not understood: CU", "1"]         # as it came, to read out
    assert state(out[7])[0] == "Connected"

    # the device was written to the file: at the next start it is offered and tried at power-on
    # and Bluetooth was left on: it comes back by itself, no key pressed
    out = sim(tmp_path, "wait 1000\nbt state\nwait 7000\n" + OPEN + "text\nbt state\n", "--int", "int.img", "--rw")
    assert state(out[0])[0] == "Starting"
    assert rows(out[1]) == ["Bluetooth", "On", "WH-1000XM4", "Connected", "Disconnect"]
    assert state(out[0])[2] == ["on"] and state(out[2])[2] == ["L6", "Y-"]
    # disconnected, it is offered by name; forgotten, it is not, at once and after a restart
    out = sim(tmp_path, "wait 7000\n" + OPEN + "key A\nwait 1000\ntext\nkey RIGHT\nkey RIGHT\nkey A\ntext\n",
              "--int", "int.img", "--rw")
    assert rows(out[0]) == ["Bluetooth", "On", "Connect to WH-1000XM4", "Search for devices", "Forget WH-1000XM4"]
    assert rows(out[1]) == ["Bluetooth", "On", "Search for devices"]
    out = sim(tmp_path, "wait 2000\n" + OPEN + "text\nbt state\n", "--int", "int.img", "--rw")
    assert rows(out[0]) == ["Bluetooth", "On", "Search for devices"] and state(out[1])[2] == ["on"]


def test_devices_written_by_hand(tmp_path):
    # AP30/BT.TXT as typed on a PC: the first device is the one to connect, the others are listed
    # above the search; connected, a device goes to the top with the name it was given
    tree = tmp_path / "tree"
    (tree / "AP30").mkdir(parents=True)
    (tree / "AP30/BT.TXT").write_text("# mine\r\n66-55-44-43-22-11 Headphones\r\nnot an address\r\n"
                                      "  302010AE1E00   Car \r\n")    # the made-up module's WH-1000XM4 and Car-Kit
    subprocess.run([TOOL, "mkdisk", tmp_path / "int.img", "64", tree], check=True, capture_output=True)
    out = sim(tmp_path, ON + "wait 6000\nbt state\n", "--int", "int.img", "--rw")   # switched on: the first is called
    assert state(out[0])[0] == "Connected"
    # disconnected: offered by the name it was given; then the second one, from the list
    out = sim(tmp_path, "wait 7000\n" + OPEN + "key A\nwait 1000\ntext\nkey DOWN\nkey A\nwait 41000\nbt state\n",
              "--int", "int.img", "--rw")
    assert rows(out[0]) == ["Bluetooth", "On", "Connect to Headphones", "Search for devices", "Car", "Forget Headphones"]
    assert state(out[1])[0] == "Connected"
    # at the next start it is the first (its call cancelled here: the module is restarted)
    out = sim(tmp_path, "wait 7000\n" + OPEN + "key A\nwait 3000\ntext\n", "--int", "int.img", "--rw")
    assert rows(out[0])[:5] == ["Bluetooth", "On", "Connect to Car", "Search for devices", "Headphones"]


def wav():
    import struct
    data = bytes(44100 * 4)
    return (b"RIFF" + struct.pack("<I", 36 + len(data)) + b"WAVEfmt " + struct.pack("<IHHIIHH", 16, 1, 2, 44100, 176400, 4, 16)
            + b"data" + struct.pack("<I", len(data)) + data)


def test_link_lost_incoming_and_dead_module(tmp_path):
    out = sim(tmp_path, SEARCH + "key DOWN\nkey A\nwait 6000\nbt drop\nwait 4000\ntext\nbt state\n"
              "bt incoming\nwait 4000\ntext\nwait 21000\ntext\nbt state\nbt dead\nwait 20000\ntext\nbt state\n")
    assert "The connection was lost" in rows(out[0])
    assert state(out[1])[0] == "Ready" and state(out[1])[1]["error"] == "6"
    assert rows(out[2])[:5] == ["Bluetooth", "On", "A device", "Connecting", "Cancel"]
    assert rows(out[3]) == ["Bluetooth", "On", "Car-Kit", "Connected", "Disconnect"]
    assert state(out[4])[0] == "Connected"
    assert rows(out[5]) == ["Bluetooth", "Off", "The Bluetooth module stopped answering"]
    st, f, sent = state(out[6])
    assert st == "Off" and sent[-1] == "off"


def test_switched_off_and_idle_off(tmp_path):
    out = sim(tmp_path, ON + "key SELECT\ntext\nbt state\nkey SELECT\nwait 2000\nwait 599000\nbt state\nwait 3000\ntext\nbt state\n")
    assert rows(out[0]) == ["Bluetooth", "Off"] and state(out[1])[2] == ["on", "off"]
    assert state(out[2])[0] == "Ready"
    assert rows(out[3]) == ["Bluetooth", "Off"] and state(out[4])[2][-1] == "off"


def test_log_page(tmp_path):
    # up from the things to do: the bug; A opens the log of what was sent, received and made of it
    out = sim(tmp_path, SEARCH + "key UP\npad\nkey A\npad\nkey B\npad\n")
    assert "A=Log" in out[0][0] and out[0][0].endswith("mark=log")
    log = out[1][0]
    assert log.startswith("pad bluetooth log") and "keys: A=- B=Back" in log
    for part in ("= Starting", "< CV13", "= Ready", "> CS00", "< CKKK", "WH-1000XM4", "Car-Kit", "= Searching"):
        assert part in log, part
    assert " > CQ00" not in log                 # the state polls are left out
    assert out[2][0].startswith("pad bluetooth |")
