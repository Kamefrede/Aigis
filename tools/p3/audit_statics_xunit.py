#!/usr/bin/env python3
"""Every file-local static whose retail word is touched by another unit (the doubled-object class of rows 43, 62, 75, 83, 85 of docs/p3/M3-REPORT.md, bug-classes.md 14).

audit_statics.py lists a static only when a function the port does NOT compile from C (an override, a library function) touches the same retail word, and the `NEVER` list is
the statics that are read and never written. A static that is **written** by its own unit and also read or written by *another C unit through its retail name* (`D_007ce160`,
`gCampResources`, a symbol list entry) is the same defect and was invisible to both: the other unit's name is placed at the address by the tables step, the static has storage
of its own. This tool is exhaustive over the retail executable:

  1. for every function of the executable, the data words it touches (`lui`/`addiu`/`ori`/gp-relative, as abi_lib.data_refs) and how: R (a load), W (a store), P (the address is
     formed: passed on, indexed, or the base of an access this linear walk cannot follow);
  2. for every mutable file-scope (or function-local) static of the mirror that no config row places and that has storage (size > 0), the C functions that reference it and are
     compiled (not stripped, no override): the static's retail word is in the **intersection** of the words those functions touch, minus the words they reach under another
     name (a placed symbol they reference), the engine block, `_gp` and read-only data forms (`lui/addiu` of a float constant: an address only read by `lwc1` and also formed
     by any other function of the executable is kept; the filter is by evidence, see the code);
  3. a candidate word touched by a function that is not of the static's unit (another file's function, an override, a library function) is a candidate pair, ranked: `WRITE-X`
     (a function of another unit stores to the word, the static's unit reads it), `X-UNIT` (another C unit touches it), `NONC` (an override or library function touches it).
     Statics whose unit is the only toucher are not listed (that is the normal case).

    python tools/p3/audit_statics_xunit.py --abi <build>/abi --stripped <build>/gen/stripped_functions.tsv --elf SLUS_216.21 [--tsv out.tsv] [--all]

(needs the abi facts of tools/p3/abi_facts.py; reads the retail ELF at run time, commits no data.)
"""
import argparse
import collections
import glob
import pickle
import re
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import abi_lib as L  # noqa: E402

GP = 0x007D2CF0
ADDRESS_NAME = re.compile(r"^(?:D|DAT|iGp|uGp|pGp|fGp|sGp)_?[0-9a-fA-F]{4,8}$|^[a-z]Gpffff[0-9a-f]{4}$")
SYM_ADDR = re.compile(r"^(?:D|DAT|PTR_DAT|PTR_LAB)_([0-9a-fA-F]{8})$")
GPNAME = re.compile(r"^[a-z]Gpffff([0-9a-f]{4})$")


def accesses(M, fn, gp):
    """address -> 'RWP' flags for one retail function (a linear constant propagation, as abi_lib.data_refs)"""
    const = {}
    out = collections.defaultdict(str)
    LD = set(M.LOADS) | {"lwc1", "ldl", "ldr"}
    ST = set(M.STORES) | {"swc1", "sdl", "sdr"}
    for i in fn.ins:
        m = i.mn
        if m == "lui":
            const[i.rt] = (i.uimm << 16) & 0xFFFFFFFF
            continue
        if m in ("addiu", "ori", "daddiu"):
            base = gp if i.rs == 28 else const.get(i.rs)
            if base is not None and i.rs != 0:
                v = ((base + i.imm) & 0xFFFFFFFF) if m != "ori" else (base | i.uimm)
                const[i.rt] = v
                if L.DATA_LO <= v < L.DATA_HI and i.rs != 28:
                    out[v] += "P"
                elif L.DATA_LO <= v < L.DATA_HI:
                    out[v] += "P"
                continue
            const.pop(i.rt, None)
            continue
        if m in LD or m in ST:
            base = gp if i.rs == 28 else const.get(i.rs)
            if base is not None:
                v = (base + i.imm) & 0xFFFFFFFF
                if L.DATA_LO <= v < L.DATA_HI:
                    out[v] += "R" if m in LD else "W"
            if m in M.LOADS:
                const.pop(i.rt, None)
            continue
        gd, _, _, _ = M.regs(i)
        for r in gd:
            const.pop(r, None)
    return {k: "".join(sorted(set(v))) for k, v in out.items()}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--abi", required=True)
    ap.add_argument("--decomp", default=None)
    ap.add_argument("--stripped", required=True)
    ap.add_argument("--bindings", default="")
    ap.add_argument("--elf", required=True)
    ap.add_argument("--tsv", default="")
    ap.add_argument("--cache", default="")
    ap.add_argument("--all", action="store_true", help="also list statics with a single touching unit (for the count)")
    a = ap.parse_args()
    F = L.Facts(a.abi, a.decomp)
    RC = L.RetailCalls(a.elf)
    M = RC.M
    stripped = {int(x.split("\t")[0], 16) for x in open(a.stripped).read().splitlines() if x}
    ovr = {int(Path(p).stem, 16) for p in glob.glob(str(L.ROOT / "overrides" / "*.c")) if re.fullmatch(r"[0-9a-f]{8}", Path(p).stem)}
    lib = set()
    if a.bindings:
        for line in open(a.bindings).read().splitlines():
            f = line.split("\t")
            if f[0] == "E":
                lib.add(int(f[1], 16))
    placed = {}
    for name in ("port_symbols_statics.txt", "port_symbols_manual.txt", "port_symbols.txt"):
        p = L.ROOT / "config" / name
        if p.is_file():
            for line in p.read_text().splitlines():
                m = re.match(r"(\w+)\s+0x([0-9a-fA-F]+)", line)
                if m:
                    placed[m.group(1)] = int(m.group(2), 16)

    # 1. every retail function's data accesses
    t0 = time.time()
    acc = None
    if a.cache and Path(a.cache).is_file():
        acc = pickle.load(open(a.cache, "rb"))
    if acc is None:
        acc = {}
        for fa in RC.order:
            try:
                fn = RC.fn(fa)
            except KeyError:
                continue
            acc[fa] = accesses(M, fn, GP)
        if a.cache:
            pickle.dump(acc, open(a.cache, "wb"))
    print("retail: %d functions, %d data words touched (%.0fs)" % (len(acc), len({w for v in acc.values() for w in v}), time.time() - t0), file=sys.stderr)
    touch = collections.defaultdict(dict)            # word -> {function address: flags}
    for fa, d in acc.items():
        for w, fl in d.items():
            touch[w][fa] = fl

    # which unit (file) defines each retail function address
    unit_of = {}
    defs_by_addr = {}
    for d in F.fns:
        if d["def"] and d["ukind"] == "mirror" and d["a"] is not None:
            unit_of.setdefault(d["a"], F.short(d["file"]))
            defs_by_addr.setdefault(d["a"], d)

    # 2. the names of retail words: the symbol lists, the placement rows, and the address spelled in an identifier (D_007ce160, DAT_, iGpffffb470) as the mirror's externs have them
    named_at = collections.defaultdict(set)        # word -> names
    spans = []                                     # (start, end, name)

    def name_addr(nm):
        if nm in placed:
            return placed[nm]
        if nm in F.syms and not F.syms[nm][1]:
            return F.syms[nm][0]
        m = SYM_ADDR.match(nm)
        if m:
            return int(m.group(1), 16)
        m = GPNAME.match(nm)
        if m:
            return (GP + int(m.group(1), 16) - 0x10000) & 0xFFFFFFFF
        return None

    vsize = {}
    for d in F.fns:
        for r in d.get("vrefs", []):
            if not r["static"]:
                vsize[r["name"]] = max(vsize.get(r["name"], 0), r["size"] or 0)
    for v in F.vars:
        if not v["static"]:
            vsize[v["name"]] = max(vsize.get(v["name"], 0), v["size"] or 0)
    for nm in set(vsize) | set(placed) | {k for k, (ad, isf) in F.syms.items() if not isf}:
        ad = name_addr(nm)
        if ad is None or not (L.DATA_LO <= ad < L.DATA_HI):
            continue
        sz = max(vsize.get(nm, 0), L.SYM_SIZE.get(nm, 0), 4)
        spans.append((ad, ad + sz, nm))
    spans.sort()
    import bisect
    starts = [s[0] for s in spans]

    def names_covering(w):
        """names whose retail span covers the word (an array base names every word of it)"""
        out = []
        k = bisect.bisect_right(starts, w)
        for j in range(max(0, k - 40), k):
            if spans[j][0] <= w < spans[j][1]:
                out.append(spans[j][2])
        return out

    # words a non-C function (override, library, stripped body) touches
    nonc_words = collections.defaultdict(set)
    for fa in set(ovr) | set(lib) | stripped:
        for w in acc.get(fa, {}):
            nonc_words[w].add(fa)

    # 3. the statics: mutable, unplaced, with storage; relevant when the mirror writes them or gives them no initialiser (a table with an initialiser nobody writes is read-only data)
    refs = collections.defaultdict(list)            # static key -> [function defs referencing it]
    for d in F.fns:
        if not d["def"] or d["ukind"] != "mirror" or d["a"] is None:
            continue
        for v in d.get("vrefs", []):
            if v["static"]:
                refs["%s|%s|%d" % (v["name"], v["file"], v["line"])].append(d)
    seen = set()
    rows = []
    all_words = {}
    stats = collections.Counter()
    for v in F.vars:
        if not (v["static"] and not v["const"] and v["size"] > 0 and v["ukind"] == "mirror"):
            continue
        if v["name"] in F.syms or v["name"] in placed or ADDRESS_NAME.match(v["name"]):
            continue
        key = "%s|%s|%d" % (v["name"], v["file"], v["line"])
        if key in seen:
            continue
        seen.add(key)
        stats["statics"] += 1
        wr = F.written.get(key, "")
        ro_table = bool(v["init"] and not wr)       # an initialised table nobody writes in its own unit: only a store from another unit makes it a defect
        users = refs.get(key, [])
        if not users:
            stats["unreferenced"] += 1
            continue
        live = [d for d in users if d["a"] not in stripped and d["a"] not in ovr and d["a"] in acc]
        if not live:
            stats["only-dead-users"] += 1
            continue
        ufile = F.short(v["file"])
        inter = None
        inter_all = None
        union = set()
        for d in live:
            own = set()
            for r in d.get("vrefs", []):
                if r["static"]:
                    continue
                ad = name_addr(r["name"])
                if ad is not None:
                    own.update(range(ad, ad + max(r["size"] or 0, 4)))
            cand = set()
            ca = {w for w in acc[d["a"]] if not (w in own or (0x00960000 <= w < 0x00961000) or w == GP)}
            inter_all = ca if inter_all is None else (inter_all & ca)
            for w in acc[d["a"]]:
                if w in own or (0x00960000 <= w < 0x00961000) or w == GP:
                    continue
                if names_covering(w) or w in nonc_words:
                    cand.add(w)
            inter = cand if inter is None else (inter & cand)
            union |= cand
        if not ro_table:
            all_words[key] = (v, set(inter_all), live)
        cands = sorted(inter)
        if not cands and len(live) > 1:
            cands = sorted(union)           # the users share no word (a path the linear walk misses): weaker evidence, marked UNION
            weak = True
        else:
            weak = False
        if not cands:
            stats["no named or non-C word shared"] += 1
            continue
        stats["with-candidates"] += 1
        for w in cands[:16]:
            t = touch[w]
            writers = sorted(fa for fa, fl in t.items() if "W" in fl and unit_of.get(fa) != ufile)
            formers = sorted(fa for fa, fl in t.items() if "P" in fl and unit_of.get(fa) != ufile)
            own_w = sorted(fa for fa, fl in t.items() if "W" in fl and unit_of.get(fa) == ufile)
            others = sorted(fa for fa in t if unit_of.get(fa) != ufile)
            names = names_covering(w)
            # the other side must really use the word: a C function of another unit that spells it by a name covering it, or a function the port does not compile from C
            # (the Ghidra draft units of the RenderWare library declare `DAT_xxxxxxxx` externs that no retail user of that unit touches)
            cuse = []
            for fa in others:
                dd = defs_by_addr.get(fa)
                if dd is None:
                    continue
                nm = {r["name"] for r in dd.get("vrefs", []) if not r["static"]}
                if any(n in nm for n in names):
                    cuse.append(fa)
            nuse = [fa for fa in others if fa in ovr or fa in lib or fa in stripped]
            if not cuse and not nuse:
                continue
            writers = [fa for fa in writers if fa in cuse or fa in nuse]
            formers = [fa for fa in formers if fa in cuse or fa in nuse]
            others = sorted(set(cuse) | set(nuse))
            if ro_table and not writers:
                continue
            cls = "WRITE" if writers else "ADDR" if formers else "READ"
            if weak:
                cls = "U-" + cls
            rows.append(dict(cls=cls, one=(len(live) >= 1 and len(cands) == 1), static=v, word=w, names=names, writers=writers, formers=formers, own_w=own_w, others=others,
                             live=live, ncand=len(cands), nonc=sorted(nonc_words.get(w, ()))))
    # the names the port defines as zero-initialised host storage (config/port_owned.txt: the decomp declares them extern and nothing defines them): a word that a function the port
    # does not compile from C (an override, a library function) also touches under its retail address is a second object for the same variable
    po_file = L.ROOT / "config" / "port_owned.txt"
    if po_file.is_file():
        port_owned = {ln.strip() for ln in po_file.read_text().splitlines() if ln.strip() and not ln.startswith("#")}
        users_of = collections.defaultdict(list)
        for d in F.fns:
            if d["def"] and d["ukind"] == "mirror" and d["a"] is not None and d["a"] not in stripped and d["a"] not in ovr and d["a"] in acc:
                for r in d.get("vrefs", []):
                    if not r["static"] and r["name"] in port_owned:
                        users_of[r["name"]].append(d)
        for nm in sorted(port_owned):
            us = users_of.get(nm, [])
            if not us:
                stats["port-owned, no live C user"] += 1
                continue
            inter = None
            for d in us:
                own = set()
                for r in d.get("vrefs", []):
                    if r["static"] or r["name"] == nm:
                        continue
                    ad = name_addr(r["name"])
                    if ad is not None:
                        own.update(range(ad, ad + max(r["size"] or 0, 4)))
                cand = {w for w in acc[d["a"]] if w not in own and w in nonc_words and not (0x00960000 <= w < 0x00961000) and w != GP}
                inter = cand if inter is None else (inter & cand)
            for w in sorted(inter or ())[:8]:
                rows.append(dict(cls="PO", one=len(inter) == 1, static=dict(name=nm, size=vsize.get(nm, 0), file="port_owned.txt", line=0, init=False), word=w, names=names_covering(w), writers=[], formers=[],
                                 own_w=[], others=[], live=us, ncand=len(inter), nonc=sorted(nonc_words[w])))
    # two units that each spell the word as a file-local static (the decomp copied one declaration into two files: `sSndAllocatorRecords` of h_sfdply.c and h_sndcom.c)
    by_word = collections.defaultdict(list)
    for key, (v, ws, live) in all_words.items():
        if 0 < len(ws) <= 8:
            for w in ws:
                by_word[w].append((key, v, ws, live))
    for w, lst in sorted(by_word.items()):
        files = {F.short(x[1]["file"]) for x in lst}
        if len(files) < 2:
            continue
        for key, v, ws, live in lst:
            others = [x for x in lst if F.short(x[1]["file"]) != F.short(v["file"])]
            rows.append(dict(cls="SS", one=len(ws) == 1, static=v, word=w, names=["%s@%s" % (x[1]["name"], F.short(x[1]["file"]).split("/")[-1]) for x in others[:3]], writers=[], formers=[],
                             own_w=[], others=[], live=live, ncand=len(ws), nonc=[]))
    order = {"PO": 7, "SS": 6, "WRITE": 0, "ADDR": 1, "READ": 2, "U-WRITE": 3, "U-ADDR": 4, "U-READ": 5}
    rows.sort(key=lambda r: (order[r["cls"]], not r["one"], r["ncand"], r["static"]["file"], r["static"]["line"]))
    out = open(a.tsv, "w") if a.tsv else None

    def fmt(fa):
        return "%08x%s" % (fa, ":" + unit_of[fa].split("/")[-1] if fa in unit_of else ":ovr" if fa in ovr else ":lib" if fa in lib else ":strip" if fa in stripped else "")

    for r in rows:
        v = r["static"]
        s = "%-7s %s %s[%d]%s %s:%d word=%08x names=%s ncand=%d users=%s own-writes=%s writers=%s addr=%s nonc=%s" % (
            r["cls"], "ONE " if r["one"] else "MANY", v["name"], v["size"], "" if F.written.get("%s|%s|%d" % (v["name"], v["file"], v["line"])) else " (init, never written)" if v["init"] else " (never written)",
            F.short(v["file"]), v["line"], r["word"], "/".join(r["names"][:3]) or "-", r["ncand"], ",".join("%08x" % d["a"] for d in r["live"][:3]),
            ",".join(fmt(x) for x in r["own_w"][:3]) or "-", ",".join(fmt(x) for x in r["writers"][:4]) or "-", ",".join(fmt(x) for x in r["formers"][:3]) or "-",
            ",".join(fmt(x) for x in r["nonc"][:3]) or "-")
        print(s)
        if out:
            out.write(s + chr(10))
    print("statics: %s; %d candidate (static, word) pairs, %s" % (dict(stats), len(rows), " ".join("%s=%d" % (c, sum(1 for r in rows if r["cls"] == c)) for c in order)), file=sys.stderr)


if __name__ == "__main__":
    main()
