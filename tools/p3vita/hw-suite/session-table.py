#!/usr/bin/env python3
"""Prints one row per hardware run of prototype-session.sh, from each run's orpheus.log and outcome (only the lines after the route's
`measure`, `p4diag: window restarted`; a log without that line is read whole).

    session-table.py RUN_DIR...       each RUN_DIR named SCENE-ROUTE, as prototype-session.sh makes them

frame ms: the game's flip time (p4diag: perf): mean over all flips, the worst window's p95, the worst flip. 30 fps holds when the worst
window's p95 is at most 33.3 ms. game: the game thread's CPU ms per flip (the cpu_ms of its pmu lines, p3vita: pmu thread=game, over
the flips of the same windows) and its cycles per instruction (CPI) from the clean pmu spans; the clean spans cover only part of the
thread's time, so their counts per flip would read low. render, gpu, gpuperiod: the render thread's work per frame, the GPU time of
the main scene and the GPU's frame-to-frame period (p3gxm: perf, P3VITA_DIAG=gpu): mean / p95 / max, the p95 and max being the worst
window's. late: the flips that came more than two vblanks after the flip before, summed.
"""
import re
import sys
from pathlib import Path

PERF = re.compile(r'p4diag: perf t=\d+s area="[^"]*" fps=[\d.]+ n=(\d+) avg=([\d.]+)ms p50=\d+ p95=(\d+) p99=\d+ max=([\d.]+)ms')
PMU = re.compile(r'p3vita: pmu t=\d+s .*thread=game .*cpu_ms=([\d.]+) .*cycles=(\d+) ev68=(\d+)')
GXM = re.compile(r'p3gxm: perf frames=\S+ stamped=(\d+) .*')


def stat(line, key):
    m = re.search(rf' {key}=([\d.]+)/([\d.]+)/([\d.]+)ms', line)
    return tuple(map(float, m.groups())) if m else None


def merge(rows):
    """(weight, (mean, p95, max)) rows to one weighted mean, the worst p95 and max."""
    rows = [(w, s) for w, s in rows if s and w]
    total = sum(w for w, _ in rows)
    if not total:
        return "-"
    mean = sum(w * s[0] for w, s in rows) / total
    return f"{mean:.1f}/{max(s[1] for _, s in rows):.1f}/{max(s[2] for _, s in rows):.1f}"


def row(run):
    outcome = (run / "outcome").read_text().strip() if (run / "outcome").exists() else "missing"
    log = (run / "orpheus.log").read_text(errors="replace").splitlines() if (run / "orpheus.log").exists() else []
    start = next((i for i, l in enumerate(log) if l.startswith("p4diag: window restarted")), 0)
    flips = wall = 0
    p95 = worst = 0.0
    cpu_ms = 0.0
    cycles = instructions = 0
    render, gpu, gpu_period = [], [], []
    late = 0
    for line in log[start:]:
        if m := PERF.search(line):
            n = int(m[1])
            flips += n
            wall += n * float(m[2])
            p95 = max(p95, float(m[3]))
            worst = max(worst, float(m[4]))
        elif m := PMU.search(line):
            cpu_ms += float(m[1])
            cycles += int(m[2])
            instructions += int(m[3])
        elif m := GXM.search(line):
            render.append((150, stat(line, "render")))
            gpu.append((int(m[1]), stat(line, "gpu")))
            gpu_period.append((int(m[1]), stat(line, "gpuperiod")))
            late += int(n[1]) if (n := re.search(r' late=(\d+)', line)) else 0
    scene, _, route = run.name.partition("-")
    frame = f"{wall / flips:.1f}/{p95:.0f}/{worst:.0f}" if flips else "-"
    holds = ("yes" if p95 <= 33.3 else "no") if flips else "-"
    game = f"{cpu_ms / flips:.1f} {cycles / instructions:.2f}" if flips and instructions else "-"
    return [scene, route, outcome, str(flips), frame, holds, game, merge(render), merge(gpu), merge(gpu_period), str(late)]


def main():
    if len(sys.argv) < 2:
        print(__doc__, file=sys.stderr)
        return 2
    head = ["scene", "route", "outcome", "flips", "frame ms mean/p95/max", "30fps", "game ms/flip CPI", "render ms", "gpu ms", "gpuperiod ms", "late"]
    rows = [head] + [row(Path(r)) for r in sys.argv[1:]]
    widths = [max(len(r[i]) for r in rows) for i in range(len(head))]
    for r in rows:
        print("  ".join(c.ljust(w) for c, w in zip(r, widths)).rstrip())
    return 0


if __name__ == "__main__":
    sys.exit(main())
