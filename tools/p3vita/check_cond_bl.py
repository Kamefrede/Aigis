#!/usr/bin/env python3
"""Fails when an ARM object, archive or linked ELF holds a conditional `bl` with an R_ARM_JUMP24 relocation (docs/p3/bug-classes.md class 31).

The Vita's loader applies R_ARM_JUMP24 as a plain `b<cond>`: the link is dropped and the callee returns to a stale lr.

usage: check_cond_bl.py OBJDUMP FILE...     prints each site, exits 1 when there is one
"""
import re
import subprocess
import sys

INSN = re.compile(r"^\s*([0-9a-f]+):\s+[0-9a-f]{8}\s+(\S+)")
JUMP24 = re.compile(r"^\s*([0-9a-f]+):\s+R_ARM_JUMP24\s+(\S+)")
CONDITIONAL_BL = re.compile(r"^bl(eq|ne|hs|cs|lo|cc|mi|pl|vs|vc|hi|ls|ge|lt|gt|le)$")


def sites(objdump, path):
    listing = subprocess.run([objdump, "-dr", path], check=True, capture_output=True, text=True).stdout
    member, address, mnemonic = path, None, None
    for line in listing.splitlines():
        if line.endswith(":\tfile format elf32-littlearm"):
            member = line.split(":\tfile format")[0]
        insn = INSN.match(line)
        if insn:
            address, mnemonic = int(insn.group(1), 16), insn.group(2)
            continue
        reloc = JUMP24.match(line)
        if reloc and int(reloc.group(1), 16) == address and CONDITIONAL_BL.match(mnemonic):
            yield f"{member}: {address:08x}: {mnemonic} {reloc.group(2)} (R_ARM_JUMP24)"


def main():
    objdump, paths = sys.argv[1], sys.argv[2:]
    found = [site for path in paths for site in sites(objdump, path)]
    for site in found:
        print(site)
    print(f"check_cond_bl: {len(found)} conditional bl with R_ARM_JUMP24 in {len(paths)} file(s)")
    return 1 if found else 0


if __name__ == "__main__":
    sys.exit(main())
