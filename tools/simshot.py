#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors
"""Join simulator screenshots (PPM) side by side into one PNG, enlarged.

usage: simshot.py OUT.png SHOT1.ppm [SHOT2.ppm ...] [--scale N]
"""
import sys

from PIL import Image


def main():
    a = sys.argv[1:]
    scale = 2
    if "--scale" in a:
        i = a.index("--scale")
        scale = int(a[i + 1])
        del a[i:i + 2]
    if len(a) < 2:
        sys.exit(__doc__)
    ims = [Image.open(p).convert("RGB") for p in a[1:]]
    gap = 10
    out = Image.new("RGB", (sum(i.width for i in ims) + gap * (len(ims) - 1), max(i.height for i in ims)), (70, 70, 70))
    x = 0
    for im in ims:
        out.paste(im, (x, 0))
        x += im.width + gap
    out.resize((out.width * scale, out.height * scale), Image.NEAREST).save(a[0])


if __name__ == "__main__":
    main()
