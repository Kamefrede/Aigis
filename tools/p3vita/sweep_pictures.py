"""Measures of the difference between two pictures of a game, for sweep-rank.py and sweep-rank-scenes.py. Colours are 0 to 255."""
import collections, subprocess

WIDTH, HEIGHT = 120, 68      # cells
SMALL = 4                    # cells of the first, coarse comparison
TILE = 8                     # cells


def load(paths):
    """Each picture as three planes of WIDTH x HEIGHT cells."""
    raw = subprocess.run(["magick", *paths, "-filter", "Box", "-resize", f"{WIDTH}x{HEIGHT}!", "-depth", "8", "rgb:-"], capture_output=True, check=True).stdout
    size = 3 * WIDTH * HEIGHT
    return [[raw[i + c:i + size:3] for c in range(3)] for i in range(0, len(raw), size)]


def level(planes):
    return sum(sum(p) for p in planes) / (3 * WIDTH * HEIGHT)


def shift(planes, by):
    table = bytes(min(255, max(0, v + by)) for v in range(256))
    return [p.translate(table) for p in planes]


def coarse(planes):
    out = []
    for p in planes:
        for y in range(0, HEIGHT - SMALL + 1, SMALL):
            rows = [p[(y + k) * WIDTH:(y + k + 1) * WIDTH] for k in range(SMALL)]
            out += [sum(sum(r[x:x + SMALL]) for r in rows) / SMALL ** 2 for x in range(0, WIDTH, SMALL)]
    return out


def ranges(planes, across=1):
    """The lowest and highest value around each cell: `across` cells to each side, one cell up and down."""
    out = []
    for p in planes:
        for pick in (min, max):
            wide = bytearray()
            for y in range(HEIGHT):
                r = p[y * WIDTH:(y + 1) * WIDTH]
                for _ in range(across):
                    r = bytes(map(pick, r, r[:1] + r[:-1], r[1:] + r[-1:]))
                wide += r
            up, down = wide[:WIDTH] + wide[:-WIDTH], wide[WIDTH:] + wide[-WIDTH:]
            out.append(bytes(map(pick, wide, up, down)))
    return [(out[i], out[i + 1]) for i in (0, 2, 4)]


def tiles(planes, other, weights=None):
    """{(tile x, tile y): mean distance of its cells to the other picture's ranges}, each cell times its weight"""
    total = [0] * (WIDTH * HEIGHT)
    for p, (low, high) in zip(planes, other):
        total = [t + (l - v if v < l else v - h if v > h else 0) for t, v, l, h in zip(total, p, low, high)]
    if weights:
        total = [t * w for t, w in zip(total, weights)]
    out = {}
    for ty in range(0, HEIGHT, TILE):
        lines = [total[y * WIDTH:(y + 1) * WIDTH] for y in range(ty, min(ty + TILE, HEIGHT))]
        for tx in range(0, WIDTH, TILE):
            out[tx // TILE, ty // TILE] = sum(sum(line[tx:tx + TILE]) for line in lines) / (3 * TILE * len(lines))
    return out


def palette(pictures):
    counts = collections.Counter()
    for planes in pictures:
        counts.update(zip(*(p.translate(bytes(v >> 5 for v in range(256))) for p in planes)))
    total = sum(counts.values())
    return {colour: n / total for colour, n in counts.items()}


def palette_difference(a, b):
    """The share of colours that the other side has neither in the same bin nor in one beside it."""
    def lone(x, y):
        near = lambda c: sum(y.get((c[0] + i, c[1] + j, c[2] + k), 0) for i in (-1, 0, 1) for j in (-1, 0, 1) for k in (-1, 0, 1))
        return sum(max(0, n - 2 * near(c)) for c, n in x.items())
    return max(lone(a, b), lone(b, a))
