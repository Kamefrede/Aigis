"""Whole-file mods (an Aemulus output folder, a folder of game files at their disc paths): which files replace a game file and why the others are
not read, extracting a game file from the player's own disc, editing bytes of a copy, and playing a folder through the mods gate.

The reasons and their words are the game's (src/platform/mod/modgate.c file_use: `p3pc --orpheus-mods check|plan --explain`), so the tool and the
game say the same thing about a folder; the tool needs no game build, the game needs no Python. Nothing here writes outside the paths named."""
import os
import struct

import disc as discmod

ARCHIVE_EXTS = (".BIN", ".PAK", ".PAC", ".ARC", ".TPC", ".ABIN", ".FPC", ".GSD", ".PACK", ".BVP", ".CPK")
# the top-level files a mods folder holds that are not game files (mods_folder.c: Aemulus's executable copy and disc image; package metadata)
SKIP_TOP = (".elf", ".iso")
SKIP_PACKAGE = {"package.xml", "preview.png", "modconfig.json", "readme.txt", "readme.md"}

REPLACES, ARCHIVE, DEEP, TBP, SCRIPT, PNACH, IRX, NOT_DISC = range(8)
SHORT = {
    ARCHIVE: "inside folders named like a disc archive (only Aemulus's Build merges those)",
    DEEP: "one folder too deep (the disc file is one level down)",
    TBP: "table patches (.tbp: only Aemulus's Build applies those)",
    SCRIPT: "script sources (.flow/.msg: only Aemulus's Build compiles those)",
    PNACH: "PCSX2 code patches (.pnach)",
    IRX: "PS2 driver modules (.IRX: Orpheus has its own)",
    NOT_DISC: "not files of the disc (the game never asks for those names)",
}
LONG = {
    TBP: "a table patch: only Aemulus's Build applies .tbp files (use the Aemulus version, or ask the author for the built table)",
    SCRIPT: "a script source: only Aemulus's Build compiles .flow/.msg (use the Aemulus version, or ask the author for the built file)",
    PNACH: "a PCSX2 code patch: Orpheus cannot apply .pnach cheats (that part of the mod is missing)",
    IRX: "a PS2 driver module: Orpheus has its own drivers and does not load it",
    NOT_DISC: "not a file of the disc: the game never asks for this name (a game file keeps its disc path, e.g. BTL/BATTLE/SKILL.TBL)",
}


AUTHOR_FOLDERS = ("data", "text", "scenes", "lib", "tests", "schema", "assets")


def is_file_mod(folder):
    """a folder of whole game files: no mod.toml, and nothing of a rules/data mod either (a data/ or text/ folder, a .luau or .toml at the top,
    a mod.toml one folder down): those are a data mod that lost its mod.toml, and the data checker names the mistake"""
    if not os.path.isdir(folder) or os.path.isfile(os.path.join(folder, "mod.toml")):
        return False
    for name in os.listdir(folder):
        p = os.path.join(folder, name)
        if os.path.isdir(p) and os.path.isfile(os.path.join(p, "mod.toml")):
            return False
        # data/skills.toml, scenes/x.luau: an author folder holds .toml/.luau files itself (a game folder DATA/ holds game folders and files)
        if os.path.isdir(p) and name.lower() in AUTHOR_FOLDERS and any(f.lower().endswith((".toml", ".luau", ".toml.txt")) for f in os.listdir(p)):
            return False
        if os.path.isfile(p) and name.lower().endswith((".luau", ".toml")):
            return False
    return True


def scan(folder):
    """[(relative host spelling, KEY)] of the files a mods folder offers the game, sorted by key (mods_folder.c: every file below the folder,
    except the executable / disc image at its top and an Aemulus package's metadata)"""
    package = os.path.isfile(os.path.join(folder, "Package.xml")) or os.path.isfile(os.path.join(folder, "package.xml"))
    out = []
    for root, dirs, files in os.walk(folder):
        dirs.sort()
        for f in sorted(files):
            rel = os.path.relpath(os.path.join(root, f), folder).replace(os.sep, "/")
            top = "/" not in rel
            if top and (f.lower().endswith(SKIP_TOP) or (package and f.lower() in SKIP_PACKAGE)):
                continue
            out.append((rel, rel.upper()))
    out.sort(key=lambda rk: rk[1])
    return out


def _archive_of(key, has):
    parts = key.split("/")
    for i in range(1, len(parts)):
        d = "/".join(parts[:i])
        if has(d):
            return d, len(d)
        for ext in ARCHIVE_EXTS:
            if has(d + ext):
                return d + ext, len(d)
    return None, 0


def use(key, has):
    """(kind, detail, folder_len) of one file; has = None when the disc is unknown (kind None: not known)"""
    up = key.upper()
    if up.endswith(".PNACH"):
        return PNACH, "", 0
    if up.endswith(".IRX"):
        return IRX, "", 0
    if has is not None and has(up):
        return REPLACES, "", 0
    if up.endswith(".TBP"):
        return TBP, "", 0
    if up.endswith((".FLOW", ".MSG")):
        return SCRIPT, "", 0
    if has is None:
        return None, "", 0
    arc, n = _archive_of(up, has)
    if arc:
        return ARCHIVE, arc, n
    parts = up.split("/")
    for i in range(1, len(parts)):
        rest = "/".join(parts[i:])
        if has(rest) or _archive_of(rest, has)[0]:
            return DEEP, rest, len("/".join(parts[:i]))
    return NOT_DISC, "", 0


def report(folder, keys, disc_note, out):
    """the game's check lines and its explain section for one folder. Returns 0 (some file is used, or the disc is unknown) or 3 (none is)."""
    has = (lambda k: k in keys) if keys is not None else None
    files = scan(folder)
    uses = [(rel, key) + use(key, has) for rel, key in files]
    counts = {}
    for u in uses:
        counts[u[2]] = counts.get(u[2], 0) + 1
    reasons = "; ".join("%d %s" % (counts[k], SHORT[k]) for k in sorted(SHORT) if counts.get(k))
    unused = sum(counts.get(k, 0) for k in SHORT)
    rc = 0
    out.append("orpheus-mods check: %s (whole game files, as the game's mods folder reads them)" % os.path.basename(os.path.normpath(folder)))
    if not files:
        out.append("files: 0: the folder is empty")
        return 3
    if keys is None:
        if reasons:
            out.append("files: %d; not used whatever the disc: %s" % (len(files), reasons))
        out.append("files: %d; which of them replace a game file is not known: %s" % (len(files), disc_note))
    elif counts.get(REPLACES, 0) == 0:
        out.append("WARN 0 of %d files replace a game file: the game reads none of them and plays as without mods. %s." % (len(files), reasons))
        rc = 3
    elif unused:
        out.append("files: %d of %d replace a game file; %d are not used: %s." % (counts[REPLACES], len(files), unused, reasons))
    else:
        out.append("files: %d of %d replace a game file" % (counts[REPLACES], len(files)))
    lines, group = [], None
    for i, (rel, key, kind, detail, n) in enumerate(uses):
        if kind is None or kind == REPLACES:
            continue
        shown = rel if len(rel) == len(key) else key
        if kind in (ARCHIVE, DEEP):
            folder_name = shown[:n]
            if group == folder_name:
                continue
            group = folder_name
            members = sum(1 for u in uses[i:] if u[1].startswith(key[:n] + "/") and u[2] == kind)
            s = "" if members == 1 else "s"
            if kind == ARCHIVE:
                lines.append("%s/ (%d file%s): edits inside the disc archive %s; only Aemulus's Build merges those, read as loose files the game never "
                             "asks for them. Use the mod's built output (Aemulus's output folder) or the built %s" % (folder_name, members, s, detail, detail))
            else:
                lines.append("%s/ (%d file%s): one folder too deep: the disc has %s; move what is inside %s/ up one level" % (folder_name, members, s,
                                                                                                                           detail, folder_name))
        else:
            group = None
            lines.append("%s: %s" % (shown, LONG[kind]))
    if lines:
        out.append("")
        out.append("Not used:")
        out.extend("  " + ln for ln in lines[:200])
        if len(lines) > 200:
            out.append("  ... and %d more lines like these" % (len(lines) - 200))
    used = [rel for rel, key, kind, _, _ in uses if kind == REPLACES]
    if used:
        out.append("")
        out.append("Replaces (each is read instead of the disc's file of the same path):")
        out.extend("  " + r for r in used[:40])
        if len(used) > 40:
            out.append("  ... and %d more" % (len(used) - 40))
    out.append("")
    out.append("Files added to the folder after a start are not used until the next start (a start serves exactly the files its plan lists).")
    return rc


# ---- edit: change bytes of a copy of a game file, with the before -> after shown ----

INT_FORMATS = {"u8": "<B", "s8": "<b", "u16": "<H", "s16": "<h", "u32": "<I", "s32": "<i"}


def parse_int(text):
    t = text.strip().lower()
    neg = t.startswith("-")
    if neg:
        t = t[1:]
    v = int(t, 16) if t.startswith("0x") else int(t, 10)
    return -v if neg else v


def edit_bytes(path, at, kind, value, size=None):
    """(before, after) as text; raises ValueError with a sentence for the player"""
    with open(path, "rb") as fh:
        data = bytearray(fh.read())
    if at < 0 or at >= len(data):
        raise ValueError("offset 0x%x is past the end of %s (%d bytes)" % (at, os.path.basename(path), len(data)))
    if kind == "text":
        if size is None or size <= 0:
            raise ValueError("--text needs --size N: the room the game keeps for this text (a skill name has 19 bytes)")
        raw = value.encode("ascii", "strict") if value.isascii() else None
        if raw is None:
            raise ValueError("the text must be plain ASCII letters, digits and punctuation (the game's font)")
        if len(raw) >= size:
            raise ValueError("\"%s\" is %d letters; this place holds at most %d (and a zero byte after them)" % (value, len(raw), size - 1))
        if at + size > len(data):
            raise ValueError("offset 0x%x + %d runs past the end of the file" % (at, size))
        before = bytes(data[at:at + size]).split(b"\x00", 1)[0].decode("latin-1")
        data[at:at + size] = raw + b"\x00" * (size - len(raw))
        after = value
        shown = ('"%s"' % before, '"%s"' % after)
    else:
        fmt = INT_FORMATS[kind]
        n = struct.calcsize(fmt)
        if at + n > len(data):
            raise ValueError("offset 0x%x + %d bytes runs past the end of the file" % (at, n))
        lo, hi = {"u8": (0, 255), "s8": (-128, 127), "u16": (0, 65535), "s16": (-32768, 32767), "u32": (0, 2 ** 32 - 1),
                  "s32": (-2 ** 31, 2 ** 31 - 1)}[kind]
        if not lo <= value <= hi:
            raise ValueError("%d does not fit in a %s (%d .. %d)" % (value, kind, lo, hi))
        before = struct.unpack_from(fmt, data, at)[0]
        struct.pack_into(fmt, data, at, value)
        shown = (str(before), str(value))
    tmp = path + ".orpheus-mods.tmp"
    with open(tmp, "wb") as fh:
        fh.write(data)
    os.replace(tmp, path)
    return shown


def disc_keys(path):
    """({KEY: size}, None) of the disc image, or (None, why)"""
    try:
        d = discmod.Disc(path)
        d.check()
        k = discmod.keys(d)
        d.close()
        return k, None
    except discmod.DiscError as e:
        return None, str(e)
