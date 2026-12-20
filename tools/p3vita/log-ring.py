#!/usr/bin/env python3
"""The last lines of orpheus.log from a Vita crash dump (src/platform/vita/log_vita.h):

    log-ring.py DUMP [--all]

orpheus.log reaches the card through a ring on the stack of the "p3vita log" thread, and a dump (.psp2dmp, gzip or plain) captures every thread's
stack whole. This prints, to stdout, the ring's bytes the file did not have yet when the dump was taken: append them to the collected orpheus.log
for the log up to the crash. The writer may have been writing the first of them when the process died, so the file can end with part of them.
--all prints every byte the ring still holds (its last 128 KiB of the log) instead. One summary line goes to stderr. Exit 1 when the dump holds
no ring (a build before the ring, or a dump without that thread's stack).
"""
import argparse
import gzip
import struct
import sys

MAGIC = b"p3vita log ring\0"
HEADER = struct.Struct("<16sIIII")  # P3VitaLogRing: magic, size, appended, written, fullWaits; data follows


def segments(core):
    """(address, bytes) of each PT_LOAD with file bytes; a dump lists some stacks twice, kept once."""
    if core[:4] != b"\x7fELF" or core[4] != 1 or core[5] != 1:
        raise SystemExit("log-ring: not a 32-bit little-endian ELF core")
    phoff, = struct.unpack_from("<I", core, 28)
    phentsize, phnum = struct.unpack_from("<HH", core, 42)
    seen = set()
    for i in range(phnum):
        kind, offset, vaddr, _, filesz, _, _, _ = struct.unpack_from("<8I", core, phoff + i * phentsize)
        if kind != 1 or filesz == 0 or (vaddr, filesz) in seen:
            continue
        seen.add((vaddr, filesz))
        yield vaddr, core[offset:offset + filesz]


def rings(core):
    for vaddr, data in segments(core):
        at = data.find(MAGIC)
        while at >= 0:
            if at % 4 == 0 and at + HEADER.size <= len(data):
                _, size, appended, written, full_waits = HEADER.unpack_from(data, at)
                body = data[at + HEADER.size:at + HEADER.size + size]
                if size > 0 and len(body) == size:
                    yield vaddr + at, size, appended, written, full_waits, body
            at = data.find(MAGIC, at + 1)


def unwrap(body, size, start, end):
    """The bytes from log count `start` to `end` (counts wrap at 2^32; a byte at count c is at body[c % size])."""
    out = bytearray()
    count = start
    while count != end:
        at = count % size
        take = min(size - at, (end - count) & 0xFFFFFFFF)
        out += body[at:at + take]
        count = (count + take) & 0xFFFFFFFF
    return bytes(out)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("dump")
    parser.add_argument("--all", action="store_true", help="every byte the ring holds, not only the ones the file lacked")
    args = parser.parse_args(argv)
    with open(args.dump, "rb") as f:
        core = f.read()
    if core[:2] == b"\x1f\x8b":
        core = gzip.decompress(core)
    found = list(rings(core))
    if not found:
        print(f"log-ring: no ring in {args.dump}", file=sys.stderr)
        return 1
    if len(found) > 1:
        print(f"log-ring: {len(found)} rings in {args.dump}; the first is printed", file=sys.stderr)
    address, size, appended, written, full_waits, body = found[0]
    pending = (appended - written) & 0xFFFFFFFF
    if pending > size:
        print(f"log-ring: the ring at 0x{address:08x} is inconsistent (appended {appended}, written {written}, size {size})", file=sys.stderr)
        return 1
    held = min(appended, size)
    start = (appended - held) & 0xFFFFFFFF if args.all else written
    print(f"log-ring: ring at 0x{address:08x}: {appended} bytes logged, {written} written to the file, {pending} not; "
          f"full {full_waits} times", file=sys.stderr)
    sys.stdout.buffer.write(unwrap(body, size, start, appended))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
