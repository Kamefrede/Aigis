"""A picture of one tone a pixel, 0 (night) to 1 (moon), written as an indexed PNG.

Every colour lies on one ramp, so the palette is the ramp itself: neighbouring entries differ by a step or two of 255, and the dither
between them cannot be seen. A quantiser choosing 256 colours from an RGB picture bands instead.
"""

import math
import random
import struct
import subprocess
import zlib

RAMP = [(0.00, 0x02090B), (0.18, 0x05211F), (0.40, 0x0B4F43), (0.62, 0x1F9062), (0.82, 0x93D97C), (1.00, 0xF3FBC8)]
LAMP = 0xFFC062
RAMP_STEPS = 248
LAMP_STEPS = 8
ROWS = 5


def rgb(colour):
    return [colour >> 16, colour >> 8 & 255, colour & 255]


def ramp(tone):
    """Catmull-Rom through RAMP: straight pieces would show a crease at each knot."""
    i = next((k for k in range(len(RAMP) - 2) if tone < RAMP[k + 1][0]), len(RAMP) - 2)
    knots = [RAMP[max(0, min(len(RAMP) - 1, k))] for k in range(i - 1, i + 3)]
    (t0, a), (t1, b), (t2, c), (t3, d) = [(t, rgb(colour)) for t, colour in knots]
    span = t2 - t1
    u = (tone - t1) / span
    out = []
    for p0, p1, p2, p3 in zip(a, b, c, d):
        m1 = (p2 - p0) / (t2 - t0) * span
        m2 = (p3 - p1) / (t3 - t1) * span
        value = (2 * u**3 - 3 * u**2 + 1) * p1 + (u**3 - 2 * u**2 + u) * m1 + (3 * u**2 - 2 * u**3) * p2 + (u**3 - u**2) * m2
        out.append(max(0, min(255, round(value))))
    return out


def smooth(low, high, value):
    u = max(0.0, min(1.0, (value - low) / (high - low)))
    return u * u * (3 - 2 * u)


class Mask:
    """Coverage of each pixel, 0 to 1."""

    def __init__(self, width, height):
        self.width, self.height = width, height
        self.rows = [None] * height

    def _add(self, y, x, amount):
        if self.rows[y] is None:
            self.rows[y] = [0.0] * self.width
        self.rows[y][x] = max(0.0, min(1.0, self.rows[y][x] + amount))

    def polygon(self, points):
        top = max(0, math.floor(min(y for _, y in points)))
        bottom = min(self.height, math.ceil(max(y for _, y in points)))
        edges = list(zip(points, points[1:] + points[:1]))
        for y in range(top, bottom):
            for row in range(ROWS):
                line = y + (row + 0.5) / ROWS
                cuts = sorted(x0 + (line - y0) * (x1 - x0) / (y1 - y0) for (x0, y0), (x1, y1) in edges if (y0 <= line) != (y1 <= line))
                for left, right in zip(cuts[::2], cuts[1::2]):
                    left, right = max(0.0, left), min(float(self.width), right)
                    for x in range(math.floor(left), math.ceil(right)):
                        self._add(y, x, (min(right, x + 1) - max(left, x)) / ROWS)
        return self

    def disc(self, cx, cy, radius, sign=1):
        for y in range(max(0, math.floor(cy - radius - 1)), min(self.height, math.ceil(cy + radius + 1))):
            for x in range(max(0, math.floor(cx - radius - 1)), min(self.width, math.ceil(cx + radius + 1))):
                cover = radius + 0.5 - math.hypot(x + 0.5 - cx, y + 0.5 - cy)
                if cover > 0:
                    self._add(y, x, sign * min(1.0, cover))
        return self


class Canvas:
    def __init__(self, width, height, tone):
        self.width, self.height = width, height
        self.tones = [[tone(x + 0.5, y + 0.5) for x in range(width)] for y in range(height)]
        self.lamps = {}

    def mask(self):
        return Mask(self.width, self.height)

    def paint(self, mask, tone, opacity=1.0):
        """tone is a number, or a function of (x, y, the tone already there)."""
        for y, row in enumerate(mask.rows):
            if row is None:
                continue
            tones = self.tones[y]
            for x, cover in enumerate(row):
                if cover:
                    new = tone(x + 0.5, y + 0.5, tones[x]) if callable(tone) else tone
                    tones[x] += (new - tones[x]) * cover * opacity

    def shade(self, tone):
        for y, tones in enumerate(self.tones):
            self.tones[y] = [tone(x + 0.5, y + 0.5, old) for x, old in enumerate(tones)]

    def lamp(self, left, top):
        """One lit window of two panes, the only colour off the ramp."""
        for row in range(6):
            for column in (0, 1, 2, 4, 5, 6):
                self.lamps[left + column, top + row] = RAMP_STEPS + LAMP_STEPS - 1 - row // 2

    def text(self, words, font, size, spacing, cx, baseline, tone):
        """Centred on cx. ImageMagick draws the letters."""
        command = ["magick", "-background", "black", "-fill", "white", "-font", font, "-pointsize", str(size), "-kerning", str(spacing)]
        command += [f"label:{words}", "-trim", "+repage", "-colorspace", "Gray", "-depth", "8", "pgm:-"]
        data = subprocess.run(command, check=True, capture_output=True).stdout
        _, size_line, _, pixels = data.split(b"\n", 3)
        width, height = map(int, size_line.split())
        left, top = round(cx - width / 2), round(baseline - height)
        mask = self.mask()
        for i, value in enumerate(pixels):
            if value:
                mask._add(top + i // width, left + i % width, value / 255)
        self.paint(mask, tone)

    def write(self, path):
        noise = random.Random(3)
        palette = [ramp(i / (RAMP_STEPS - 1)) for i in range(RAMP_STEPS)]
        palette += [[round(a + (b - a) * (i + 1) / LAMP_STEPS) for a, b in zip(ramp(0.1), rgb(LAMP))] for i in range(LAMP_STEPS)]
        lines = bytearray()
        for y, tones in enumerate(self.tones):
            lines.append(0)
            for x, tone in enumerate(tones):
                step = math.floor(max(0.0, min(1.0, tone)) * (RAMP_STEPS - 1) + noise.random())
                lines.append(self.lamps.get((x, y), min(RAMP_STEPS - 1, step)))

        def chunk(kind, body):
            return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body))

        header = struct.pack(">IIBBBBB", self.width, self.height, 8, 3, 0, 0, 0)
        body = chunk(b"IHDR", header) + chunk(b"PLTE", bytes(sum(palette, []))) + chunk(b"IDAT", zlib.compress(bytes(lines), 9))
        with open(path, "wb") as out:
            out.write(b"\x89PNG\r\n\x1a\n" + body + chunk(b"IEND", b""))
