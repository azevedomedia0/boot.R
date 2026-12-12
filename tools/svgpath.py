# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Steven Azevedo
"""Draws the single <path> of a Simple Icons SVG (24x24 viewBox) with cairo."""
import math, re
NUM = re.compile(r"[\s,]*([-+]?(?:\d+\.?\d*|\.\d+)(?:[eE][-+]?\d+)?)")
SEP = re.compile(r"[\s,]*")


def draw(c, d):
    i = 0
    def num():
        nonlocal i
        m = NUM.match(d, i); i = m.end(); return float(m.group(1))
    def flag():  # arc flags may be written with no separator
        nonlocal i
        i = SEP.match(d, i).end(); v = d[i]; assert v in "01"; i += 1; return v == "1"
    cx = cy = sx = sy = 0.0
    last_c = last_q = None
    cmd = None
    while True:
        i = SEP.match(d, i).end()
        if i >= len(d):
            break
        if d[i].isalpha():
            cmd = d[i]; i += 1
        elif cmd in "Mm":
            cmd = "L" if cmd == "M" else "l"
        k = cmd.upper(); ox, oy = (cx, cy) if cmd.islower() else (0.0, 0.0)
        nc = nq = None
        if k == "Z":
            c.close_path(); cx, cy = sx, sy
        elif k == "M":
            cx, cy = ox + num(), oy + num(); sx, sy = cx, cy; c.move_to(cx, cy)
        elif k in "LHV":
            if k == "L": cx, cy = ox + num(), oy + num()
            elif k == "H": cx = ox + num()
            else: cy = oy + num()
            c.line_to(cx, cy)
        elif k in "CS":
            if k == "C": x1, y1 = ox + num(), oy + num()
            else: x1, y1 = (2 * cx - last_c[0], 2 * cy - last_c[1]) if last_c else (cx, cy)
            x2, y2 = ox + num(), oy + num(); x, y = ox + num(), oy + num()
            c.curve_to(x1, y1, x2, y2, x, y); nc = (x2, y2); cx, cy = x, y
        elif k in "QT":
            if k == "Q": qx, qy = ox + num(), oy + num()
            else: qx, qy = (2 * cx - last_q[0], 2 * cy - last_q[1]) if last_q else (cx, cy)
            x, y = ox + num(), oy + num()
            c.curve_to(cx + 2 / 3 * (qx - cx), cy + 2 / 3 * (qy - cy), x + 2 / 3 * (qx - x), y + 2 / 3 * (qy - y), x, y)
            nq = (qx, qy); cx, cy = x, y
        elif k == "A":
            rx, ry, rot = abs(num()), abs(num()), math.radians(num())
            large, sweep = flag(), flag()
            x, y = ox + num(), oy + num()
            arc(c, cx, cy, rx, ry, rot, large, sweep, x, y); cx, cy = x, y
        else:
            raise ValueError(cmd)
        last_c, last_q = nc, nq


def arc(c, x0, y0, rx, ry, rot, large, sweep, x, y):  # SVG 1.1 appendix F.6
    if (x0, y0) == (x, y):
        return
    if not rx or not ry:
        c.line_to(x, y); return
    co, si = math.cos(rot), math.sin(rot)
    px = co * (x0 - x) / 2 + si * (y0 - y) / 2
    py = -si * (x0 - x) / 2 + co * (y0 - y) / 2
    lam = (px / rx) ** 2 + (py / ry) ** 2
    if lam > 1:
        rx *= math.sqrt(lam); ry *= math.sqrt(lam)
    den = (rx * py) ** 2 + (ry * px) ** 2
    f = math.sqrt(max(0.0, ((rx * ry) ** 2 - den) / den))
    if large == sweep:
        f = -f
    qx, qy = f * rx * py / ry, -f * ry * px / rx
    mx = co * qx - si * qy + (x0 + x) / 2
    my = si * qx + co * qy + (y0 + y) / 2
    a0 = math.atan2((py - qy) / ry, (px - qx) / rx)
    a1 = math.atan2((-py - qy) / ry, (-px - qx) / rx)
    c.save(); c.translate(mx, my); c.rotate(rot); c.scale(rx, ry)
    (c.arc if sweep else c.arc_negative)(0, 0, 1, a0, a1)
    c.restore()
