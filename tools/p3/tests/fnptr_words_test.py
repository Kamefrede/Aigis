#!/usr/bin/env python3
"""Host test for the reviewed data-word exclusions in function_pointer_words (tools/gen_port.py).

Root cause it guards: retail_fnptr_words.txt holds every data word whose value is a code address. Some
gPcLevelStats (0x005dc1e0..0x005dd2dc, 99 rows x 11 {u16 hp, u16 sp}) packed words equal real function
starts (0x5dc220 = 0x002a0050 = Junpei L2 hp 80 sp 42, also btlMainCreateColorWorkPacket). The 32-bit
patch step (src/image.c p4pc_apply_patches) overwrote those words with native function pointers, so lx/w32
read a corrupted gPcLevelStats (Junpei L2 maxHp 999) while l64/w64 read 80. Excluded words must stay raw.

Run: python3 tools/p3/tests/fnptr_words_test.py
"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent.parent
sys.path.insert(0, str(ROOT / "tools"))
sys.path.insert(0, str(ROOT / "tools" / "p3"))
import gen_port  # noqa: E402

TABLE_LO, TABLE_HI = 0x005DC1E0, 0x005DC1E0 + 99 * 11 * 4
FAILS = []


def check(cond, msg):
    if not cond:
        FAILS.append(msg)
        print("FAIL: " + msg)


def main():
    sha, image, rows = gen_port.read_fnptr_words(gen_port.FNPTR_WORDS)
    excludes = gen_port.read_fnptr_word_excludes()
    check(bool(sha) and len(rows) > 10000, "retail_fnptr_words.txt parsed")
    check(len(excludes) == 26, "expected the 26 gPcLevelStats collisions, got %d" % len(excludes))
    raw = {va: value for va, value, in_string in rows if value is not None}
    for va in sorted(excludes):
        check(TABLE_LO <= va < TABLE_HI, "excluded word %08x outside gPcLevelStats [%08x,%08x)" % (va, TABLE_LO, TABLE_HI))
        check(va in raw, "excluded word %08x not in retail_fnptr_words.txt" % va)
        v = raw.get(va, 0)
        hp, sp = v & 0xFFFF, v >> 16
        check(0 < hp < 1000 and 0 < sp < 1000, "excluded word %08x value %08x is not a plausible hp/sp pair" % (va, v))
        off = va - TABLE_LO
        check(off % 4 == 0 and off < 99 * 44 and (off % 44) // 4 < 11, "excluded word %08x not a gPcLevelStats pair word" % va)
    # 0x5dc220 / 0x002a0050 (Junpei level 2, hp 80 sp 42) is the known collision.
    check(raw.get(0x005DC220) == 0x002A0050, "0x5dc220 retail word must be 0x002a0050")
    check(0x005DC220 in excludes, "0x5dc220 must be excluded")
    # No gPcLevelStats word may survive into the patch list.
    starts = set(raw.values())  # every code address in the scan is a possible start for this filter test
    kept = {va for va, value in gen_port.function_pointer_words(rows, starts, excludes)}
    inside = sorted(va for va in kept if TABLE_LO <= va < TABLE_HI)
    check(not inside, "patch list still contains gPcLevelStats words: %s" % ", ".join("%08x" % a for a in inside[:8]))
    want = sum(1 for va, value, in_string in rows if value is not None and va not in excludes)
    check(len(kept) == want, "exclusion changed the patch list by %d, expected %d" % (want - len(kept), len(excludes)))
    # A real callback word outside the table is still a patch: the Movie-registration word from the header check.
    real = [va for va in sorted(raw) if not (TABLE_LO <= va < TABLE_HI)]
    check(bool(real) and real[0] in kept, "real pointer word outside gPcLevelStats was dropped")
    if FAILS:
        print("fnptr_words_test: FAILED (%d)" % len(FAILS))
        return 1
    print("fnptr_words_test: ok (%d excluded gPcLevelStats words, %d raw words, %d kept)" % (len(excludes), len(raw), len(kept)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
