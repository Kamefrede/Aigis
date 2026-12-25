#!/usr/bin/env python3
"""Locals the decomp reads before they are written (the class: uninitialised struct fields and locals that MWCC's stack happens to leave zero).

Retail's stack frames are not cleared, but the code the decomp was written from ran with the stale words the game's own earlier calls left there, and some of them are read: a
`s32 cardError;` that retail finds zero (row 66 of M3: every empty memory-card slot asked "Overwrite the file?"), a callee's out-parameter the callee sometimes leaves alone, a
sprite parent "retail passes the unset s3, which the draw API ignores". On the host the same word is whatever the previous frame's host code left on the i386 stack.

clang's flow analysis (-Wuninitialized, -Wsometimes-uninitialized, -Wconditional-uninitialized, run by tools/p3/abi_facts.py) lists every local with a path from its declaration to a
read that no write dominates. This tool lists them (`--list`) and writes `config/mirror_zero_init.txt` (`--rows`): the mirror step gives each of them a zero initialiser, the
value retail's stack held in the cases that were ever observed and the one that makes the read deterministic in the others. A declaration that already has an initialiser, a
parameter and a variable the analysis cannot place (macro expansions) are reported and left.

    python tools/p3/audit_uninit.py --abi <build>/abi --mirror <build>/gen/decomp [--list] [--rows config/mirror_zero_init.txt]
"""
import argparse
import collections
import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import abi_lib as L  # noqa: E402

NL = chr(10)
FLAGS = ("-Wuninitialized", "-Wsometimes-uninitialized", "-Wconditional-uninitialized")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--abi", required=True)
    ap.add_argument("--decomp", default=None)
    ap.add_argument("--mirror", default="")
    ap.add_argument("--list", action="store_true")
    ap.add_argument("--rows", default="")
    a = ap.parse_args()
    F = L.Facts(a.abi, a.decomp)
    sites = {}
    for d in F.diags:
        if d["flag"] not in FLAGS or "decl" not in d or "/gen/decomp/" not in d["decl"][0]:
            continue
        key = (d["decl"][0], d["decl"][1], d["decl"][2])
        cur = sites.setdefault(key, {"flags": set(), "use": [], "dkind": d.get("dkind"), "name": d.get("dname"), "static": d.get("dstatic"), "insert": d.get("dinsert")})
        cur["flags"].add(d["flag"][2:])
        cur["use"].append((d["file"], d["line"]))
    cnt = collections.Counter()
    for v in sites.values():
        cnt["definite" if "uninitialized" in v["flags"] else "sometimes" if "sometimes-uninitialized" in v["flags"] else "conditional"] += 1
    print("uninit: %d locals are read before a write on some path (%s)" % (len(sites), dict(cnt)))
    rows = {}
    flagged_count = {}
    flagged_count_prev = {}
    skipped = collections.Counter()
    cache = {}
    for (f, line, col), v in sorted(sites.items()):
        if v["static"]:
            skipped["static"] += 1
            continue
        lines = cache.get(f)
        if lines is None:
            lines = cache[f] = Path(f).read_text(encoding="utf-8", errors="surrogateescape", newline="").split(NL)
        text = lines[line - 1]
        name = v["name"] or "?"
        if v["insert"]:
            end = col - 1                      # the note points just behind the declarator
        else:
            m = re.compile(r"" + re.escape(name) + r"").search(text, col - 1)
            if not m or m.start() != col - 1:
                skipped["column"] += 1
                continue
            end = m.end()
            while end < len(text) and text[end] == "[":
                close = text.find("]", end)
                if close < 0:
                    break
                end = close + 1
        rest = text[end:].lstrip()
        if v["dkind"] is None or not rest or rest[0] not in ",;":
            skipped["no type, has an initialiser or is not a plain declarator"] += 1
            continue
        # a divisor is never zeroed: retail reads a register that holds a usable value there, a zero makes inf / NaN on the host and the geometry built from it is
        # silently dropped (sqrtTwo of the two list screens: the Persona list of Shuffle Time vanished). It needs a reviewed value in mirror_fixes_late.txt.
        divided = re.compile(r"/\s*\(?\s*" + re.escape(name) + r"\b")
        uses = [u for u in v["use"] if divided.search(Path(u[0]).read_text(encoding="utf-8", errors="surrogateescape").split(NL)[u[1] - 1])]
        if uses:
            print("uninit: %s:%d `%s` is a divisor: not zeroed, give it a value in config/mirror_fixes_late.txt" % (F.short(f), line, name))
            skipped["a divisor"] += 1
            continue
        init = " = {0}" if v["dkind"] == "agg" else " = 0"
        if chr(9) in text:
            skipped["a tab in the line (rows are tab-separated)"] += 1
            continue
        text = text.rstrip(chr(13))               # some mirror files have CRLF line ends: a CR cannot sit in a one-line row, and the declaration needs no anchor behind it
        new = text[:end] + init + text[end:]
        unit = f.split("/gen/decomp/")[-1]
        prevline = lines[line - 2].rstrip(chr(13)) if line >= 2 else ""
        rows.setdefault((unit, text), (new, name, sorted(v["flags"])[0], prevline))
        flagged_count[(unit, text)] = flagged_count.get((unit, text), 0) + 1
        flagged_count_prev[(unit, prevline, text)] = flagged_count_prev.get((unit, prevline, text), 0) + 1
    print("uninit: %d distinct declaration lines get an initialiser; skipped %s" % (len(rows), dict(skipped)))
    if a.list:
        for (f, line, col), v in sorted(sites.items()):
            print("%s:%d %s %s" % (F.short(f), line, v["name"], "/".join(sorted(v["flags"]))))
    if a.rows:
        mirror = Path(a.mirror)
        out = []
        texts = {}
        bad = ambiguous = 0
        flagged = collections.Counter()     # how many flagged declarations have this (unit, line)
        prev_of = {}
        for (f, line, col), v in sites.items():
            pass
        for (unit, text), (new, name, flag, prevline) in sorted(rows.items()):
            t = texts.get(unit)
            if t is None:
                t = texts[unit] = (mirror / unit).read_text(encoding="utf-8", errors="surrogateescape", newline="")
            # the line alone, when every occurrence in the unit is a flagged local (the same declaration in several functions); else with the line before it
            # (a struct member can look like a local: `u32 count;`), else the declaration is left alone
            old = NL + text
            c = t.count(old)
            want = flagged_count[(unit, text)]
            if c != want:
                old = NL + prevline + NL + text
                new_t = NL + prevline + NL + new
                c = t.count(old)
                want = flagged_count_prev[(unit, prevline, text)]
                if c != want or c < 1:
                    ambiguous += 1
                    continue
            else:
                new_t = NL + new
            texts[unit] = t.replace(old, new_t)
            out.append(chr(9).join([unit, old.replace(NL, chr(92) + "n"), new_t.replace(NL, chr(92) + "n"),
                                    "`%s` is read before it is written on some path (clang -W%s): zero it (docs/p3/bug-classes.md, class uninitialised locals)" % (name, flag)] + ([str(c)] if c != 1 else [])))
        header = ("# Zero initialisers for locals that are read before a write on some path (tools/p3/audit_uninit.py --rows; same row format as mirror_fixes_late.txt, applied after it).\n"
                  "# Retail's stale stack word is what the decomp was written against; the host's is whatever the previous frame left (row 66 of M3: an uninitialised cardError).\n")
        Path(a.rows).write_text(header + NL.join(out) + NL, encoding="utf-8", newline="")
        print("uninit: wrote %d rows to %s (%d declarations left alone: their line also occurs where it is not a flagged local)" % (len(out), a.rows, ambiguous))


if __name__ == "__main__":
    main()
