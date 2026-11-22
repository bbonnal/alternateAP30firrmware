#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors
"""The hands-free development cycle (docs/03-plan.md section 10.7).

  devloop.py log                       read the development log from the device (loader mode)
  devloop.py run <image> [--wait S]    flash slot 1, start it, wait for it to come back to the
                                       loader, print its log
The device must be in loader mode (2207:262d). A development image returns there by itself
when USB power is present.
"""
import struct
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import usb.util  # noqa: E402

import ap30flash  # noqa: E402
import rockusb  # noqa: E402

DEVLOG_LBA, DEVLOG_SECTORS = 0xEF00, 48
LOGDIR = Path(__file__).resolve().parent.parent / "work/devlog"


def read_log(dev):
    raw = ap30flash.read_range(dev, DEVLOG_LBA, DEVLOG_SECTORS)
    if raw[:8] not in (b"AP30DLOG", b"AP30DLOC"):
        return None
    cut = raw[:8] == b"AP30DLOC"                # left for an application that never wrote its own
    n, want = struct.unpack_from("<II", raw, 8)
    text = raw[16:16 + n]
    s = 0
    for b in text:
        s = (s * 31 + b) & 0xFFFFFFFF
    return (text.decode("ascii", "replace") + ("" if s == want else "\n[checksum mismatch]\n")
            + ("[the application started after this did not write its log]\n" if cut else ""))


def wait_gone(seconds):
    t0 = time.time()
    while time.time() - t0 < seconds:
        if not rockusb.loader_present():
            return True
        time.sleep(0.1)
    return False


def cmd_log():
    text = read_log(rockusb.RockUsb())
    print(text if text is not None else "no development log on the device")
    return text


def cmd_run(image, wait):
    data = Path(image).read_bytes()
    dev = rockusb.RockUsb()
    ap30flash.flash_slot(dev, "fw1", data, ours=True)
    # A marker in place of any older log, so that a log read later is from this run
    ap30flash.write_verified(dev, DEVLOG_LBA, bytes(DEVLOG_SECTORS * 512), "fw1")
    ap30flash.log(f"devloop: reset, running {image}")
    t0 = time.time()
    # Seen 2026-11-20: the first DEVICE_RESET of a loader session entered by the key brings the
    # loader's USB mode straight back (within about a second); the next one starts the image.
    # A loader that is back within 3 s, with the log area still empty, gets another reset.
    for attempt in range(1, 4):
        try:
            dev.reset()
        except Exception as e:      # the link may drop before the status comes back
            print(f"  (reset: {e})")
        usb.util.dispose_resources(dev.dev)
        time.sleep(3.0)
        if not rockusb.loader_present():
            break
        dev = rockusb.RockUsb()
        if read_log(dev) is not None:           # a short image already ran and came back
            usb.util.dispose_resources(dev.dev)
            break
        print(f"  the loader came straight back after reset {attempt}; resetting again")
    else:
        sys.exit("the loader keeps coming back without starting the image")
    # Nothing is sent while the image runs. It is back when the loader is there again and the
    # log area, zeroed above, holds a log.
    text = None
    while time.time() - t0 < wait:
        if rockusb.loader_present():
            time.sleep(1.0)
            try:
                dev = rockusb.RockUsb()
                text = read_log(dev)
                usb.util.dispose_resources(dev.dev)
            except Exception as e:
                print(f"  (loader not answering: {e})")
                break
            if text is not None:
                break
            sys.exit("the loader is back but the image wrote no log")
        time.sleep(0.2)
    if text is None:
        ap30flash.log("devloop: no log came back")
        sys.exit("NO LOG: the image hangs, has no USB power, or could not write. "
                 "Recovery: wheel 15 s, then D-pad Right + cable.")
    ap30flash.log(f"devloop: log back after {time.time() - t0:.1f} s")
    LOGDIR.mkdir(parents=True, exist_ok=True)
    out = LOGDIR / time.strftime("%Y%m%d-%H%M%S.log")
    out.write_text(text)
    print(f"---- log ({out}) ----\n{text}")
    return 0


def main():
    a = sys.argv[1:]
    try:
        if a[:1] == ["log"]:
            cmd_log()
        elif a[:1] == ["run"] and len(a) > 1:
            wait = float(a[a.index("--wait") + 1]) if "--wait" in a else 60.0
            sys.exit(cmd_run(a[1], wait))
        else:
            print(__doc__)
    except ap30flash.Refused as e:
        sys.exit(f"REFUSED: {e}")


if __name__ == "__main__":
    main()
