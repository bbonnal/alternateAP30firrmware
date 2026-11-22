#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors
"""A small classic Game Boy program of our own, for testing the emulator without anyone's game.

    mkgbtest.py OUT.gb [--sound]

It fills the tiles, both maps and the sprite table with patterns, then at every frame scrolls the
background, moves the window and the sprites, and steps the LCD control register through all its
settings (window, both maps, both tile sets, sprite sizes, each layer on and off). No logo, no
keys: a picture generator for the classic (non-Color) drawing path.

With --sound (title AP30SND) it also plays: both square channels retriggered every 16 frames with
the first one's pitch changed at every frame, the wave channel and the noise channel now and then,
and the left/right switches stepped. Not music: every channel of the sound chip at work."""
import sys


def build(sound: bool = False) -> bytes:
    code, labels, fixes = bytearray(), {}, []

    def emit(*b):
        code.extend(b)

    def label(name):
        labels[name] = len(code)

    def jr(op, name):                    # relative jump to a label
        emit(op, 0)
        fixes.append((len(code) - 1, name))

    def ldh_a(n): emit(0xF0, n)          # ld a, (0xff00 + n)
    def ldh_to(n): emit(0xE0, n)         # ld (0xff00 + n), a
    def set_io(n, v): emit(0x3E, v); ldh_to(n)

    emit(0xF3, 0x31, 0xFE, 0xFF)                         # di; ld sp, 0xfffe
    label("wait"); ldh_a(0x44); emit(0xFE, 144); jr(0x20, "wait")
    emit(0xAF); ldh_to(0x40)                             # screen off
    emit(0x21, 0x00, 0x80, 0x01, 0x00, 0x18)             # tiles: hl = 0x8000, bc = 0x1800
    label("tiles"); emit(0x7D, 0xAC, 0x0F, 0x85, 0x80, 0x22, 0x0B, 0x78, 0xB1); jr(0x20, "tiles")
    emit(0x21, 0x00, 0x98, 0x01, 0x00, 0x08)             # maps: hl = 0x9800, bc = 0x0800
    label("maps"); emit(0x7D, 0x0F, 0xAC, 0x81, 0x22, 0x0B, 0x78, 0xB1); jr(0x20, "maps")
    emit(0x21, 0x00, 0xFE, 0x06, 160)                    # sprites: hl = 0xfe00, b = 160
    label("oam"); emit(0x7D, 0x07, 0x07, 0xAD, 0x80, 0x22, 0x05); jr(0x20, "oam")
    set_io(0x47, 0xE4); set_io(0x48, 0xD2); set_io(0x49, 0x9C)   # the three palettes
    set_io(0x4A, 40); set_io(0x4B, 50)                   # window position
    if sound:
        set_io(0x26, 0x80); set_io(0x24, 0x77); set_io(0x25, 0xFF)   # sound on, full volume, all channels both sides
        set_io(0x10, 0x16)                               # channel 1: pitch sweep up
        emit(0x21, 0x30, 0xFF, 0x06, 16)                 # the wave: hl = 0xff30, b = 16
        label("wave"); emit(0x7D, 0x07, 0xAD, 0x22, 0x05); jr(0x20, "wave")
    emit(0x0E, 0x00)                                     # c = frame counter
    set_io(0x40, 0xF3)
    label("main")
    label("vblank"); ldh_a(0x44); emit(0xFE, 144); jr(0x20, "vblank")
    emit(0x0C, 0x79, 0xF6, 0x80); ldh_to(0x40)           # LCDC = 0x80 | counter
    ldh_a(0x43); emit(0x3C); ldh_to(0x43)                # SCX + 1
    ldh_a(0x42); emit(0xC6, 0x02); ldh_to(0x42)          # SCY + 2
    ldh_a(0x4B); emit(0x3C); ldh_to(0x4B)                # WX + 1
    emit(0x79, 0xE6, 0x3F); ldh_to(0x4A)                 # WY = counter & 63
    emit(0x21, 0x00, 0xFE, 0x06, 40)                     # every sprite: y + 1, x + 2
    label("move"); emit(0x34, 0x23, 0x34, 0x34, 0x23, 0x23, 0x23, 0x05); jr(0x20, "move")
    if sound:
        emit(0x79, 0x87, 0x81); ldh_to(0x13)             # channel 1 pitch (low byte) = 3 * counter
        emit(0x79, 0xE6, 15); jr(0x20, "s1")             # every 16 frames: both squares, the switches
        set_io(0x11, 0x80); set_io(0x12, 0xF3); set_io(0x14, 0x86)
        emit(0x79, 0x07, 0x07, 0xE6, 0xC0); ldh_to(0x16)     # channel 2: duty from the counter
        set_io(0x17, 0xA4); emit(0x79); ldh_to(0x18); set_io(0x19, 0x87)
        emit(0x79, 0x0F, 0xA9, 0xF6, 0x11); ldh_to(0x25)
        label("s1")
        emit(0x79, 0xE6, 31, 0xFE, 8); jr(0x20, "s2")    # every 32 frames: noise
        set_io(0x20, 0x00); set_io(0x21, 0xF2); emit(0x79, 0xE6, 0x7F); ldh_to(0x22); set_io(0x23, 0x80)
        label("s2")
        emit(0x79, 0xE6, 63, 0xFE, 4); jr(0x20, "s3")    # every 64 frames: the wave channel
        set_io(0x1A, 0x80); set_io(0x1B, 0x00); set_io(0x1C, 0x20); emit(0x79); ldh_to(0x1D); set_io(0x1E, 0x85)
        label("s3")
    label("leave"); ldh_a(0x44); emit(0xFE, 144); jr(0x28, "leave")
    at = 0x150 + labels["main"]
    emit(0xC3, at & 0xFF, at >> 8)                       # jp main
    for at, name in fixes:
        d = labels[name] - (at + 1)
        assert -128 <= d <= 127
        code[at] = d & 0xFF

    rom = bytearray(b"\xff" * 0x8000)
    rom[0x100:0x104] = bytes((0x00, 0xC3, 0x50, 0x01))   # nop; jp 0x150
    rom[0x104:0x150] = bytes(0x4C)
    rom[0x134:0x13C] = b"AP30SND\0" if sound else b"AP30TEST"
    rom[0x150:0x150 + len(code)] = code
    x = 0
    for i in range(0x134, 0x14D):
        x = (x - rom[i] - 1) & 0xFF
    rom[0x14D] = x
    return bytes(rom)


if __name__ == "__main__":
    open(sys.argv[1], "wb").write(build("--sound" in sys.argv[2:]))
