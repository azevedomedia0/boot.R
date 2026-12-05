#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Steven Azevedo
"""Builds src/logos2.c: a LOGO_HI x LOGO_HI (256) alpha mask and one colour for each of the 41 logos.

The shapes are rendered from the Simple Icons vectors in assets/logos/. The order of the logos and their colours come
from the 64x64 logos in src/assets.c. Ubuntu flavours without a mark of their own use Ubuntu's, Windows is four
squares, and a logo with no vector (Vanilla OS) is upscaled from its 64x64 version with a cubic B-spline and a
steepened edge. Bazzite comes from its press kit SVG, which has several colours: it is also written out in full colour
(logos_art), and its mask, used where the menu draws every logo white, keeps the white parts as see-through shades. Needs pycairo. Run from the repository root.

    python3 tools/mklogos.py
"""
import os
import sys
import re

import cairo

sys.dont_write_bytecode = True  # no __pycache__ in the source tree

import svgpath

N, M = 64, 256  # M must match LOGO_HI in src/bm.h
EDGE = 4.0
SLUG = {"pop": "popos", "mint": "linuxmint", "arch": "archlinux", "endeavour": "endeavouros", "mx": "mxlinux",
        "vanilla": "vanillaos", "garuda": "garudalinux", "rocky": "rockylinux", "void": "voidlinux",
        "kali": "kalilinux", "parrot": "parrotsecurity", "alpine": "alpinelinux", "ubuntubudgie": "ubuntu",
        "ubuntustudio": "ubuntu", "ubuntucinnamon": "ubuntu", "edubuntu": "ubuntu"}
# Not in Simple Icons any more; the same proportions as the 64x64 version, on the same 24x24 grid.
WINDOWS = "M0 0H11.4V11.4H0ZM12.6 0H24V11.4H12.6ZM0 12.6H11.4V24H0ZM12.6 12.6H24V24H12.6Z"

t = open("src/assets.c").read()
names = re.search(r"const UINT32 \*const logos\[41\]=\{([^}]*)\}", t).group(1).split(",")
names = [n.strip() for n in names if n.strip()]
assert len(names) == 41


def logo(name):
    m = re.search(r"static const UINT32 %s\[\]=\{([^}]*)\}" % name, t)
    return [int(x, 16) for x in m.group(1).split(",") if x.strip()]


def vector(name):
    """The logo's path data, or None if there is no vector for it."""
    key = name[len("lg_"):]
    if key == "windows":
        return WINDOWS
    path = "assets/logos/%s.svg" % SLUG.get(key, key)
    if not os.path.exists(path):
        return None
    return re.search(r'<path d="([^"]+)"', open(path).read()).group(1)


def render(d):
    s = cairo.ImageSurface(cairo.FORMAT_A8, M, M)
    c = cairo.Context(s)
    c.set_antialias(cairo.ANTIALIAS_BEST)
    c.set_tolerance(0.02)
    c.scale(M / 24, M / 24)
    svgpath.draw(c, d)
    c.fill()
    s.flush()
    buf, stride = s.get_data(), s.get_stride()
    return [v for y in range(M) for v in buf[y * stride:y * stride + M]]


def bazzite():
    """(mask, ARGB pixels) from the press kit SVG: a gradient-filled badge with translucent white shapes on top."""
    svg = open("assets/logos/Bazzite_Color.svg").read()
    paths = []
    for a in re.findall(r"<path\b(.*?)/>", svg, re.S):
        opacity = re.search(r'fill-opacity="([\d.]+)"', a)
        paths.append((re.search(r'\sd="([^"]+)"', a).group(1), float(opacity.group(1)) if opacity else 1.0,
                      'fill-rule="evenodd"' in a))
    grad = re.search(r"<linearGradient(.*?)</linearGradient>", svg, re.S).group(1)
    ends = [float(re.search(r'\b%s="([\d.]+)"' % k, grad).group(1)) for k in ("x1", "y1", "x2", "y2")]
    stops = re.findall(r'offset="([\d.]+)"\s+stop-color="#([0-9a-fA-F]{6})"', grad)
    assert paths and stops

    def draw(fmt, paint):
        s = cairo.ImageSurface(fmt, M, M)
        c = cairo.Context(s)
        c.set_antialias(cairo.ANTIALIAS_BEST)
        c.set_tolerance(0.02)
        c.scale(M / 500, M / 500)  # the badge spans 50..550 of the 600 view box; other logos fill their box too
        c.translate(-50, -50)
        for i, (d, opacity, evenodd) in enumerate(paths):
            c.set_fill_rule(cairo.FILL_RULE_EVEN_ODD if evenodd else cairo.FILL_RULE_WINDING)
            paint(c, i, opacity)
            c.new_path()
            svgpath.draw(c, d)
            c.fill()
        s.flush()
        return s

    def in_colour(c, i, opacity):
        if i == 0:  # the badge
            g = cairo.LinearGradient(*ends)
            for offset, rgb in stops:
                g.add_color_stop_rgb(float(offset), *(int(rgb[k:k + 2], 16) / 255 for k in (0, 2, 4)))
            c.set_source(g)
        else:
            c.set_source_rgba(1, 1, 1, opacity)

    def as_mask(c, i, opacity):
        c.set_operator(cairo.OPERATOR_OVER if i == 0 else cairo.OPERATOR_DEST_OUT)
        c.set_source_rgba(0, 0, 0, 1 if i == 0 else opacity)

    m = draw(cairo.FORMAT_A8, as_mask)
    buf, stride = m.get_data(), m.get_stride()
    mask = [v for y in range(M) for v in buf[y * stride:y * stride + M]]
    s = draw(cairo.FORMAT_ARGB32, in_colour)
    argb = []
    for v in s.get_data().cast("I"):  # cairo premultiplies; draw_image wants straight alpha
        a = v >> 24
        r, g, b = (min(255, (((v >> k) & 255) * 255 + a // 2) // a) if a else 0 for k in (16, 8, 0))
        argb.append(a << 24 | r << 16 | g << 8 | b)
    return mask, argb


def bspline(f):  # cubic B-spline weights for the four neighbours
    return ((1 - f) ** 3 / 6, (3 * f ** 3 - 6 * f ** 2 + 4) / 6, (-3 * f ** 3 + 3 * f ** 2 + 3 * f + 1) / 6, f ** 3 / 6)


# For each output coordinate: the four source indices (clamped) and their weights.
TAPS = []
for o in range(M):
    s = (o + 0.5) * N / M - 0.5
    i = int(s // 1)
    TAPS.append(([min(max(i + k, 0), N - 1) for k in (-1, 0, 1, 2)], bspline(s - i)))


def upsample(a):
    # rows resampled to M, columns still N
    tmp = [[sum(w * a[y * N + x] for y, w in zip(*TAPS[oy])) for x in range(N)] for oy in range(M)]
    out = []
    for row in tmp:
        for xs, ws in TAPS:
            v = sum(w * row[x] for x, w in zip(xs, ws)) / 255.0
            v = (v - 0.5) * EDGE + 0.5  # steepen the edge about the 50% level
            out.append(int(round(min(max(v, 0.0), 1.0) * 255)))
    return out


masks, colours, upscaled, art = [], [], [], {}
for n in names:
    px = logo(n)
    assert len(px) == N * N, n
    solid = [v & 0xFFFFFF for v in px if (v >> 24) >= 200]
    col = max(set(solid), key=solid.count) if solid else 0xFFFFFF
    colours.append(col)
    d = vector(n)
    if n == "lg_bazzite":
        mask, art[n] = bazzite()
        masks.append(mask)
    elif d is None:
        upscaled.append(n[len("lg_"):])
        masks.append(upsample([v >> 24 for v in px]))
    else:
        masks.append(render(d))

with open("src/logos2.c", "w") as f:
    f.write("/* Generated by tools/mklogos.py: 256x256 alpha masks of the logos, their colours, and full-colour art. */\n")
    f.write('#include "uefi.h"\n#include "bm.h"\n')
    for n, m in zip(names, masks):
        f.write("static const UINT8 hi_%s[]={%s};\n" % (n, ",".join(map(str, m))))
    f.write("const UINT8 *const logos_hi[41]={%s};\n" % ",".join("hi_" + n for n in names))
    for n, a in art.items():
        f.write("static const UINT32 art_%s[]={%s};\n" % (n, ",".join("0x%x" % v for v in a)))
    f.write("const UINT32 *const logos_art[41]={%s};\n" % ",".join("art_" + n if n in art else "0" for n in names))
    f.write("const UINT32 logo_col[41]={%s};\n" % ",".join("0x%06x" % c for c in colours))
print("ok", len(names), "logos; upscaled from 64x64:", ", ".join(upscaled) or "none")
