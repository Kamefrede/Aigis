#!/usr/bin/env python3
"""Checks tools/p3vita/blockprof.py (docs/platform/performance.md "Block counts in Vita3K"):

    python3 tools/p3vita/blockprof_test.py

A tiny ARM object compiled with VitaSDK's GCC and a block-count file written by hand, with known executions: the game thread's caller runs its
call block 10 times a flip and the leaf 20 times (10 from the caller, 10 through a register), another thread runs the leaf too. The window,
the thread pick, exclusive and inclusive counts, calls and call edges must come out as written. Skipped without VitaSDK.
"""
import os
import shutil
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import blockprof  # noqa: E402

SOURCE = r"""
volatile int sink;
__attribute__((noinline)) void leaf(void) { sink++; sink++; }
__attribute__((noinline)) void caller(void) { sink = 1; leaf(); sink = 2; }
__attribute__((noinline)) void p4pc_wait_frame_boundary(void) { sink = 3; }
"""

FAILS = []


def expect(name, got, want):
    if got != want:
        FAILS.append(f"{name}: got {got}, want {want}")


def write_counts(path, blocks, snaps):
    with open(path, "wb") as f:
        written = 0
        for flip, counts in snaps:
            for thread, pc, ins in blocks[written:len(counts)]:
                f.write(b"B" + struct.pack("<IIBI", thread, pc, 0, ins))
            written = len(counts)
            f.write(b"S" + struct.pack("<dII", flip / 30.0, flip, len(counts)) + struct.pack("<%dQ" % len(counts), *counts))
        f.write(b"S\x00")  # a snapshot cut short by a killed run


def main():
    vitasdk = os.environ.get("VITASDK", "/usr/local/vitasdk")
    gcc = shutil.which("arm-vita-eabi-gcc", path=f"{vitasdk}/bin:" + os.environ.get("PATH", ""))
    if not gcc:
        print("blockprof_test: skipped (no VitaSDK)")
        return 0
    os.environ["PATH"] = f"{vitasdk}/bin:" + os.environ.get("PATH", "")
    with tempfile.TemporaryDirectory() as tmp:
        src, obj, counts = Path(tmp, "t.c"), Path(tmp, "t.o"), Path(tmp, "t.bin")
        src.write_text(SOURCE)
        subprocess.run([gcc, "-c", "-marm", "-O1", str(src), "-o", str(obj)], check=True)
        syms = blockprof.Symbols(str(obj))
        start = dict(zip(syms.names, syms.starts))
        insns, order = blockprof.read_disassembly(str(obj), str(counts) + ".objdump")
        func_end = {n: e for n, e in zip(syms.names, syms.ends)}
        in_caller = [a for a in order if start["caller"] <= a < func_end["caller"]]
        bl = next(i for i, a in enumerate(in_caller) if insns[a][0] == "bl")
        leaf_len = len([a for a in order if start["leaf"] <= a < func_end["leaf"]])
        wait_len = len([a for a in order if start["p4pc_wait_frame_boundary"] <= a < func_end["p4pc_wait_frame_boundary"]])
        rest = len(in_caller) - bl - 1
        game, other = 7, 9
        blocks = [
            (game, start["caller"], bl + 1),                # the caller up to its BL
            (game, in_caller[bl + 1], rest),                # the caller after the call
            (game, start["leaf"], leaf_len),
            (game, start["p4pc_wait_frame_boundary"], wait_len),
            (other, start["leaf"], leaf_len),
        ]
        # flips 0, 64, 128: per flip the caller runs 10 times, the leaf 20, the wait once; the other thread's leaf 5 times
        snaps = [(0, [0, 0, 0]), (64, [640, 640, 1280, 64]), (128, [1280, 1280, 2560, 128, 640])]
        write_counts(counts, blocks, snaps)

        got_blocks, got_snaps = blockprof.read_counts(str(counts))
        expect("blocks", len(got_blocks), 5)
        expect("snapshots (the cut one dropped)", [s[1] for s in got_snaps], [0, 64, 128])
        a, b = blockprof.window(got_snaps, 1, 200)
        expect("window", (a[1], b[1]), (64, 128))
        execs = blockprof.executions(got_blocks, a, b)
        expect("executions (a block new in the last snapshot counts from 0)", execs, [640, 640, 1280, 64, 640])
        rows = {r["function"]: r for r in blockprof.profile(got_blocks, execs, game, syms, insns, order)}
        expect("functions of the game thread", sorted(rows), ["caller", "leaf", "p4pc_wait_frame_boundary"])
        expect("leaf exclusive", rows["leaf"]["exclusive"], 1280 * leaf_len)
        expect("leaf calls", rows["leaf"]["calls"], 1280)
        expect("caller exclusive", rows["caller"]["exclusive"], 640 * (bl + 1 + rest))
        expect("edge caller -> leaf", dict(rows["caller"]["callees"]), {"leaf": 640})
        expect("leaf callers", rows["leaf"]["callers"], [("caller", 640)])
        # the leaf has 1280 entries and 640 seen calls: gprof's sharing gives the caller 640 / 1280 of it
        expect("caller inclusive", rows["caller"]["inclusive"], 640 * (bl + 1 + rest) + 640 * leaf_len)
        try:
            blockprof.window(got_snaps, 65, 127)
            FAILS.append("a window with one snapshot did not stop")
        except SystemExit:
            pass
    for f in FAILS:
        print("FAIL", f)
    print("blockprof_test: %s" % ("FAIL" if FAILS else "ok"))
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
