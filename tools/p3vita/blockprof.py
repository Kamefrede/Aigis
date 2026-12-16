#!/usr/bin/env python3
"""Every guest instruction a thread runs, by function, from Vita3K's block counts (docs/platform/performance.md "Block counts in Vita3K").

    blockprof.py COUNTS.bin ELF FIRST_FLIP LAST_FLIP [--thread ID] [--json OUT.json] [--top N] [--lines FUNCTION]

COUNTS.bin is what Vita3K with tools/p3vita/vita3k-block-counts.patch writes to VITA3K_BLOCK_COUNTS: one 'B' record per JIT block
(thread, pc, Thumb flag, guest instructions) and one 'S' snapshot (seconds, flip, every block's executions so far) each time the game's
flip counter passes a multiple of VITA3K_BLOCK_COUNTS_EVERY. The window runs from the first snapshot at or after FIRST_FLIP to the last
at or before LAST_FLIP. A block's instructions are its guest instructions times its executions in the window.

The thread is the one that ran p4pc_wait_frame_boundary (the game thread) unless --thread names one. Functions come from the ELF's
symbols (nm -S). Call edges come from the last instruction of each block (objdump -d): a BL or BLX to an address, or a B to another
function's start (a tail call). Inclusive counts are gprof's: a callee's inclusive count goes to its callers in proportion to their
calls, a recursion is one node, and calls through a register count as <indirect>. --lines prints one function's instructions per
source line (addr2line of each block's start).
"""
import argparse
import bisect
import collections
import json
import os
import re
import struct
import subprocess

NM = "arm-vita-eabi-nm"
OBJDUMP = "arm-vita-eabi-objdump"
ADDR2LINE = "arm-vita-eabi-addr2line"
FLIP_FUNCTION = "p4pc_wait_frame_boundary"


def read_counts(path):
    """[(thread, pc, thumb, instructions)], [(seconds, flip, counts)]; a record cut short at the end (a run that was killed) is dropped."""
    with open(path, "rb") as f:
        data = f.read()
    blocks, snaps = [], []
    i = 0
    while i < len(data):
        tag = data[i:i + 1]
        if tag == b"B":
            if i + 14 > len(data):
                break
            blocks.append(struct.unpack_from("<IIBI", data, i + 1))
            i += 14
        elif tag == b"S":
            if i + 17 > len(data):
                break
            seconds, flip, count = struct.unpack_from("<dII", data, i + 1)
            end = i + 17 + 8 * count
            if end > len(data):
                break
            snaps.append((seconds, flip, struct.unpack_from("<%dQ" % count, data, i + 17)))
            i = end
        else:
            raise SystemExit("%s: bad record %r at byte %d" % (path, tag, i))
    return blocks, snaps


def window(snaps, first, last):
    inside = [s for s in snaps if first <= s[1] <= last]
    if len(inside) < 2:
        raise SystemExit("fewer than two snapshots between flips %d and %d (snapshots at flips %s)" % (first, last, [s[1] for s in snaps]))
    return inside[0], inside[-1]


def executions(blocks, a, b):
    """Each block's executions between snapshots a and b."""
    out = []
    for i in range(len(b[2])):
        out.append(b[2][i] - (a[2][i] if i < len(a[2]) else 0))
    return out


class Symbols:
    def __init__(self, elf):
        text = subprocess.run([NM, "-S", "-n", "--defined-only", elf], capture_output=True, text=True, check=True).stdout
        self.starts, self.names, self.ends = [], [], []
        for line in text.splitlines():
            parts = line.split()
            if len(parts) == 4:
                addr, size, kind, name = parts[0], int(parts[1], 16), parts[2], parts[3]
            elif len(parts) == 3:
                addr, kind, name = parts
                size = 0
            else:
                continue
            if kind not in "tTwW" or name.startswith("$"):
                continue
            start = int(addr, 16) & ~1
            if self.starts and self.starts[-1] == start:
                continue
            self.starts.append(start)
            self.names.append(name)
            self.ends.append(start + size)

    def find(self, pc):
        """(name, start) of the function holding pc; an address past a sized function's end is '?ADDR'."""
        k = bisect.bisect_right(self.starts, pc) - 1
        if k < 0 or (self.ends[k] > self.starts[k] and pc >= self.ends[k]):
            return "?%x" % pc, None
        return self.names[k], self.starts[k]


INSN = re.compile(r"^\s*([0-9a-f]+):\s+(?:[0-9a-f]{4,8}\s+)+\s*(\S+)\s*(.*)$")
BRANCH = re.compile(r"^(bl|blx|b)(?:eq|ne|cs|hs|cc|lo|mi|pl|vs|vc|hi|ls|ge|lt|gt|le|al)?(?:\.w|\.n)?$")


def read_disassembly(elf, cache):
    """address -> (mnemonic, operands) and the sorted addresses, from objdump -d; the listing is kept in `cache` while it is newer than the ELF."""
    if not os.path.exists(cache) or os.path.getmtime(cache) < os.path.getmtime(elf):
        with open(cache + ".tmp", "w") as f:
            subprocess.run([OBJDUMP, "-d", elf], stdout=f, check=True)
        os.replace(cache + ".tmp", cache)
    insns = {}
    with open(cache) as f:
        for line in f:
            m = INSN.match(line)
            if m:
                insns[int(m.group(1), 16)] = (m.group(2), m.group(3))
    return insns, sorted(insns)


def call_of(insns, order, pc, count):
    """(kind, target) of a block's last instruction when it is a branch: kind is bl, blx or b, target None for a register."""
    k = min(bisect.bisect_left(order, pc) + count - 1, len(order) - 1)
    insn = insns.get(order[k]) if order else None
    if not insn:
        return None, None
    m = BRANCH.match(insn[0])
    if not m:
        return None, None
    t = re.match(r"([0-9a-f]+)\b", insn[1])
    return m.group(1), int(t.group(1), 16) if t else None


def components(nodes, edges):
    """Tarjan's strongly connected components: node -> component number, numbered callees first."""
    index, low, onstack, stack, comp = {}, {}, set(), [], {}
    for root in nodes:
        if root in index:
            continue
        index[root] = low[root] = len(index)
        stack.append(root)
        onstack.add(root)
        work = [(root, iter(edges.get(root, ())))]
        while work:
            v, it = work[-1]
            pushed = False
            for w in it:
                if w not in index:
                    index[w] = low[w] = len(index)
                    stack.append(w)
                    onstack.add(w)
                    work.append((w, iter(edges.get(w, ()))))
                    pushed = True
                    break
                if w in onstack:
                    low[v] = min(low[v], index[w])
            if pushed:
                continue
            work.pop()
            if work:
                low[work[-1][0]] = min(low[work[-1][0]], low[v])
            if low[v] == index[v]:
                n = len(set(comp.values()))
                while True:
                    w = stack.pop()
                    onstack.discard(w)
                    comp[w] = n
                    if w == v:
                        break
    return comp


def profile(blocks, execs, thread, syms, insns, order):
    """Per function of the thread: exclusive instructions, entries, call edges and gprof inclusive instructions, all over the window."""
    exclusive, entries = collections.Counter(), collections.Counter()
    edges = collections.defaultdict(collections.Counter)
    starts = {}
    for (t, pc, _thumb, count), n in zip(blocks, execs):
        if t != thread or n <= 0:
            continue
        name, start = syms.find(pc)
        starts[name] = start
        exclusive[name] += n * count
        if start == pc:
            entries[name] += n
        kind, target = call_of(insns, order, pc, count)
        if kind is None:
            continue
        if target is None:
            if kind != "b":
                edges[name]["<indirect>"] += n
            continue
        callee, cstart = syms.find(target)
        if kind == "b" and (cstart != target or callee == name):
            continue
        edges[name][callee] += n

    graph = {f: [g for g in edges.get(f, ()) if g in exclusive] for f in exclusive}
    comp = components(list(exclusive), graph)
    members = collections.defaultdict(list)
    for f, c in comp.items():
        members[c].append(f)
    incl = {}
    calls = {}
    for c in sorted(members):
        own = sum(exclusive[f] for f in members[c])
        shared = 0.0
        for f in members[c]:
            for g, n in edges.get(f, {}).items():
                if g in comp and comp[g] != c:
                    shared += incl[comp[g]] * min(n / max(calls[comp[g]], 1), 1.0)
        incl[c] = own + shared
        calls[c] = sum(max(entries[f], sum(out[f] for x, out in edges.items() if comp.get(x) != c)) for f in members[c])
    return [{
        "function": f,
        "start": starts[f],
        "exclusive": exclusive[f],
        "inclusive": incl[comp[f]],
        "calls": entries[f],
        "recursive_group": len(members[comp[f]]) if len(members[comp[f]]) > 1 else 0,
        "callers": sorted(((c, out[f]) for c, out in edges.items() if f in out), key=lambda x: -x[1])[:6],
        "callees": edges.get(f, collections.Counter()).most_common(10),
    } for f in exclusive]


def print_lines(blocks, execs, thread, syms, elf, function, flips):
    per = collections.Counter()
    for (t, pc, _thumb, count), n in zip(blocks, execs):
        if t == thread and n > 0 and syms.find(pc)[0] == function:
            per[pc] += n * count
    pcs = sorted(per, key=lambda p: -per[p])
    where = subprocess.run([ADDR2LINE, "-e", elf] + ["%x" % p for p in pcs], capture_output=True, text=True).stdout.splitlines()
    by_line = collections.Counter()
    for p, w in zip(pcs, where):
        by_line[w.split("/")[-1].split(" ")[0]] += per[p]
    total = sum(per.values())
    print("%s: %.1f thousand instructions per flip, by source line" % (function, total / flips / 1e3))
    for line, n in by_line.most_common(40):
        print("%9.1f %5.1f%%  %s" % (n / flips / 1e3, 100 * n / total, line))


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("counts")
    ap.add_argument("elf")
    ap.add_argument("first", type=int)
    ap.add_argument("last", type=int)
    ap.add_argument("--thread", type=int)
    ap.add_argument("--json")
    ap.add_argument("--top", type=int, default=60)
    ap.add_argument("--lines")
    args = ap.parse_args()

    blocks, snaps = read_counts(args.counts)
    a, b = window(snaps, args.first, args.last)
    flips = b[1] - a[1]
    execs = executions(blocks, a, b)
    blocks = blocks[:len(execs)]
    per_thread = collections.Counter()
    for (t, _pc, _thumb, count), n in zip(blocks, execs):
        per_thread[t] += n * count
    syms = Symbols(args.elf)
    thread = args.thread
    if thread is None:
        flippers = collections.Counter(t for t, pc, _thumb, _count in blocks if syms.find(pc)[0] == FLIP_FUNCTION)
        if not flippers:
            raise SystemExit("no thread ran %s: name one with --thread" % FLIP_FUNCTION)
        thread = flippers.most_common(1)[0][0]
    total = per_thread[thread]
    print("window: flips %d-%d (%d flips, %.1f s); millions of guest instructions per flip by thread: %s" % (
        a[1], b[1], flips, b[0] - a[0], ", ".join("%d %.2f" % (t, n / flips / 1e6) for t, n in per_thread.most_common(6))))
    print("thread %d: %.3f M per flip" % (thread, total / flips / 1e6))
    if args.lines:
        print_lines(blocks, execs, thread, syms, args.elf, args.lines, flips)
        return

    insns, order = read_disassembly(args.elf, args.counts + ".objdump")
    rows = profile(blocks, execs, thread, syms, insns, order)
    rows.sort(key=lambda r: -r["exclusive"])
    print("\nexclusive, thousands per flip: self, share, running share, function, calls per flip, inclusive")
    running = 0
    for r in rows[:args.top]:
        running += r["exclusive"]
        print("%9.1f %5.1f%% %5.1f%%  %-44s calls %8.1f  incl %9.1f" % (r["exclusive"] / flips / 1e3, 100 * r["exclusive"] / total, 100 * running / total,
                                                                    r["function"], r["calls"] / flips, r["inclusive"] / flips / 1e3))
    print("\ninclusive (gprof's sharing), thousands per flip: inclusive, share, function, self, calls per flip")
    for r in sorted(rows, key=lambda r: -r["inclusive"])[:args.top]:
        print("%9.1f %5.1f%%  %-44s self %9.1f  calls %8.1f%s" % (r["inclusive"] / flips / 1e3, 100 * r["inclusive"] / total, r["function"],
                                                                r["exclusive"] / flips / 1e3, r["calls"] / flips,
                                                                "  (recursion of %d)" % r["recursive_group"] if r["recursive_group"] else ""))
    if args.json:
        def per_flip(pairs):
            return [(name, n / flips) for name, n in pairs]
        with open(args.json, "w") as f:
            json.dump({"flips": [a[1], b[1]], "thread": thread, "per_flip": total / flips,
                       "threads": {str(t): n / flips for t, n in per_thread.items()},
                       "functions": [{"function": r["function"], "exclusive_per_flip": r["exclusive"] / flips, "inclusive_per_flip": r["inclusive"] / flips,
                                      "calls_per_flip": r["calls"] / flips, "recursive_group": r["recursive_group"],
                                      "callers": per_flip(r["callers"]), "callees": per_flip(r["callees"])} for r in rows]}, f, indent=1)


if __name__ == "__main__":
    main()
