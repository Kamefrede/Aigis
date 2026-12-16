#!/usr/bin/env python3
"""Reports what tools/build_cache.py did in a build and trims its store (tools/p3vita/build.sh).

    build_cache_trim.py <store> <limit GB> <trace dir>

The store has no size limit of its own: above the limit the least recently used entries (access time) go until it is at 90% of it.
Several builds share the store, so an entry is only removed while its key's lock is free (build_cache.lookup and run_bytes read, and
run_bytes publishes, under that lock); the lock files stay, because a process may already wait on one."""
import collections
import fcntl
import json
import os
from pathlib import Path
import shutil
import sys


def report(trace):
    counts = collections.Counter()
    for path in Path(trace).glob("*.jsonl"):
        for line in path.open(encoding="utf-8"):
            record = json.loads(line)
            outcome = record.get("details", {}).get("cache")
            if outcome in ("hit", "miss"):
                counts[(record["pass"], outcome)] += 1
    kinds = sorted({kind for kind, _ in counts})
    print("build.sh: generated-output cache: " +
          (", ".join(f"{k} {counts[(k, 'hit')]} hit / {counts[(k, 'miss')]} miss" for k in kinds) or "no pass used it"))


def trim(store, limit):
    entries = []
    for entry in (store / "entries").glob("*/*"):
        try:
            size = sum(f.stat().st_size for f in entry.iterdir())
            entries.append((entry.stat().st_atime, size, entry))
        except OSError:
            continue
    total = sum(size for _, size, _ in entries)
    if total <= limit:
        return total
    for _, size, entry in sorted(entries):
        if total <= limit * 0.9:
            break
        # A staging directory (<key>.<random>) is a publish in progress while its key's lock is held, and left over once it is free.
        with (store / "locks" / (entry.name.partition(".")[0] + ".lock")).open("a+b") as lock:
            try:
                fcntl.flock(lock.fileno(), fcntl.LOCK_EX | fcntl.LOCK_NB)
            except BlockingIOError:
                continue
            shutil.rmtree(entry, ignore_errors=True)
            total -= size
    return total


def main():
    store, limit, trace = Path(sys.argv[1]), float(sys.argv[2]) * (1 << 30), sys.argv[3]
    report(trace)
    (store / "locks").mkdir(parents=True, exist_ok=True)
    total = trim(store, limit)
    print(f"build.sh: generated-output cache now {total / (1 << 20):.0f} MB (limit {limit / (1 << 30):.0f} GB, {store})")


if __name__ == "__main__":
    main()
