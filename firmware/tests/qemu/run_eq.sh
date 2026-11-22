#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors
# The equaliser (svc/eq_design.c, svc/eq_run.c, hifi/eqo.c) on QEMU's Cortex-M3, built as the device builds
# it (-O2 for the filter), against the PC's build of the same code: the coefficients and the
# samples must be the same, bit for bit. usage: run_eq.sh HOST_EQTEST [build directory]
set -e
cd "$(dirname "$0")"
FW=../..
HOST=$1
OUT=${2:-../../../build/qemu}
mkdir -p "$OUT"
arm-none-eabi-gcc -mcpu=cortex-m3 -mthumb -O2 -g -ffunction-sections -fdata-sections -std=gnu11 -Wall -Wextra \
    -DLCD_DMA=0 -I. -I$FW/kern -I$FW/boot -I$FW/svc -I$FW/third_party/fatfs \
    -include qemu_pre.h $FW/kern/start.c qemu_board.c eqm3.c $FW/svc/eq_design.c $FW/svc/eq_presets.c $FW/svc/eq_run.c \
    -nostartfiles -Wl,--gc-sections -T qemu.ld --specs=nano.specs --specs=nosys.specs -lm -o "$OUT/eqm3.elf"
timeout 120 qemu-system-arm -M mps2-an385 -cpu cortex-m3 -nographic -monitor none -serial none \
    -semihosting-config enable=on,target=native -kernel "$OUT/eqm3.elf" > "$OUT/eqm3.log" 2>&1
grep "^eq " "$OUT/eqm3.log" > "$OUT/eqm3.lines"
"$HOST" --hash > "$OUT/eqhost.lines"
test -s "$OUT/eqm3.lines"
if cmp -s "$OUT/eqm3.lines" "$OUT/eqhost.lines"; then
    echo "eq on the Cortex-M3: $(wc -l < "$OUT/eqm3.lines") lines (curves, and the output layer), the same numbers as the PC"
else
    diff "$OUT/eqm3.lines" "$OUT/eqhost.lines" | head -20
    echo "eq on the Cortex-M3: DIFFERENT from the PC"
    exit 1
fi
