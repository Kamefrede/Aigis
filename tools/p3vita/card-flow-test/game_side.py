#!/usr/bin/env python3
"""Writes the game's own save code for the host test: h_memcard.c up to the next unit pasted into it, with the build's fixes, and datVerifySaveImage."""
import re
import sys
from pathlib import Path

repo, out = Path(sys.argv[1]), Path(sys.argv[2])
unit = "src/Kernel/h_memcard.c"
text = (repo / "decomp" / unit).read_text(encoding="latin-1").replace("\r\n", "\n")
text = text[: text.index('#include "Kernel/h_malloc.h"')]


def replace(old, new):
    global text
    if text.count(old) != 1:
        sys.exit(f"{unit}: {text.count(old)} places for: {old}")
    text = text.replace(old, new)


for line in (repo / "config/mirror_fixes_late.txt").read_text(encoding="utf-8").splitlines():
    fields = line.split("\t")
    if fields[0] == unit:
        replace(*(field.replace("\\n", "\n") for field in fields[1:3]))
# One object in the game's memory: the length the card reports is read 16 bytes into the entry.
replace("static u8 sMemcardFileInfo[16];", "static u8 sMemcardFileInfo[16 + 68 * 4] __attribute__((aligned(16)));")
replace("static u32 sMemcardEntryInfo[68];", "#define sMemcardEntryInfo ((u32*)(sMemcardFileInfo + 16))")
replace("    RwMalloc((size), (flags))", "    test_alloc((size), (flags))")
replace("    RwFree((memory))", "    test_free((memory))")
text = "extern void* test_alloc(unsigned size, unsigned hint);\nextern void test_free(void* memory);\n" + text
(out / "h_memcard.c").write_text(re.sub(r"\bFUN_(00[0-9a-f]{6})\b(?=\()", r"func_\1", text), encoding="latin-1")

data = (repo / "decomp/src/Main/g_data_2.c").read_text(encoding="latin-1").replace("\r\n", "\n")
verify = re.search(r"^bool datVerifySaveImage\(.*?^}\n", data, re.S | re.M)
(out / "verify.c").write_text(
    "#include <stdbool.h>\n#include <string.h>\ntypedef unsigned u32;\ntypedef int s32;\ntypedef unsigned char u8;\n" + verify.group(0), encoding="latin-1")
