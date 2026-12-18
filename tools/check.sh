#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors
# Everything that can be checked without the device: provenance, the host build (with the
# sanitizers), the tools' tests (flashing guards, cover art end to end), the firmware
# build (with and without the equaliser), the kernel test and the equaliser under QEMU.
set -e
cd "$(dirname "$0")/.."
python3 -I tools/provcheck.py
cmake --preset host >/dev/null
build() {                                   # a failed build stops the checks; warnings are shown
    local log; log=$(mktemp)
    if ! cmake --build "$1" >"$log" 2>&1; then grep -E "$2" -A4 "$log" || tail -20 "$log"; rm -f "$log"; echo "check: build of $1 FAILED"; exit 1; fi
    grep -E "$2" -A4 "$log" || true; rm -f "$log"
}
build build/host "error|warning"
./build/host/ap30-playtest
./build/host/ap30-bttest 2000 | tail -1
./build/host/ap30-eqtest
./build/host/ap30-eqotest
./build/host/ap30-scaletest
./build/host/ap30-linetest 100000 1
(cd tools && uv run --extra test pytest -q)
cmake -S firmware --preset fw >/dev/null
build build/fw "error|undefined|reach"
cmake -S firmware -B build/fw-noeq --preset fw -DPLAYER_EQ=OFF >/dev/null    # and without the equaliser (on by default)
build build/fw-noeq "error|undefined|reach"
if command -v qemu-system-arm >/dev/null; then    # the kernel test on an emulated Cortex-M3
    if firmware/tests/qemu/run.sh >/dev/null 2>&1; then grep "checks passed" build/qemu/rtostest.log
    else cat build/qemu/rtostest.log 2>/dev/null; echo "check: the kernel test under QEMU FAILED"; exit 1; fi
    firmware/tests/qemu/run_eq.sh "$PWD/build/host/ap30-eqtest" 2>/dev/null || { echo "check: the equaliser under QEMU FAILED"; exit 1; }
else
    echo "check: qemu-system-arm missing, the kernel test was not run"
fi
echo "check: done"
