#!/usr/bin/env python3
"""Checks tools/p3vita/log-ring.py against the ring's layout as VitaSDK's GCC lays it out (src/platform/vita/log_vita.h):

    python3 tools/p3vita/log_ring_test.py

A tiny ARM object holds a P3VitaLogRing built from the real header; its bytes, filled with a log that has wrapped the ring, go into a gzip'd ELF core
the way a .psp2dmp holds a thread's stack (listed twice, beside another segment). log-ring.py must print exactly the bytes the file did not have, and
with --all the ring's last 128 KiB of the log. Skipped without VitaSDK.
"""
import gzip
import os
import shutil
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[1]

SOURCE = r"""
#include <stddef.h>
#include "log_vita.h"
struct { uint32_t dataOffset, ringOffset, pad[2]; P3VitaLogRing ring; } image = {
    offsetof(P3VitaLogRing, data), 16, {0, 0}, {P3VITA_LOG_RING_MAGIC, P3VITA_LOG_RING_SIZE, 0, 0, 7}};
"""

FAILS = []


def expect(name, got, want):
    if got != want:
        FAILS.append(f"{name}: got {got!r:.120}, want {want!r:.120}")


def core_with(segments):
    """A little-endian ELF32 core: one PT_LOAD per (address, bytes)."""
    phoff = 52
    offset = phoff + 32 * len(segments)
    header = struct.pack("<4sBBBB8xHHIIIIIHHHHHH", b"\x7fELF", 1, 1, 1, 0, 4, 40, 1, 0, phoff, 0, 0, 52, 32, len(segments), 0, 0, 0)
    table, body = b"", b""
    for address, data in segments:
        table += struct.pack("<8I", 1, offset + len(body), address, address, len(data), len(data), 7, 4)
        body += data
    return header + table + body


def run(dump, *extra):
    return subprocess.run([sys.executable, "-I", str(HERE / "log-ring.py"), str(dump), *extra], capture_output=True)


def main():
    vitasdk = os.environ.get("VITASDK", "/usr/local/vitasdk")
    gcc = Path(vitasdk) / "bin" / "arm-vita-eabi-gcc"
    if not gcc.exists():
        print("log_ring_test: skipped (no VitaSDK)")
        return 0
    work = Path(tempfile.mkdtemp(prefix="log_ring_test."))
    try:
        (work / "ring.c").write_text(SOURCE)
        subprocess.run([str(gcc), "-c", "-O2", "-I", str(REPO / "src/platform/vita"), "-o", str(work / "ring.o"), str(work / "ring.c")], check=True)
        subprocess.run([str(Path(vitasdk) / "bin" / "arm-vita-eabi-objcopy"), "-O", "binary", "--only-section=.data", str(work / "ring.o"),
                        str(work / "ring.bin")], check=True)
        image = bytearray((work / "ring.bin").read_bytes())
        data_offset, ring_offset = struct.unpack_from("<II", image, 0)
        expect("the ring's data offset (log-ring.py's HEADER)", data_offset, 32)
        size, = struct.unpack_from("<I", image, ring_offset + 16)
        expect("the ring's size", size, 128 * 1024)

        log = b"".join(b"p3pc pad: port0 buttons 0x%04x line %d\n" % (i & 0xFFFF, i) for i in range(4000))
        appended = len(log)
        pending = appended % size + 3000  # not in the file yet: the last 3000 bytes before the ring's end and all after it
        written = appended - pending
        expect("the unwritten part crosses the ring's end", (written % size) > (appended % size), True)
        struct.pack_into("<II", image, ring_offset + 20, appended, written)
        for count in range(appended - size, appended):
            image[ring_offset + data_offset + count % size] = log[count]
        stack = bytes(4096) + bytes(image[ring_offset:]) + bytes(4096)
        core = core_with([(0x81000000, b"\x00" * 8192), (0x81920000, stack), (0x81920000, stack)])
        (work / "crash.psp2dmp").write_bytes(gzip.compress(core))

        result = run(work / "crash.psp2dmp")
        expect("exit", result.returncode, 0)
        expect("the unwritten bytes", result.stdout, log[written:])
        expect("the summary", result.stderr.decode().strip(),
               f"log-ring: ring at 0x{0x81920000 + 4096:08x}: {appended} bytes logged, {written} written to the file, {pending} not; full 7 times")
        result = run(work / "crash.psp2dmp", "--all")
        expect("--all", result.stdout, log[-size:])

        (work / "none.psp2dmp").write_bytes(gzip.compress(core_with([(0x81000000, b"\x00" * 8192)])))
        expect("a dump with no ring", run(work / "none.psp2dmp").returncode, 1)
    finally:
        shutil.rmtree(work)
    for fail in FAILS:
        print("FAIL", fail)
    print("log_ring_test: %s" % ("FAIL" if FAILS else "ok"))
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
