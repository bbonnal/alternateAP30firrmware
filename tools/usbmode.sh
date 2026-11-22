#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors
# Put the player (in loader mode) into our USB disk mode, read-write, and wait for the disks.
# usage: usbmode.sh [container image, default build/fw/pack_usbd.img]
# Afterwards: mount with `udisksctl mount -b /dev/sdX`, and leave with `uv run ap30usb.py loader`.
set -e
cd "$(dirname "$0")"
IMG=${1:-../build/fw/pack_usbd.img}
uv run python - "$IMG" <<'PY'
import sys, time
from pathlib import Path
import usb.util
import rockusb, ap30flash, ap30usb
dev = rockusb.RockUsb()
ap30flash.flash_slot(dev, "fw1", Path(sys.argv[1]).read_bytes())
for attempt in range(3):
    try:
        dev.reset()
    except Exception as e:
        print("reset:", e)
    usb.util.dispose_resources(dev.dev)
    time.sleep(3)
    if not rockusb.loader_present():
        break
    dev = rockusb.RockUsb()
t0 = time.time()
while time.time() - t0 < 25 and not ap30usb.present():
    time.sleep(0.2)
sys.exit(0 if ap30usb.present() else "our USB disk mode did not appear")
PY
sleep 4
lsblk -o NAME,SIZE,RO,FSTYPE | grep -E "^sd|└─sd" || true
