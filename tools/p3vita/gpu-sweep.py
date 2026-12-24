#!/usr/bin/env python3
"""The replay bench's draw sweep (gxm.c p3gxm_bench, `bench upto-N:` lines) against gpu-model.py's per-draw prediction, per group of draws.

    gpu-sweep.py stops CAPTURE [--max N]       the sweep's stops for bench.txt, one line: every group boundary, then the costliest
                                               intervals (by the model) halved until N stops (default 64)
    gpu-sweep.py table CAPTURE BENCH_LOG       per group: measured ms (the GPU time of the frame up to the group's last draw, less up to
                                               its first) against the model's, and the whole frame's
    gpu-sweep.py floats CAPTURE                the instructions the frame's fragments take more with every program in floats (the bench's
                                               queued-floats) than in the shipped halves, in millions, by HALF_INSTRUCTIONS and the
                                               fragments the model shades

A stop N draws the frame as it ships up to draw N (fused, the haze group at its size), so measured(N) - measured(M) is the GPU time of
draws M..N-1 there. The model's time of a draw is its passes' (gpu-model.py cost); a pass of no draw of the capture (a DATE seed, a
stencil mark, the haze composite) counts with the next draw of its target, the last ones with the draw before. A target's scene cost
counts at stop 0, the haze target's with the haze group's first draw.

A group is a run of draws of one kind: a target scene's draws, clears, meshes, fused stamp and layer pairs, or Im2D/Im3D draws of one
texture; the cheapest neighbouring pair (by the model) is merged until 16 are left. Stops follow gxm.c sweep_stop: never inside the haze
group, never between a fused pair's stamp and layer.
"""
import argparse
import importlib.util
import re
import sys
from pathlib import Path

spec = importlib.util.spec_from_file_location("gpu_model", Path(__file__).with_name("gpu-model.py"))
gm = importlib.util.module_from_spec(spec)
spec.loader.exec_module(gm)

MAX_GROUPS = 16


def model(path):
    """(the capture, per draw index its model ms, per draw index the target-scene ms counted with it, the haze group (first, end) or
    None, the model's whole-frame ms)."""
    cap = gm.Capture(path)
    for n, d in enumerate(d for d in cap.recorded if not d.culled):
        d.index = n
    cap, passes, c = gm.predict(cap, "main", dict(gm.PARAMS), 2, gm.MAIN_FUSE, gm.MAIN_HAZE)
    count = len(cap.draws)
    segments = gm.find_haze(cap, gm.MAIN_HAZE)
    fused = None if segments else gm.find_fused_haze(cap)
    group = (segments[0].members[0], segments[-1].members[-1] + 1) if segments else fused[:2] if fused else None
    ms, base = [0.0] * (count + 1), [0.0] * (count + 1)
    for t, (vert, frag, rows) in c.items():
        owners = [getattr(r[3].draw, "index", None) for r in rows]
        upcoming = None
        for k in range(len(rows) - 1, -1, -1):
            upcoming = owners[k] if owners[k] is not None else upcoming
            owners[k] = upcoming
        last = 0
        for k, row in enumerate(rows):
            owner = owners[k] if owners[k] is not None else last
            last = owner
            ms[owner] += row[0]
        scene = vert + frag - sum(r[0] for r in rows)
        base[group[0] if t == gm.HAZE and group else 0] += scene
    total = sum(ms) + sum(base)
    return cap, ms, base, group, total


def legal(stop, cap, group):
    """gxm.c sweep_stop."""
    draws = cap.draws
    stop = min(stop, len(draws))
    if group and group[0] < stop < group[1]:
        return group[1]
    if 0 < stop < len(draws) and draws[stop - 1].fused and draws[stop - 1].mask_alpha and draws[stop].fused:
        return stop - 1
    return stop


def category(d):
    if d.target != 0:
        return f"target {d.target}"
    if d.kind == gm.CLEAR:
        return "clears"
    if d.kind == gm.MESH:
        return "meshes"
    if d.fused:
        return f"fused pairs {d.texture}"
    return f"{d.kind} {d.texture if d.textured else 'untextured'}"


def groups(cap, ms, base, group):
    """[(first, end, label)], merged to MAX_GROUPS, every boundary a legal stop."""
    cost = [m + b for m, b in zip(ms, base)]
    runs = []
    for n, d in enumerate(cap.draws):
        name = "haze group" if group and group[0] <= n < group[1] else category(d)
        if runs and (runs[-1][2] == [name] or not runs[-1][1] == legal(runs[-1][1], cap, group)):
            runs[-1][1] = n + 1
            continue
        runs.append([n, n + 1, [name]])
    weight = lambda r: sum(cost[r[0]:r[1]])
    while len(runs) > MAX_GROUPS:
        k = min(range(len(runs) - 1), key=lambda k: weight(runs[k]) + weight(runs[k + 1]))
        a, b = runs[k], runs.pop(k + 1)
        names = sorted(set(a[2] + b[2]), key=lambda name: -sum(cost[n] for n in range(a[0], b[1]) if name in (category(cap.draws[n]), "haze group")))
        runs[k] = [a[0], b[1], names]
    return [(a, b, ", ".join(names[:2]) + (", ..." if len(names) > 2 else "")) for a, b, names in runs]


def stops(path, most):
    cap, ms, base, group, _ = model(path)
    cost = [m + b for m, b in zip(ms, base)]
    marks = {0, len(cap.draws)}
    for a, b, _ in groups(cap, ms, base, group):
        marks |= {a, b}
    whole = set()
    while len(marks) < most:
        ordered = sorted(marks)
        spans = [(sum(cost[a:b]), a, b) for a, b in zip(ordered, ordered[1:]) if (a, b) not in whole]
        if not spans:
            break
        _, a, b = max(spans)
        middle = legal((a + b) // 2, cap, group)
        if middle in (a, b):
            whole.add((a, b))
            continue
        marks.add(middle)
    return sorted(marks)


def measured(log):
    """{stop: gpu ms}, the full frame's gpu ms (`full` and `full-again`, the bench's control for drift), the bench's draw count."""
    got, full, draws = {}, [], None
    for line in Path(log).read_text(errors="replace").splitlines():
        m = re.match(r"bench (upto-(\d+)|full|full-again): .* gpu ([\d.]+)/", line)
        if m and m[2]:
            got[int(m[2])] = float(m[3])
        elif m:
            full.append(float(m[3]))
        m = re.match(r"p3replay: bench \S+: (\d+) draws", line)
        if m:
            draws = int(m[1])
    return got, full, draws


def table(path, log):
    cap, ms, base, group, total = model(path)
    got, full, draws = measured(log)
    cum = lambda stop: sum(ms[:stop]) + base[0] + sum(base[1:stop])
    print(f"{Path(path).name}: model at main (fuse {gm.MAIN_FUSE}, haze 1/{gm.MAIN_HAZE}), {len(cap.draws)} draws; "
          f"{Path(log).name}: {draws if draws is not None else '?'} draws, {len(got)} sweep stops")
    if draws is not None and draws != len(cap.draws):
        print(f"  WARNING: the bench drew {draws} draws and the model {len(cap.draws)}: draw indices do not line up")
    if not got:
        print("  MISSING: no `bench upto-N:` lines in the log")
        return 1
    fmt = lambda v: f"{v:7.2f}" if v is not None else "MISSING"
    print(f"  {'draws':>9}  {'measured':>8}  {'model':>7}  {'meas/model':>10}  group")
    gaps = []
    for a, b, label in [(0, 0, "scene setup (stop 0)")] + groups(cap, ms, base, group):
        mod = cum(0) if b == 0 else cum(b) - cum(a)
        have = b in got and (b == 0 or a in got)
        meas = (got[0] if b == 0 else got[b] - got[a]) if have else None
        if meas is not None:
            gaps.append((meas - mod, f"{a}-{b - 1}" if b else "-", label))
        ratio = f"{meas / mod:10.2f}" if meas is not None and mod > 0.05 else " " * 10
        print(f"  {f'{a}-{b - 1}' if b else '-':>9}  {fmt(meas):>8}  {mod:7.2f}  {ratio}  {label}")
    end = len(cap.draws)
    sweep_full = got.get(end, sum(full) / len(full) if full else None)  # the frame whole, where the draw indices do not line up
    print(f"  {'all':>9}  {fmt(sweep_full):>8}  {total:7.2f}  {'' if sweep_full is None else f'{sweep_full / total:10.2f}'}  "
          f"whole frame (upto-{end}); bench full and full-again {' and '.join(f'{v:.2f}' for v in full) or 'MISSING'} ms")
    gaps.sort(reverse=True)
    print("  largest gaps (measured - model): " + "; ".join(f"draws {span} {label} {gap:+.2f} ms" for gap, span, label in gaps[:3]))
    if sweep_full is not None and full and all(abs(sweep_full - v) > 0.05 * v for v in full):
        print(f"  WARNING: upto-{end} differs from full and full-again by over 5%: the sweep may not draw the frame as it ships")
    print("  fine steps (stop: measured cumulative, model cumulative):")
    print("   " + "; ".join(f"{s}: {got[s]:.2f} {cum(s):.2f}" for s in sorted(got)))
    return 0


# From the GXPs, in halves and in floats (2b75411). gxm.c FP_FOG_ADDED with an alpha test; without one it is in halves in both.
FOG_ADDED_TESTED_INSTRUCTIONS = (6, 7)
TWICE_INSTRUCTIONS = (5, 6)  # gxm.c kTwiceSource


def more_in_floats(p):
    """The instructions a fragment of a pass takes more in floats. The layers blended Cd - Cs * As are in floats as shipped."""
    if p.program == "fp" and p.blend == 4 and p.draw.kind == gm.IM3D:
        return 0
    if p.program == "fog-added":
        halves, floats = FOG_ADDED_TESTED_INSTRUCTIONS if p.features[1] else (0, 0)
    elif p.program == "twice":
        halves, floats = TWICE_INSTRUCTIONS
    else:
        table = gm.HALF_INSTRUCTIONS.get("fused-raw" if p.program == "flash" else p.program, {})
        halves, floats = table.get(tuple(map(bool, p.features or ())), (0, 0))
    return floats - halves


def floats(path):
    _, passes, _ = gm.predict(path, "main", dict(gm.PARAMS), 2, gm.MAIN_FUSE, gm.MAIN_HAZE)
    more = sum(p.shaded * more_in_floats(p) for plist in passes.values() for p in plist)
    print(f"in floats: {more / 1e6:.3f} M instructions more")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="mode", required=True)
    s = sub.add_parser("stops")
    s.add_argument("capture")
    s.add_argument("--max", type=int, default=64)
    t = sub.add_parser("table")
    t.add_argument("capture")
    t.add_argument("log")
    f = sub.add_parser("floats")
    f.add_argument("capture")
    a = ap.parse_args()
    if a.mode == "floats":
        floats(a.capture)
        return 0
    if a.mode == "stops":
        print(" ".join(str(s) for s in stops(a.capture, a.max)))
        return 0
    return table(a.capture, a.log)


if __name__ == "__main__":
    sys.exit(main())
