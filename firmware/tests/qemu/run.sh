#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors
# The kernel test (apps/rtostest) on QEMU's Cortex-M3: the device's start-up file, kernel, port
# and rtos/rtos.c, with a small board file in place of kern/. Prints the test's log; exit 0 when
# every check passed. usage: run.sh [build directory]
set -e
cd "$(dirname "$0")"
FW=../..
OUT=${1:-../../../build/qemu}
mkdir -p "$OUT"
T=$FW/third_party/freertos
arm-none-eabi-gcc -mcpu=cortex-m3 -mthumb -Os -g -ffunction-sections -fdata-sections -std=gnu11 -Wall -Wextra \
    -DLCD_DMA=0 -DBUILD_ID='"qemu"' -DRTOSTEST_SLACK_US=5000 -I. -I$FW/kern -I$FW/boot -I$FW/rtos -I$FW/config -I$FW/third_party/fatfs \
    -isystem $T/include -isystem $T/portable/GCC/ARM_CM3 \
    -include qemu_pre.h $FW/kern/start.c qemu_board.c $FW/rtos/rtos.c $FW/apps/rtostest/main.c \
    -w $T/tasks.c $T/queue.c $T/list.c $T/portable/GCC/ARM_CM3/port.c \
    -nostartfiles -Wl,--gc-sections -T qemu.ld --specs=nano.specs --specs=nosys.specs -o "$OUT/rtostest.elf"
timeout 60 qemu-system-arm -M mps2-an385 -cpu cortex-m3 -nographic -monitor none -serial none \
    -semihosting-config enable=on,target=native -kernel "$OUT/rtostest.elf" 2>&1 | tee "$OUT/rtostest.log"
grep -q "checks passed, 0 failed" "$OUT/rtostest.log"
