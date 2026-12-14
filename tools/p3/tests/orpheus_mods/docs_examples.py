"""Runnable docs: every ```console block of the player pages is run and its output compared, line for line (CI: tools/p3/tests/orpheus_mods.sh).

    python tools/p3/tests/orpheus_mods/docs_examples.py [--exe PATH/TO/orpheus-mods] [PAGE.md ...]

A block is a run of `$ COMMAND` lines, each followed by the exact output it must print. The blocks of one page run in order in one scratch
folder (a later step sees what an earlier one made). `orpheus-mods` is the tool from the source tree (or --exe: the frozen program of a
release, which must answer the same). The disc is a synthetic image built here (ORPHEUS_MODS_TEST_DISC=1): the same layout and sizes as the
retail one for the files the pages touch (BTL/BATTLE/SKILL.TBL 21,904 bytes, MSG.TBL 45,648 bytes, Agi's Power 40 at 0x532, its name at 0x2c7,
DATA/CAMP/PTYPNL.PAK), zero bytes elsewhere, nothing of the game. A page can prepare files with a comment before a block:
    <!-- docs-example: file PATH = TEXT -->          a file in the scratch folder
    <!-- docs-example: dump KEY NAME -->              a texture dump with one PNG (`p3pc --texture-dump` layout) and its PCSX2 name
Pages without console blocks are listed as such; docs/mods/ is the generator's (`orpheus-mods docs --check`)."""
import os
import re
import shlex
import shutil
import struct
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.normpath(os.path.join(HERE, "..", "..", "..", ".."))
TOOL = os.path.join(REPO, "tools", "p3", "orpheus_mods")
PAGES = ["docs/FIRST-MOD.md", "docs/MODS.md", "docs/p3/TEXTURE-REPLACE.md"]
sys.path.insert(0, TOOL)
import disc as discmod  # noqa: E402

SECTOR = 2048


# ---- a minimal ISO 9660 writer (enough for disc.py and the game's reader: PVD, one directory record tree) ----

def _dirrec(name, lba, size, is_dir):
    n = name.encode("ascii") if isinstance(name, str) else name
    ln = 33 + len(n) + (1 - len(n) % 2)
    r = bytearray(ln)
    r[0] = ln
    struct.pack_into("<I", r, 2, lba)
    struct.pack_into(">I", r, 6, lba)
    struct.pack_into("<I", r, 10, size)
    struct.pack_into(">I", r, 14, size)
    r[25] = 2 if is_dir else 0
    struct.pack_into("<H", r, 28, 1)
    struct.pack_into(">H", r, 30, 1)
    r[32] = len(n)
    r[33:33 + len(n)] = n
    return bytes(r)


def iso(tree):
    """tree: {name: bytes | dict}; returns the image bytes"""
    sectors = {}
    nxt = [18]

    def alloc(n):
        lba = nxt[0]
        nxt[0] += max(1, (n + SECTOR - 1) // SECTOR)
        return lba

    def place(node, parent_lba=None, parent_size=None):
        # a directory: its records need its children's places, so files and subfolders are placed first
        kids = []
        for name in sorted(node):
            v = node[name]
            if isinstance(v, dict):
                kids.append((name, None, v))
            else:
                lba = alloc(len(v))
                sectors[lba] = v
                kids.append((name + ";1", (lba, len(v)), None))
        size = SECTOR * max(1, (34 * 2 + sum(33 + len(k[0]) + 1 for k in kids) + SECTOR - 1) // SECTOR)
        lba = alloc(size)
        recs_sub = []
        for name, placed, sub in kids:
            if sub is not None:
                sl, ss = place(sub, lba, size)
                recs_sub.append(_dirrec(name, sl, ss, True))
            else:
                recs_sub.append(_dirrec(name, placed[0], placed[1], False))
        data = bytearray()
        for r in [_dirrec(b"\x00", lba, size, True), _dirrec(b"\x01", parent_lba or lba, parent_size or size, True)] + recs_sub:
            if len(data) % SECTOR + len(r) > SECTOR:
                data += b"\x00" * (SECTOR - len(data) % SECTOR)
            data += r
        sectors[lba] = bytes(data.ljust(size, b"\x00"))
        return lba, size

    root_lba, root_size = place(tree)
    pvd = bytearray(SECTOR)
    pvd[0] = 1
    pvd[1:6] = b"CD001"
    pvd[6] = 1
    struct.pack_into("<I", pvd, 80, nxt[0])
    pvd[156:156 + 34] = _dirrec(b"\x00", root_lba, root_size, True)
    out = bytearray(SECTOR * nxt[0])
    out[16 * SECTOR:17 * SECTOR] = pvd
    out[17 * SECTOR] = 255
    out[17 * SECTOR + 1:17 * SECTOR + 6] = b"CD001"
    for lba, data in sectors.items():
        out[lba * SECTOR:lba * SECTOR + len(data)] = data
    return bytes(out)


def cvm(tree):
    head = bytearray(0x1800)
    head[0:4] = b"CVMH"
    return bytes(head) + iso(tree)


def tbl(banks, total):
    """a .TBL of zero banks with the given payload sizes, padded to the retail file size"""
    out = bytearray()
    for size in banks:
        out += struct.pack("<I", size) + b"\x00" * size
        out += b"\x00" * ((-len(out)) % 16)
    return out.ljust(total, b"\x00")


def synthetic_disc(path):
    skill = tbl([1248, 20416, 192], 21904)            # the retail bank sizes: bank #1 = 464 rows x 44 bytes at 0x4f4
    struct.pack_into("<h", skill, 0x4F4 + 44 * 0 + 18, 10)
    struct.pack_into("<h", skill, 0x4F4 + 44 * 1 + 18, 40)  # Agi (id 1): Power 40 at 0x532, as on the disc
    msg = tbl([0x2A0, 0x2E50, 0x18F0], 45648)         # bank #1 = 624 names x 19 bytes at 0x2b4
    for i, n in enumerate([b"Slash Attack", b"Agi"]):
        msg[0x2B4 + 19 * i:0x2B4 + 19 * i + len(n)] = n
    tree = {
        "SLUS_216.21": discmod.TEST_ELF,
        "BTL.CVM": cvm({"BATTLE": {"SKILL.TBL": bytes(skill), "MSG.TBL": bytes(msg)}, "SND_BENC": {"PANEL": {"BP_ALL.BIN": b"\x00" * 64}}}),
        "DATA.CVM": cvm({"CAMP": {"PTYPNL.PAK": b"\x00" * 64}, "FIELD": {"F001.BIN": b"\x00" * 16}}),
        "BGM.CVM": cvm({"BGM_01.ADX": b"\x00" * 16}),
    }
    with open(path, "wb") as fh:
        fh.write(iso(tree))


# ---- the pages ----

FENCE = re.compile(r"^( *)```console\s*$")
DIRECTIVE = re.compile(r"<!-- docs-example: (file|dump) (.+?) -->")


def blocks(text):
    """[(line number, [directives], [(command, [expected lines])])]"""
    lines = text.split("\n")
    out, pending, i = [], [], 0
    while i < len(lines):
        m = DIRECTIVE.search(lines[i])
        if m:
            pending.append((m.group(1), m.group(2)))
        f = FENCE.match(lines[i])
        if f:
            indent = len(f.group(1))
            start, steps, j = i + 1, [], i + 1
            while j < len(lines) and lines[j].strip() != "```":
                ln = lines[j][indent:] if lines[j].startswith(" " * indent) else lines[j].lstrip()
                if ln.startswith("$ "):
                    steps.append((ln[2:], []))
                elif steps:
                    steps[-1][1].append(ln)
                j += 1
            out.append((start, pending, steps))
            pending, i = [], j
        i += 1
    return out


def run_page(page, exe, disc_path):
    text = open(os.path.join(REPO, page), encoding="utf-8").read()
    bs = blocks(text)
    if not bs:
        return 0, 0, ["%s: no runnable example (no ```console block)" % page]
    work = tempfile.mkdtemp(prefix="orpheus-docs-")
    env = dict(os.environ, ORPHEUS_MODS_DISC=disc_path, ORPHEUS_MODS_TEST_DISC="1", PYTHONDONTWRITEBYTECODE="1", PYTHONIOENCODING="utf-8")
    ok = bad = 0
    msgs = []
    try:
        for line, directives, steps in bs:
            for kind, arg in directives:
                if kind == "file":
                    rel, _, body = arg.partition(" = ")
                    p = os.path.join(work, *rel.strip().split("/"))
                    os.makedirs(os.path.dirname(p), exist_ok=True)
                    with open(p, "w", encoding="utf-8", newline="\n") as fh:
                        fh.write(body)
                else:
                    folder, key, name = arg.split()
                    d = os.path.join(work, folder, "textures", "p4tex-v1")
                    os.makedirs(d, exist_ok=True)
                    with open(os.path.join(d, key + ".png"), "wb") as fh:
                        fh.write(b"\x89PNG\r\n\x1a\n(test bytes)")
                    with open(os.path.join(d, "pcsx2-names.txt"), "a", encoding="ascii", newline="\n") as fh:
                        fh.write("%s %s\n" % (key, name))
            for cmd, expected in steps:
                argv = shlex.split(cmd)
                if not argv or argv[0] != "orpheus-mods":
                    msgs.append("%s:%d: not an orpheus-mods command (only those run here): %s" % (page, line, cmd))
                    bad += 1
                    continue
                full = (exe if exe else [sys.executable, TOOL]) + argv[1:]
                r = subprocess.run(full, cwd=work, env=env, capture_output=True, text=True, encoding="utf-8", errors="replace")
                got = [ln.rstrip() for ln in r.stdout.replace("\r\n", "\n").rstrip("\n").split("\n")]
                want = [ln.rstrip() for ln in expected]
                while want and not want[-1]:
                    want.pop()
                if got == want:
                    ok += 1
                else:
                    bad += 1
                    msgs.append("%s:%d: `%s` printed something else (exit %d):" % (page, line, cmd, r.returncode))
                    for k in range(max(len(got), len(want))):
                        g = got[k] if k < len(got) else "<none>"
                        w = want[k] if k < len(want) else "<none>"
                        if g != w:
                            msgs.append("    line %d: want %r" % (k + 1, w))
                            msgs.append("            got  %r" % g)
                    if r.stderr.strip():
                        msgs.append("    stderr: " + r.stderr.strip()[-400:])
    finally:
        shutil.rmtree(work, ignore_errors=True)
    msgs.append("%s: %d example commands ok, %d differ" % (page, ok, bad))
    return ok, bad, msgs


def main(argv):
    exe = None
    if argv[:1] == ["--exe"]:
        exe = [os.path.abspath(argv[1])]
        argv = argv[2:]
    pages = argv or PAGES
    tmp = tempfile.mkdtemp(prefix="orpheus-docs-disc-")
    disc_path = os.path.join(tmp, "synthetic-p3fes.iso")
    synthetic_disc(disc_path)
    total_bad = total_ok = 0
    try:
        for page in pages:
            ok, bad, msgs = run_page(page, exe, disc_path)
            total_ok += ok
            total_bad += bad
            print("\n".join(msgs))
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    print("docs examples: %d commands ok, %d differ%s" % (total_ok, total_bad, " (frozen tool %s)" % exe[0] if exe else ""))
    return 1 if total_bad or total_ok == 0 else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
