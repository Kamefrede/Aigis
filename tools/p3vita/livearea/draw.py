#!/usr/bin/env python3
"""Draw the port's home-screen bubble, start page and splash. draw.py DIR, where DIR is packaging/vita/sce_sys.

One idea in all of them: at midnight the moon is a clock face, and the tower is its two hands, both on twelve.
"""

import math
import random
import sys
from pathlib import Path

from canvas import Canvas, smooth

# URW Gothic (fonts-urw-base35, AGPL-3.0 with an exception for documents that use the font).
FONT = "/usr/share/fonts/opentype/urw-base35/URWGothic-Demi.otf"
TITLE = "PERSONA 3 FES"

# The tower from its tip (0) to its foot (1) with the half width at each height, as shares of its own height. The ring is the eye of a
# Breguet watch hand.
TOWER = [(0.0, 0.001), (0.27, 0.010), (0.27, 0.020), (0.29, 0.020), (0.29, 0.012), (0.36, 0.016), (0.47, 0.020), (0.60, 0.032)]
TOWER += [(0.60, 0.043), (0.74, 0.050), (0.74, 0.064), (0.87, 0.074), (0.87, 0.094), (1.0, 0.108)]
EYE, EYE_OUTER, EYE_INNER = 0.40, 0.080, 0.050


def night(cx, cy, radius, horizon, glow=0.34):
    """The sky: dark overhead, green near the horizon and around the moon."""

    def tone(x, y):
        away = max(0.0, math.hypot(x - cx, y - cy) - radius) / radius
        return 0.05 + 0.16 * smooth(0, horizon, y) + glow * math.exp(-2.6 * away)

    return tone


def moon(canvas, cx, cy, radius, ticks=True, tick_width=0.030):
    def face(x, y, _):
        u, v = (x - cx) / radius, (y - cy) / radius
        tone = 0.99 - 0.13 * smooth(-0.6, 1.0, v) - 0.10 * smooth(0.75, 1.0, math.hypot(u, v))
        land = math.prod(smooth(size * 0.8, size, math.hypot(u - sx, v - sy)) for sx, sy, size in SEAS)
        return tone - 0.05 * (1 - land)

    canvas.paint(canvas.mask().disc(cx, cy, radius), face)
    if not ticks:
        return
    marks = canvas.mask()
    # The tower is the mark at twelve.
    for hour in range(1, 12):
        angle = hour * math.pi / 6
        quarter = hour % 3 == 0
        half = radius * tick_width * (1.35 if quarter else 0.8)
        inner, outer = radius * (0.76 if quarter else 0.82), radius * 0.91
        s, c = math.sin(angle), -math.cos(angle)
        corners = [(inner, -half), (outer, -half), (outer, half), (inner, half)]
        marks.polygon([(cx + s * r - c * w, cy + c * r + s * w) for r, w in corners])
    canvas.paint(marks, 0.30)


# The moon's seas: place and size, in shares of its radius. Those that touch make one sea.
SEAS = [(-0.40, -0.24, 0.30), (-0.16, -0.44, 0.20), (-0.50, 0.10, 0.18), (0.40, -0.20, 0.22), (0.50, 0.08, 0.13), (-0.30, 0.44, 0.13)]


def tower(canvas, cx, tip, foot, tone, girth=1.0):
    height = foot - tip
    right = [(cx + w * girth * height, tip + h * height) for h, w in TOWER]
    left = [(2 * cx - x, y) for x, y in reversed(right)]
    eye = tip + EYE * height
    shape = canvas.mask().polygon(right + left).disc(cx, eye, EYE_OUTER * girth * height).disc(cx, eye, EYE_INNER * girth * height, -1)
    canvas.paint(shape, tone)


def city(canvas, seed, horizon, low, high, widths, tone, clear=None):
    """A row of roofs. clear is (centre, reach, height): roofs near the tower stay below that height."""
    pick = random.Random(seed)
    shape = canvas.mask()
    x = -pick.uniform(0, widths[0])
    while x < canvas.width:
        width = pick.uniform(*widths)
        tall = pick.uniform(low, high)
        if clear and abs(x + width / 2 - clear[0]) < clear[1]:
            tall = min(tall, clear[2])
        x, right, top = round(x), round(x + width), round(horizon - tall)
        shape.polygon([(x, canvas.height), (x, top), (right, top), (right, canvas.height)])
        kind = pick.random()
        room = right - x
        if kind < 0.3 and room > 8:
            step = max(2, round(room * 0.22))
            shape.polygon([(x + step, top), (x + step, top - step), (right - step, top - step), (right - step, top)])
        elif kind < 0.5 and room > 8:
            mast = x + round(room * 0.7)
            shape.polygon([(mast, top), (mast, top - round(room * 0.7)), (mast + 1, top - round(room * 0.7)), (mast + 1, top)])
        x = right
    canvas.paint(shape, tone)


def haze(canvas, top, bottom, tone, strength):
    canvas.shade(lambda x, y, old: old + (tone - old) * strength * smooth(top, bottom, y))


def icon():
    canvas = Canvas(128, 128, night(64, 60, 47, 128, glow=0.36))
    moon(canvas, 64, 60, 47, tick_width=0.040)
    city(canvas, 5, 106, 2, 13, (9, 16), 0.24, clear=(64, 14, 4))
    tower(canvas, 64, 17, 128, 0.02, girth=1.25)
    city(canvas, 8, 118, 1, 7, (8, 15), 0.02)
    return canvas


def background():
    # The a1 gate covers the middle of the page, so the dial is large enough to ring it.
    cx, cy, radius = 420, 215, 204
    canvas = Canvas(840, 500, night(cx, cy, radius, 470))
    moon(canvas, cx, cy, radius, tick_width=0.022)
    haze(canvas, 260, 430, 0.42, 0.55)
    city(canvas, 21, 440, 14, 62, (16, 34), 0.30, clear=(cx, 60, 30))
    haze(canvas, 370, 470, 0.36, 0.45)
    city(canvas, 34, 466, 8, 58, (22, 46), 0.15, clear=(cx, 70, 24))
    tower(canvas, cx, 24, 500, 0.045)
    city(canvas, 55, 488, 2, 40, (30, 60), 0.02, clear=(cx, 60, 10))
    canvas.lamp(180, 474)
    return canvas


def gate():
    cx, cy, radius = 140, 192, 124
    canvas = Canvas(280, 158, night(cx, cy, radius, 158, glow=0.30))
    moon(canvas, cx, cy, radius, ticks=False)
    city(canvas, 13, 134, 4, 22, (9, 20), 0.26, clear=(cx, 26, 8))
    tower(canvas, cx, 58, 158, 0.03, girth=1.1)
    city(canvas, 3, 146, 1, 12, (12, 24), 0.02)
    canvas.text(TITLE, FONT, 21, 4, cx, 42, 0.97)
    return canvas


def splash():
    cx, cy, radius = 480, 232, 190
    canvas = Canvas(960, 544, night(cx, cy, radius, 500))
    moon(canvas, cx, cy, radius, tick_width=0.024)
    haze(canvas, 280, 460, 0.42, 0.55)
    city(canvas, 22, 474, 14, 66, (16, 34), 0.30, clear=(cx, 60, 30))
    haze(canvas, 400, 510, 0.36, 0.45)
    city(canvas, 35, 504, 8, 60, (22, 46), 0.15, clear=(cx, 70, 24))
    tower(canvas, cx, 56, 544, 0.045)
    city(canvas, 57, 530, 2, 42, (30, 60), 0.02, clear=(cx, 60, 10))
    canvas.lamp(214, 516)
    return canvas


def main():
    out = Path(sys.argv[1])
    contents = out / "livearea/contents"
    contents.mkdir(parents=True, exist_ok=True)
    icon().write(out / "icon0.png")
    splash().write(out / "pic0.png")
    background().write(contents / "bg.png")
    gate().write(contents / "startup.png")


if __name__ == "__main__":
    main()
