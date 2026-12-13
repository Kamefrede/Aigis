#!/usr/bin/env python3
"""flw_dis.py: read the story scripts of the disc (Atlus FlowScript "FLW0" files: field scripts FIELD/PACK/*.PAC, the party members' FIELD/SCRIPT/*.BF, the event master
EVENT/COMUPACK.PAK, the battle AI BATTLE/AICALC.TBL) as stack-machine pseudo code with the message text (the BMD of the file) beside it. A tool for route writers: what a
hit box's procedure does, which flag gates a door, which event a procedure plays. It reads the retail files at run time (ISO, executable); nothing of them is stored.

    python tools/p3/flw_dis.py --iso GAME.iso --file DATA.CVM:FIELD/PACK/F006_007.PAC                 # every procedure
    python tools/p3/flw_dis.py --iso GAME.iso --file DATA.CVM:FIELD/PACK/F006_003.PAC teachers_room_l entrance_connect
    python tools/p3/flw_dis.py --iso GAME.iso --file DATA.CVM:FIELD/PACK/F006_003.PAC --msgs          # the messages (index, name, text)
    python tools/p3/flw_dis.py --iso GAME.iso --file DATA.CVM:EVENT/COMUPACK.PAK e175_1toKF e179_1    # the event master script (events 172 ..., `cmd118(0, 1, N)` plays event N)
    python tools/p3/flw_dis.py --iso GAME.iso --file BTL.CVM:BATTLE/AICALC.TBL --index 1 AI_EVENT_1A1_ACTEND   # the 2nd FLW0 of a file (the first is the enemy AI)

The script commands (`COMM n`) are the entries of the retail command table (`gScrCmdTable`, 502 entries at 0x007b92b0 of the executable: function address and parameter count); names
come from the decomp (`decomp/config/name_sources.txt` and the `// FUN_xxxxxxxx` comments of `decomp/src`), the rest print as `cmdN`. Known meanings (read from the bodies): `cmd7` =
GET_FLAG (`scrCommand_IS_FLAG_SET`: the decomp named it `scrCommand_RESOURCE_LOADED` until gate 601 and it is `datIsFlagSet`), `cmd8` = SET_FLAG (`scrCommand_SET_FLAG_ON`, once `scrCommand_LOAD_RESOURCE`), `cmd9` = CLEAR_FLAG (`scrCommand_CLEAR_FLAG`, once `scrCommand_UNLOAD_RESOURCE`): the
flag number is written `(n + (2048 + (1024 + 0)))` for the flags 3072 and up (the script adds the page); `cmd118(0, 1, N)` plays event N; `cmd33(...)` changes the field; `cmd120(N)` enters
the dungeon floor N; `cmd0(N)` shows message N of the script's own BMD; `cmd122` skips the calendar. A call's result is `$ret` and prints inline where the stack machine pops it.
"""
import argparse
import os
import re
import struct
import sys

SECTOR = 2048


class Iso:
    def __init__(self, path):
        self.f = open(path, "rb")

    def rd(self, off, n):
        self.f.seek(off)
        return self.f.read(n)

    def dirents(self, base, lba, size, prefix, out):
        data = self.rd(base + lba * SECTOR, size)
        pos = 0
        while pos < len(data):
            ln = data[pos]
            if ln == 0:
                pos = (pos // SECTOR + 1) * SECTOR
                continue
            e = data[pos:pos + ln]
            pos += ln
            elba = struct.unpack_from("<I", e, 2)[0]
            esize = struct.unpack_from("<I", e, 10)[0]
            name = e[33:33 + e[32]].decode("latin1").split(";")[0]
            if name in ("\x00", "\x01"):
                continue
            if e[25] & 2:
                self.dirents(base, elba, esize, prefix + name + "/", out)
            else:
                out[prefix + name] = (elba, esize)

    def root(self):
        pvd = self.rd(16 * SECTOR, SECTOR)
        top = {}
        self.dirents(0, struct.unpack_from("<I", pvd[156:190], 2)[0], struct.unpack_from("<I", pvd[156:190], 10)[0], "", top)
        return top

    def read_root(self, name):
        lba, size = self.root()[name]
        return self.rd(lba * SECTOR, size)

    def read_cvm(self, cvm, name):
        lba, _ = self.root()[cvm]
        base = lba * SECTOR + 0x1800                      # the CVM header, then an ISO 9660 volume
        pvd2 = self.rd(base + 16 * SECTOR, SECTOR)
        files = {}
        self.dirents(base, struct.unpack_from("<I", pvd2[156:190], 2)[0], struct.unpack_from("<I", pvd2[156:190], 10)[0], "", files)
        flba, fsize = files[name.upper()]
        return self.rd(base + flba * SECTOR, fsize)


def cmd_table(elf):
    """gScrCmdTable of the retail executable (SLUS_216.21): (function address, parameter count) per command."""
    def va(a, n):
        return elf[0x80 + a - 0x100000: 0x80 + a - 0x100000 + n]
    return [struct.unpack("<II", va(0x7b92b0 + 8 * i, 8)) for i in range(502)]


def func_names(decomp):
    names = {}
    ns = os.path.join(decomp, "config", "name_sources.txt")
    if os.path.exists(ns):
        for line in open(ns, errors="replace"):
            m = re.match(r"(\w+) ([0-9a-f]{8}) ", line)
            if m:
                names[int(m.group(2), 16)] = m.group(1)
    for root, _, files in os.walk(os.path.join(decomp, "src")):
        for fn in files:
            if not fn.endswith(".c"):
                continue
            try:
                text = open(os.path.join(root, fn), errors="replace").read()
            except OSError:
                continue
            for m in re.finditer(r"//\s*(?:FUN|func)_([0-9a-fA-F]{8})[^\n]*\n(?:[^\n(]*\n){0,2}?[^\n(]*?\b(\w+)\s*\(", text):
                a = int(m.group(1), 16)
                if a not in names and not re.match(r"(FUN|func)_[0-9a-fA-F]{8}$", m.group(2)):
                    names[a] = m.group(2)
    return names


def cstr(b):
    return b.split(b"\0")[0].decode("latin1")


def clean(b):
    out, i = [], 0
    while i < len(b):
        c = b[i]
        if c == 0xF1 and i + 1 < len(b):
            out.append("{f1:%02x}" % b[i + 1]); i += 2; continue
        if c == 0xF2 and i + 3 < len(b):
            out.append("{f2:%02x}" % b[i + 1]); i += 4; continue
        out.append(" / " if c == 0x0A else "|" if c == 0 else chr(c) if 0x20 <= c < 0x7F else "{%02x}" % c)
        i += 1
    return "".join(out)


def load(d, index):
    """The sections of the index-th FLW0 of a file: {type: (count, offset)}; type 0 procedures, 1 labels, 2 instructions, 3 messages (BMD), 4 strings."""
    i = -1
    for _ in range(index + 1):
        i = d.find(b"FLW0", i + 1)
        if i < 0:
            raise SystemExit("no FLW0 #%d in the file" % index)
    base = i - 8
    total = struct.unpack_from("<I", d, base + 0x10)[0]
    sec = {}
    for k in range(total):
        typ, _unk, cnt, off = struct.unpack_from("<IIiI", d, base + 0x20 + 16 * k)
        sec[typ] = (cnt, base + off)
    return sec


def messages(d, sec):
    """The BMD messages: (name, kind, text). Entries are (type, offset) pairs from +0x20 of the BMD, offsets from +0x20; type 0 a dialogue (name 24 bytes, pages u16, speaker u16,
    page offsets, text size, text), else a selection (name, count u16, ..., text)."""
    b = sec[3][1]
    n = struct.unpack_from("<I", d, b + 0x18)[0]
    out = []
    for k in range(n):
        typ, o = struct.unpack_from("<II", d, b + 0x20 + 8 * k)
        p = b + 0x20 + o
        name = cstr(d[p:p + 24])
        try:
            cnt = struct.unpack_from("<H", d, p + 24)[0]
            spk = struct.unpack_from("<H", d, p + 26)[0]
            tsz = struct.unpack_from("<I", d, p + 28 + 4 * cnt)[0]
            t0 = p + 32 + 4 * cnt
            out.append((name, "dlg speaker=%04x" % spk if typ == 0 else "sel", clean(d[t0:t0 + tsz])))
        except struct.error as e:
            out.append((name, "?", "ERR %s" % e))
    return out


OPN = ["PUSHI", "PUSHF", "PUSHIX", "PUSHIF", "PUSHREG", "POPIX", "POPFX", "PROC", "COMM", "END", "JUMP", "CALL", "RUN", "GOTO", "ADD", "SUB", "MUL", "DIV", "MINUS", "NOT",
       "OR", "AND", "EQ", "NEQ", "S", "L", "SE", "LE", "IF", "PUSHS", "PUSHLIX", "PUSHLFX", "POPLIX", "POPLFX", "PUSHSTR"]
BIN = {14: "+", 15: "-", 16: "*", 17: "/", 20: "||", 21: "&&", 22: "==", 23: "!=", 24: "<", 25: ">", 26: "<=", 27: ">="}


def disassemble(d, sec, cmds, names, want):
    pc_, po = sec[0]
    prcds = [(cstr(d[po + 32 * j: po + 32 * j + 24]), struct.unpack_from("<I", d, po + 32 * j + 24)[0]) for j in range(pc_)]
    lc, lo = sec[1]
    labels = {j: (cstr(d[lo + 32 * j: lo + 32 * j + 24]), struct.unpack_from("<I", d, lo + 32 * j + 24)[0]) for j in range(lc)}
    ic, io = sec[2]
    ins = [(struct.unpack_from("<Hh", d, io + 4 * k), struct.unpack_from("<i", d, io + 4 * k)[0]) for k in range(ic)]
    strs = d[sec[4][1]: sec[4][1] + 100000]
    order = sorted(range(len(prcds)), key=lambda j: prcds[j][1])
    ends = {j: (prcds[order[k + 1]][1] if k + 1 < len(order) else ic) for k, j in enumerate(order)}
    lab_at = {}
    for nm, a in labels.values():
        lab_at.setdefault(a, []).append(nm)
    for j in order:
        nm, a = prcds[j]
        if want and nm not in want and str(j) not in want:
            continue
        print("=== proc %d %s @%d" % (j, nm, a))
        st, pc = [], a
        pop = lambda: st.pop() if st else "?"
        while pc < ends[j]:
            for ln in lab_at.get(pc, []):
                print("  %s:" % ln)
            (op, so), imm = ins[pc]
            if op == 0:
                st.append(str(ins[pc + 1][1])); pc += 2; continue
            if op == 1:
                st.append(str(struct.unpack("<f", struct.pack("<i", ins[pc + 1][1]))[0])); pc += 2; continue
            if op == 29:
                st.append(str(so))
            elif op == 2:
                st.append("g%d" % so)
            elif op == 3:
                st.append("gf%d" % so)
            elif op == 30:
                st.append("l%d" % so)
            elif op == 31:
                st.append("lf%d" % so)
            elif op == 34:
                st.append('"%s"' % cstr(strs[so:so + 200]))
            elif op == 4:
                st.append("$ret")
            elif op in (5, 6, 32, 33):
                print("  %s%d = %s" % ({5: "g", 6: "gf", 32: "l", 33: "lf"}[op], so, pop()))
            elif op == 7:
                print("  PROC %s" % (prcds[so][0] if so < len(prcds) else so))
            elif op == 8:
                f, p = cmds[so]
                args = [pop() for _ in range(p)][::-1]
                print("  %s(%s)    [cmd%d @%08x]" % (names.get(f, "cmd%d" % so), ", ".join(args), so, f))
            elif op == 9:
                print("  END")
            elif op in (10, 11):
                print("  %s %s" % ("JUMP" if op == 10 else "CALL", prcds[so][0]))
            elif op == 12:
                print("  RUN %d" % so)
            elif op == 13:
                print("  goto %s" % labels[so][0])
            elif op in BIN:
                r, l = pop(), pop()
                st.append("(%s %s %s)" % (l, BIN[op], r))
            elif op == 18:
                st.append("-%s" % pop())
            elif op == 19:
                st.append("!%s" % pop())
            elif op == 28:
                print("  if !%s goto %s" % (pop(), labels[so][0]))
            else:
                print("  ?? %s %d" % (OPN[op] if op < len(OPN) else "OP%d" % op, so))
            pc += 1


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--iso", default=os.environ.get("P4PC_ISO") or os.environ.get("ORPHEUS_ISO"), help="the disc image (default: $P4PC_ISO)")
    ap.add_argument("--file", required=True, help="CVM:PATH on the disc (DATA.CVM:FIELD/PACK/F006_007.PAC), or a local file extracted from it")
    ap.add_argument("--index", type=int, default=0, help="which FLW0 of the file (default 0)")
    ap.add_argument("--msgs", action="store_true", help="print the BMD messages instead of the code")
    ap.add_argument("--decomp", default=os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "decomp"), help="the decomp checkout (command names)")
    ap.add_argument("procs", nargs="*", help="procedure names or indices (default: all)")
    a = ap.parse_args()
    iso = Iso(a.iso) if a.iso and os.path.exists(a.iso) else None
    if ":" in a.file and not os.path.exists(a.file):
        if iso is None:
            raise SystemExit("flw_dis: --iso (or $P4PC_ISO) is needed to read " + a.file)
        cvm, name = a.file.split(":", 1)
        d = iso.read_cvm(cvm.upper(), name)
    else:
        d = open(a.file, "rb").read()
    sec = load(d, a.index)
    if a.msgs:
        for i, (n, t, x) in enumerate(messages(d, sec)):
            print(i, n, t, x)
        return
    if iso is None:
        raise SystemExit("flw_dis: the command table needs the executable: pass --iso")
    elf = iso.read_root("SLUS_216.21")
    disassemble(d, sec, cmd_table(elf), func_names(a.decomp), a.procs)


if __name__ == "__main__":
    main()
