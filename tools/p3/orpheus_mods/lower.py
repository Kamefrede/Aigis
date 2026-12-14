"""A mod folder -> diagnostics + the typed patch IR of docs/p3/MODAPI-DATA.md §2 (the planner's `source data` / `patch` lines).

Every message names the mod, the file and the line, says what is wrong in the author's words and suggests the fix. The codes are the
tool's error catalogue (ERRORS below; docs/mods/errors.md is generated from it and every code has a test case)."""
import difflib
import os
import re

import caps
import tomlscan

# code -> (severity, one-line meaning). severity: error (the mod is refused), unavailable (valid, but this Orpheus does not offer it yet),
# warning (works, probably not what you meant), note.
ERRORS = {
    "MOD_TOML_MISSING": ("error", "the folder has no mod.toml"),
    "MOD_TOML_SYNTAX": ("error", "mod.toml (or another TOML file) is not valid TOML"),
    "MOD_KEY_MISSING": ("error", "mod.toml lacks one of id, name, version, api"),
    "MOD_ID_BAD": ("error", "the mod id has characters an id may not have"),
    "MOD_VERSION_BAD": ("error", "the version is not a short text without spaces"),
    "MOD_API": ("error", "api is not 1"),
    "MOD_KEY_UNKNOWN": ("warning", "mod.toml has a key the tools don't know (probably a typo)"),
    "MOD_GAME": ("error", "game is not p3fes-us"),
    "MOD_SAVE_CLAIM": ("error", "save = \"cosmetic\" is claimed, but nothing is proven cosmetic in this Orpheus"),
    "MOD_SAVE_VALUE": ("error", "save is not auto, managed or cosmetic"),
    "MOD_RELATION_BAD": ("error", "needs / after / before / conflicts is not a list of mod ids"),
    "MOD_USES_UNAVAILABLE": ("unavailable", "uses names a provider this build does not offer for the profile"),
    "MOD_SETTINGS_UNAVAILABLE": ("unavailable", "[settings] needs the Config page (lane X24)"),
    "MOD_TABLES_UNAVAILABLE": ("unavailable", "[tables] (mod-owned tables) are not available yet"),
    "MOD_NESTED": ("error", "mod.toml is one folder further down (the zip was unpacked into an extra folder)"),
    "MOD_EMPTY": ("warning", "the mod changes nothing (no data, text or script files)"),
    "DATA_FILE_UNKNOWN": ("error", "a data file name that is no table, and its sections don't name one"),
    "DATA_COLLECTION_UNAVAILABLE": ("unavailable", "a table this Orpheus can't patch yet"),
    "DATA_TOP_VALUE": ("error", "a value outside any [section]"),
    "DATA_ROW_UNKNOWN": ("error", "no skill has this name or key"),
    "DATA_ROW_NOT_ID": ("error", "the row is not a skill a mod may change (unnamed, placeholder, count, bound)"),
    "DATA_ROW_PASSIVE": ("error", "a passive skill has no SKILL #1 row, so no Power"),
    "DATA_ROW_AMBIGUOUS": ("warning", "several skills have this name; the first one is meant"),
    "DATA_FIELD_UNKNOWN": ("error", "the table has no field with this name"),
    "DATA_FIELD_READONLY": ("unavailable", "the field can be read but not changed in this Orpheus"),
    "DATA_FIELD_UNAVAILABLE": ("unavailable", "the field is planned but has no exposure row yet"),
    "DATA_FIELD_NAME": ("error", "a name is text: it goes in text/skills.toml"),
    "DATA_OP_UNKNOWN": ("error", "an unknown operation after the field name"),
    "DATA_OP_RENAMED": ("error", "an operation spelled the design-1 way (multiply, min, max)"),
    "DATA_VALUE_TYPE": ("error", "the value has the wrong type (text, true/false, a list)"),
    "DATA_VALUE_FRACTION": ("error", "a decimal number (data is whole numbers only; fractions use .scale)"),
    "DATA_SCALE_BAD": ("error", ".scale is not a fraction \"N/D\" with |N|, |D| <= 1000000"),
    "DATA_GROUP_UNAVAILABLE": ("unavailable", "a group section ([\"group:...\"]) is not available yet"),
    "DATA_NEW_ROW_UNAVAILABLE": ("unavailable", "new rows are not available (zero allocatable until lane F8)"),
    "DATA_SCENARIO_UNAVAILABLE": ("unavailable", "The Answer has no data schema in this build"),
    "DATA_LUAU_UNAVAILABLE": ("unavailable", "data.luau needs the restricted interpreter (lane B1)"),
    "DATA_MEMBER_UNAVAILABLE": ("unavailable", "the data member is planning only in this Orpheus (the publisher is lane A3)"),
    "TEXT_NAME_UNAVAILABLE": ("unavailable", "skill names need lane A4"),
    "TEXT_NAME_TOO_LONG": ("error", "a skill name is longer than its 18 bytes"),
    "TEXT_NAME_CHARS": ("error", "a skill name has a character the name table can't hold"),
    "TEXT_KEY_UNAVAILABLE": ("unavailable", "dialogue and description text need lane F9"),
    "TEXT_FIELD_UNKNOWN": ("error", "a text section has a key other than Name / Description / Text"),
    "SCRIPT_UNAVAILABLE": ("unavailable", "scripts need the script host (lanes B1 + B2b, order 3)"),
    "SCRIPT_MEMBER_UNAVAILABLE": ("unavailable", "a script uses an API member this Orpheus doesn't offer yet"),
    "SCRIPT_MEMBER_UNKNOWN": ("error", "a script uses a name that is not in the API"),
    "SCRIPT_FLOAT": ("error", "a decimal number in gameplay script code (whole numbers only: Scale(n, d))"),
    "FILES_LAYER": ("note", "files/ is the whole-file (legacy) layer: the game checks it, not this tool"),
    "TESTS_UNAVAILABLE": ("note", "tests/ need the test runner (lane D3, order 3)"),
    "FILE_UNEXPECTED": ("warning", "a file the game never reads (wrong folder or extension)"),
    "PLAN_REFUSED": ("error", "the game's planner refuses the combination (the code says why)"),
    "GAME_PLANNER_DIFFERS": ("error", "the game's own planner (--game-planner) gives another answer than this tool"),
    "PLAN_CONFLICT": ("error", "two mods set one field to different values: the player picks (D4)"),
    "DISC_MISSING": ("note", "no disc given: no before/after preview and no semantic checks"),
    "DISC_BAD": ("error", "the disc image is not Persona 3 FES (USA) or can't be read"),
    "DATA_FILE_NAME": ("error", "a data or text file name with spaces or other characters a plan can't carry"),
}

COLLECTIONS = {  # the tables of DESIGN-v2 §3.4: file stem -> (Collection, available in this schema, the lane that opens it)
    "skills": ("Skills", True, None), "personas": ("Personas", False, "order 2+, lane A1 rows (PERSONA #0-#2)"),
    "enemies": ("Enemies", False, "order 2+, lane A1 rows (UNIT #0/#1)"), "items": ("Items", False, "order 2+, lane A1 rows (ITEMTBL)"),
    "encounters": ("Encounters", False, "order 2+, lane A1 rows (ENCOUNT #0)"), "floors": ("Floors", False, "order 5, lane F7"),
    "shops": ("Shops", False, "order 5, lane F7"), "requests": ("Requests", False, "order 5, lane F7"), "fusion": ("Fusion", False, "order 5, lane F3"),
    "sociallinks": ("SocialLinks", False, "order 5, lanes F4/F9"), "balance": ("Balance", False, "order 5, lane F6"),
    "music": ("Music", False, "order 5, lane F10"), "text": ("Text", False, "order 5, lane F9"),
    "navigatorlines": ("NavigatorLines", False, "order 5, lane F1"), "run": ("Run", False, "order 5 (orpheus.run)"),
}
BY_NAME = {v[0]: k for k, v in COLLECTIONS.items()}
# Data.Skills fields of DESIGN-v2 §3.4 that the schema does not have yet (each needs its exposure row + reader set, lane A1)
PLANNED_SKILL_FIELDS = ["Element", "Kind", "Passive", "Cost", "Accuracy", "Critical", "Hits", "Targets", "Ailments", "AilmentChance", "Buffs",
                        "DamageFloor", "IsInBattleList", "Description"]
OPS = {"set": 1, "add": 2, "scale": 3, "atLeast": 4, "atMost": 5}
RENAMED = {"multiply": "scale = \"N/D\"", "mul": "scale = \"N/D\"", "times": "scale = \"N/D\"", "min": "atLeast", "max": "atMost",
           "minimum": "atLeast", "maximum": "atMost", "sub": "add (with a minus sign)", "subtract": "add (with a minus sign)",
           "plus": "add", "value": "set"}
MOD_KEYS = {"id", "name", "version", "api", "author", "description", "game", "needs", "after", "before", "conflicts", "save", "preview",
            "settings", "uses", "tables", "license", "homepage"}
ID_RE = re.compile(r"^[a-z0-9]+([._-][a-z0-9]+)*$")
FILE_NAME_RE = re.compile(r"^[A-Za-z0-9._-]+$")
NAME_MAX = 18  # MSG.TBL #1: 19 bytes with the terminating NUL (REVIEW §6.1)


class Diag:
    def __init__(self, code, file, line, text, hints=()):
        self.code = code
        self.severity = ERRORS[code][0]
        self.file = file
        self.line = line
        self.text = text
        self.hints = list(hints)


class Lowered:
    def __init__(self, folder):
        self.folder = folder
        self.id = os.path.basename(os.path.normpath(folder))
        self.version = "-"
        self.name = ""
        self.needs, self.after, self.before, self.conflicts = [], [], [], []
        self.patches = []   # dicts: serial row field op value num den expect exclusive at file line label
        self.diags = []
        self.members = []   # (member, file, line) data members the patches need
        self.rows = []      # row keys the patches touch
        self.has_scripts = False
        self.has_text = False

    def add(self, code, file, line, text, hints=()):
        self.diags.append(Diag(code, file, line, text, hints))


def norm_name(s):
    s = s.strip().lower().replace("'", "").replace("\u2019", "")
    s = re.sub(r"[^a-z0-9]+", "_", s).strip("_")
    return s


def title_of(key):
    part = key.split("/", 1)[1]
    m = re.match(r"^(.*)_([0-9a-f]{3})$", part)
    words = (m.group(1) if m else part).split("_")
    t = " ".join(w[:1].upper() + w[1:] for w in words)
    return t + (" (%s)" % m.group(2) if m else "")


class Names:
    """skill names <-> permanent keys: from the schema's keys, and the disc's names when a disc is given"""

    def __init__(self, schema, disc_names=None):
        self.schema = schema
        self.by_norm = {}
        self.display = {}
        rows = schema.skill_rows
        for key, i, cls, enum in rows:
            if key == "-":
                continue
            self.display[key] = title_of(key)
        if disc_names:
            for key, i, cls, enum in rows:
                if key != "-" and i in disc_names and disc_names[i] and not disc_names[i].startswith("0x"):
                    self.display[key] = disc_names[i]
        for key, i, cls, enum in rows:
            if key == "-":
                continue
            for n in {norm_name(key.split("/", 1)[1]), norm_name(self.display[key])}:
                self.by_norm.setdefault(n, []).append(key)

    def lookup(self, name):
        n = norm_name(name)
        keys = []
        for k in self.by_norm.get(n, []):
            if k not in keys:
                keys.append(k)
        return keys

    def suggest(self, name, n=3):
        usable = [self.display[k] for k, i, cls, e in self.schema.skill_rows if k != "-" and cls == 1]
        return difflib.get_close_matches(name, usable, n=n, cutoff=0.6)


def rel(folder, path):
    return os.path.relpath(path, folder).replace(os.sep, "/")


def _list_ids(m, key, low, toml_lines):
    v = m.get(key, [])
    if isinstance(v, str):
        v = [v]
    if not isinstance(v, list) or not all(isinstance(x, str) and ID_RE.match(x) for x in v):
        low.add("MOD_RELATION_BAD", "mod.toml", tomlscan.line_of(toml_lines, (key,)),
                "%s must be a list of mod ids, like %s = [\"kim.balance\"]" % (key, key))
        return []
    return list(v)


def read_manifest(low, cat, target, profile):
    path = os.path.join(low.folder, "mod.toml")
    if not os.path.isfile(path):
        for sub in sorted(os.listdir(low.folder)) if os.path.isdir(low.folder) else []:
            if os.path.isfile(os.path.join(low.folder, sub, "mod.toml")):
                low.add("MOD_NESTED", sub + "/mod.toml", 0, "the mod is one folder further down, in %s/" % sub,
                        ["Move everything in %s/ up one level (the zip was unpacked into an extra folder), or check that folder instead." % sub])
                return None
        low.add("MOD_TOML_MISSING", "mod.toml", 0, "this folder has no mod.toml, so it isn't a mod",
                ["Make one with `orpheus-mods new NAME`, or add mod.toml with id, name, version and api = 1."])
        return None
    try:
        with open(path, "rb") as fh:
            m, lines = tomlscan.load(fh.read())
    except tomlscan.TomlError as e:
        low.add("MOD_TOML_SYNTAX", "mod.toml", e.line, e.message, ["Fix the line; strings need quotes: name = \"My Mod\"."])
        return None
    for k in ("id", "name", "version", "api"):
        if k not in m:
            low.add("MOD_KEY_MISSING", "mod.toml", 0, "mod.toml has no %s" % k,
                    ["Every mod.toml starts with four lines: id = \"you.mod-name\", name = \"...\", version = \"1.0.0\", api = 1."])
    mid = m.get("id")
    if isinstance(mid, str):
        if ID_RE.match(mid) and len(mid) < 160:
            low.id = mid
        else:
            sug = re.sub(r"[^a-z0-9]+", "-", mid.lower()).strip("-") or "you.my-mod"
            low.id = sug
            low.add("MOD_ID_BAD", "mod.toml", tomlscan.line_of(lines, ("id",)), "the id \"%s\" may only use a-z, 0-9 and . - _ between them" % mid,
                    ["Try id = \"%s\" (lower case; it is yours forever, so pick it once)." % sug])
    elif "id" in m:
        low.add("MOD_ID_BAD", "mod.toml", tomlscan.line_of(lines, ("id",)), "id must be text in quotes", ["id = \"you.my-mod\""])
    ver = m.get("version")
    if isinstance(ver, str) and ver and len(ver) < 48 and " " not in ver:
        low.version = ver
    elif "version" in m:
        low.add("MOD_VERSION_BAD", "mod.toml", tomlscan.line_of(lines, ("version",)), "version must be short text in quotes, like \"1.0.0\"",
                ["version = \"1.0.0\""])
    if "api" in m and (m["api"] != 1 or isinstance(m["api"], bool)):
        low.add("MOD_API", "mod.toml", tomlscan.line_of(lines, ("api",)), "api = %r: this Orpheus speaks Orpheus Mods api = 1" % (m["api"],),
                ["api = 1"])
    low.name = m.get("name") if isinstance(m.get("name"), str) else low.id
    for k in m:
        if k not in MOD_KEYS:
            close = difflib.get_close_matches(k, sorted(MOD_KEYS), n=1)
            low.add("MOD_KEY_UNKNOWN", "mod.toml", tomlscan.line_of(lines, (k,)), "mod.toml has a key \"%s\" the tools don't know%s" %
                    (k, ". Did you mean \"%s\"?" % close[0] if close else ""), ["Unknown keys are ignored."])
    if "game" in m and m["game"] != "p3fes-us":
        low.add("MOD_GAME", "mod.toml", tomlscan.line_of(lines, ("game",)), "game = %r: the only game is \"p3fes-us\"" % (m["game"],),
                ["Remove the line (p3fes-us is the default)."])
    low.needs = _list_ids(m, "needs", low, lines)
    low.after = _list_ids(m, "after", low, lines)
    low.before = _list_ids(m, "before", low, lines)
    low.conflicts = _list_ids(m, "conflicts", low, lines)
    if "save" in m:
        if m["save"] == "cosmetic":
            low.add("MOD_SAVE_CLAIM", "mod.toml", tomlscan.line_of(lines, ("save",)),
                    "save = \"cosmetic\" is a claim that must be proven (no gameplay reads anything this mod changes); nothing is proven "
                    "cosmetic in this Orpheus yet",
                    ["Remove the line: the tools decide (unknown means managed saves: your mod saves to its own slots, the ordinary "
                     "card stays untouched)."])
        elif m["save"] not in ("auto", "managed"):
            low.add("MOD_SAVE_VALUE", "mod.toml", tomlscan.line_of(lines, ("save",)), "save = %r is not auto, managed or cosmetic" % (m["save"],),
                    ["Remove the line (auto is the default)."])
    uses = m.get("uses", [])
    if isinstance(uses, list):
        for u in uses:
            if not isinstance(u, str) or not cat.available(u, target, profile):
                lane = cat.lane(u) if isinstance(u, str) and u in cat.rows else None
                low.add("MOD_USES_UNAVAILABLE", "mod.toml", tomlscan.line_of(lines, ("uses",)),
                        "uses = [\"%s\"]: that provider isn't available in this Orpheus (%s profile, %s)%s" %
                        (u, profile, target, ". It is in the catalogue for other profiles (%s)" % cat.rows[u]["profiles"] if lane else
                         ". It arrives with order 5 (orpheus.run, orpheus.travel, ... are planned providers)"))
    if "settings" in m:
        low.add("MOD_SETTINGS_UNAVAILABLE", "mod.toml", tomlscan.line_of(lines, ("settings",)),
                "[settings] isn't available in this Orpheus: the Config page arrives with order 3, lane X24",
                ["Remove the [settings] tables for now, or keep them and wait for X24 (the game refuses the mod until then)."])
    if "tables" in m:
        low.add("MOD_TABLES_UNAVAILABLE", "mod.toml", tomlscan.line_of(lines, ("tables",)),
                "[tables] (Mod.Data, mod-owned tables) isn't available in this Orpheus yet (lanes A2 + D1)")
    return m


class Ctx:
    def __init__(self, low, schema, names, cat, target, profile):
        self.low, self.schema, self.names, self.cat, self.target, self.profile = low, schema, names, cat, target, profile
        self.serial = 0


def resolve_row(cx, section, file, line):
    """a section name -> a skill row key, or None (a diagnostic was added)"""
    low, sch = cx.low, cx.schema
    if section.startswith("key:"):
        key = section[4:]
    elif section.startswith("group:"):
        low.add("DATA_GROUP_UNAVAILABLE", file, line, "[\"%s\"]: groups aren't available in this Orpheus yet (expanded on pristine "
                "membership, a later A1/A2 increment)" % section, ["Patch each skill by name for now: [Agi], [Agilao], ..."])
        return None
    else:
        keys = cx.names.lookup(section)
        usable = [k for k in keys if sch.find_row(k) and sch.find_row(k)[2] in (1, 2)]
        if not keys:
            sug = cx.names.suggest(section)
            low.add("DATA_ROW_UNKNOWN", file, line, "there is no skill \"%s\"%s" % (section, ". Did you mean %s?" % " or ".join(
                "\"%s\"" % s for s in sug) if sug else ""),
                ["Use the skill's name as the game shows it ([Agi]) or its permanent key ([\"key:skill/agi\"])."])
            return None
        if len(usable) > 1:
            low.add("DATA_ROW_AMBIGUOUS", file, line, "%d skills are called \"%s\" (%s): this means %s" % (
                len(usable), section, ", ".join(usable), usable[0]),
                ["Name the one you mean by its key: [\"key:%s\"]." % usable[-1]])
        key = usable[0] if usable else keys[0]
    row = sch.find_row(key)
    if row is None:
        sug = cx.names.suggest(key.split("/", 1)[-1])
        low.add("DATA_ROW_UNKNOWN", file, line, "there is no skill with the key %s%s" % (key, ". Did you mean %s?" % " or ".join(
            "\"%s\"" % s for s in sug) if sug else ""), ["Keys look like skill/agi (lower case, _ between words)."])
        return None
    if row[2] not in (1, 2):
        from planner import row_class_words
        low.add("DATA_ROW_NOT_ID", file, line, "%s (%s) is %s" % (key, row[3], row_class_words(row[2])),
                ["Pick a real skill: these rows exist in the game's tables but no mod may address them."])
        return None
    if row[1] >= sch.skill_rows_count:
        low.add("DATA_ROW_PASSIVE", file, line, "%s is a passive skill: it has a name and attributes but no SKILL #1 row, so no Power" %
                cx.names.display.get(key, key), ["Passive skills can't be changed with data patches in this Orpheus."])
        return None
    return key


def lower_field(cx, key, label, fname, val, file, lines, path, exclusive):
    low, sch = cx.low, cx.schema
    line = tomlscan.line_of(lines, path)
    f = sch.find_field(fname)
    if fname == "Name":
        low.add("DATA_FIELD_NAME", file, line, "%s.Name is text: names go in text/skills.toml, not in data/" % label,
                ["Move it to text/skills.toml:  [%s]  Name = \"...\"" % label])
        return
    if f is None:
        if fname in PLANNED_SKILL_FIELDS:
            low.add("DATA_FIELD_UNAVAILABLE", file, line, "Skills.%s.%s isn't available in this Orpheus yet: each field needs its exposure "
                    "row and reader set (lane A1) before the publisher can write it" % (label, fname),
                    ["Remove the line for now. Fields you can patch today: " + ", ".join(x[0] for x in sch.fields if x[4] and x[2] == "skills.journey") + "."])
            return
        known = [x[0] for x in sch.fields] + PLANNED_SKILL_FIELDS
        close = difflib.get_close_matches(fname, known, n=1, cutoff=0.6)
        low.add("DATA_FIELD_UNKNOWN", file, line, "%s has no field \"%s\".%s" % (label, fname, " Did you mean \"%s\"?" % close[0] if close else ""),
                ["Skills have: " + ", ".join("%s%s" % (x[0], " (patchable)" if x[4] else " (read-only)") for x in sch.fields if x[0] != "Name")
                 + ", and later " + ", ".join(PLANNED_SKILL_FIELDS[:6]) + ", ..."])
        return
    if not f[4]:
        low.add("DATA_FIELD_READONLY", file, line, "Skills.%s.%s can be read but not changed in this Orpheus (%s has no exposure row yet: "
                "lane A1 adds one with its reader set)" % (label, fname, f[1]), ["Remove the line."])
        return
    ops = []
    if isinstance(val, dict):
        for op, v in val.items():
            sub = path + (op,)
            oline = tomlscan.line_of(lines, sub)
            if op == "expect" or op == "exclusive":
                continue
            if op not in OPS:
                if op in RENAMED:
                    low.add("DATA_OP_RENAMED", file, oline, "%s.%s is spelled %s.%s in Orpheus Mods" % (fname, op, fname, RENAMED[op]),
                            ["Operations: = (set), .add, .scale = \"N/D\", .atLeast, .atMost."])
                else:
                    close = difflib.get_close_matches(op, list(OPS), n=1)
                    low.add("DATA_OP_UNKNOWN", file, oline, "\"%s.%s\": %s is not an operation%s" % (fname, op, op,
                            ". Did you mean .%s?" % close[0] if close else ""),
                            ["Operations: = (set), .add, .scale = \"N/D\", .atLeast, .atMost (and .expect = the disc value you saw)."])
                continue
            ops.append((op, v, oline))
        expect = val.get("expect")
        excl = exclusive or val.get("exclusive") is True
        if "exclusive" in val and not isinstance(val["exclusive"], bool):
            low.add("DATA_VALUE_TYPE", file, tomlscan.line_of(lines, path + ("exclusive",)), "%s.exclusive must be true or false" % fname)
        if expect is not None and (isinstance(expect, bool) or not isinstance(expect, int)):
            low.add("DATA_VALUE_TYPE", file, tomlscan.line_of(lines, path + ("expect",)),
                    "%s.expect must be a whole number (the value you saw on the disc)" % fname)
            expect = None
    else:
        ops.append(("set", val, line))
        expect, excl = None, exclusive
    for op, v, oline in ops:
        p = {"row": key, "field": fname, "op": OPS[op], "value": 0, "num": 0, "den": 0, "expect": expect, "exclusive": excl,
             "file": file, "line": oline, "label": label}
        if op == "scale":
            if isinstance(v, bool) or not isinstance(v, (int, str)):
                low.add("DATA_SCALE_BAD", file, oline, "%s.scale must be a fraction in quotes, like \"5/4\" (x 1.25)" % fname)
                continue
            m = re.fullmatch(r"\s*(-?\d+)\s*/\s*(-?\d+)\s*", v) if isinstance(v, str) else None
            if isinstance(v, int):
                num, den = v, 1
            elif m:
                num, den = int(m.group(1)), int(m.group(2))
            else:
                low.add("DATA_SCALE_BAD", file, oline, "%s.scale = %r is not a fraction \"N/D\"" % (fname, v),
                        ["Write .scale = \"3/2\" for x1.5, \"1/2\" for half."])
                continue
            if abs(num) > 1000000 or abs(den) > 1000000:
                low.add("DATA_SCALE_BAD", file, oline, "%s.scale = %r: N and D must each be at most 1000000" % (fname, v))
                continue
            p["num"], p["den"] = num, den
        else:
            if isinstance(v, float):
                low.add("DATA_VALUE_FRACTION", file, oline, "%s = %s: data values are whole numbers" % (fname, v),
                        ["For a fraction of the value use .scale: %s.scale = \"%s\" (one rounding toward zero at the end)." % (
                            fname, _frac(v))])
                continue
            if isinstance(v, bool) or not isinstance(v, int):
                hint = "write %s without quotes" % v if isinstance(v, str) and re.fullmatch(r"-?\d+", v) else "a whole number, like %s = 60" % fname
                low.add("DATA_VALUE_TYPE", file, oline, "%s needs a whole number, not %s" % (fname, _typename(v)), [hint[:1].upper() + hint[1:] + "."])
                continue
            if v < -(1 << 63) or v >= (1 << 63):
                low.add("DATA_VALUE_TYPE", file, oline, "%s = %d is far outside any field's range" % (fname, v))
                continue
            p["value"] = v
        cx.serial += 1
        p["serial"] = cx.serial
        low.patches.append(p)
        if key not in low.rows:
            low.rows.append(key)
        if not any(mm[0] == f[1] for mm in low.members):
            low.members.append((f[1], file, oline))


def _frac(v):
    from fractions import Fraction
    fr = Fraction(v).limit_denominator(100)
    return "%d/%d" % (fr.numerator, fr.denominator)


def _typename(v):
    if isinstance(v, bool):
        return "true/false"
    if isinstance(v, str):
        return "text (\"%s\")" % v
    if isinstance(v, list):
        return "a list"
    if isinstance(v, dict):
        return "a table"
    return type(v).__name__


def lower_data_file(cx, path):
    low = cx.low
    file = rel(low.folder, path)
    stem = os.path.splitext(os.path.basename(path))[0]
    if not FILE_NAME_RE.match(os.path.basename(path)):
        low.add("DATA_FILE_NAME", file, 0, "the file name \"%s\" may only use letters, digits and . - _" % os.path.basename(path),
                ["Rename it, e.g. %s" % re.sub(r"[^A-Za-z0-9._-]+", "_", os.path.basename(path))])
        return
    try:
        with open(path, "rb") as fh:
            tree, lines = tomlscan.load(fh.read())
    except tomlscan.TomlError as e:
        low.add("MOD_TOML_SYNTAX", file, e.line, e.message, ["Fix the line; data lines look like  Power = 60  under a [Skill] header."])
        return
    default = COLLECTIONS.get(stem.lower().replace("_", "").replace("-", ""))
    for top, val in tree.items():
        line = tomlscan.line_of(lines, (top,))
        if not isinstance(val, dict):
            low.add("DATA_TOP_VALUE", file, line, "%s = ... is outside any [section]: say which %s it belongs to" % (
                top, "skill" if default and default[0] == "Skills" else "row"), ["Put it under a header:  [Agi]  then  %s = ..." % top])
            continue
        if top == "new":
            low.add("DATA_NEW_ROW_UNAVAILABLE", file, line, "New skills aren't available in this Orpheus (lane F8): free rows are zero until a "
                    "compatible set of ids is attested", ["Change an existing skill instead."])
            continue
        scenario = None
        if top in ("Journey", "Answer"):
            if top == "Answer":
                low.add("DATA_SCENARIO_UNAVAILABLE", file, line, "[Answer...]: The Answer has no data schema in this build (Journey only; "
                        "Journey and The Answer are not substitutes)", ["Use [Journey.<Skill>] or no scenario (Journey)."])
                continue
            scenario = top
            entries = val
        else:
            entries = {top: val}
        for name, rowval in entries.items():
            base = (scenario, name) if scenario else (name,)
            coll = default[0] if default else None
            items = [(name, rowval, base)]
            if name in BY_NAME and isinstance(rowval, dict):  # [Skills.Agi]: the section names its table
                coll = name
                items = [(n2, v2, base + (n2,)) for n2, v2 in rowval.items()]
            if coll is None:
                close = difflib.get_close_matches(stem.lower(), list(COLLECTIONS), n=1, cutoff=0.6)
                low.add("DATA_FILE_UNKNOWN", file, tomlscan.line_of(lines, base), "[%s] doesn't say which table it changes, and \"%s\" "
                        "is not a table name%s" % (name, os.path.basename(path), " (did you mean %s.toml?)" % close[0] if close else ""),
                        ["Name the table in the header ([Skills.%s]) or put the section in data/skills.toml." % name])
                continue
            stemkey = BY_NAME[coll]
            if not COLLECTIONS[stemkey][1]:
                low.add("DATA_COLLECTION_UNAVAILABLE", file, tomlscan.line_of(lines, base), "Data.%s can't be patched in this Orpheus yet: it "
                        "arrives with %s" % (coll, COLLECTIONS[stemkey][2]), ["Data.Skills (Power) is the first patchable table."])
                continue
            for rname, rv, rpath in items:
                rline = tomlscan.line_of(lines, rpath)
                if not isinstance(rv, dict):
                    low.add("DATA_TOP_VALUE", file, rline, "%s = ... is not inside a skill's section" % rname,
                            ["Write it under a header:  [Agi]  then  Power = ..."])
                    continue
                key = resolve_row(cx, rname, file, rline)
                if key is None:
                    continue
                label = cx.names.display.get(key, rname)
                excl = rv.get("exclusive") is True
                for fname, fv in rv.items():
                    if fname == "exclusive" and isinstance(fv, bool):
                        continue
                    lower_field(cx, key, label, fname, fv, file, lines, rpath + (fname,), excl)


def lower_text_file(cx, path):
    low = cx.low
    file = rel(low.folder, path)
    low.has_text = True
    try:
        with open(path, "rb") as fh:
            tree, lines = tomlscan.load(fh.read())
    except tomlscan.TomlError as e:
        low.add("MOD_TOML_SYNTAX", file, e.line, e.message)
        return
    name_needed = None
    for top, val in tree.items():
        line = tomlscan.line_of(lines, (top,))
        if top.startswith("msg:") or (isinstance(val, dict) and any(str(k).startswith("Page") for k in val)):
            low.add("TEXT_KEY_UNAVAILABLE", file, line, "dialogue lines (\"%s\") aren't available in this Orpheus: text spans arrive with "
                    "order 5, lane F9" % top, ["Keep dialogue in a separate mod folder until F9; skill names (text/skills.toml) come first (A4)."])
            continue
        entries = val.items() if top == "Skills" and isinstance(val, dict) else [(top, val)]
        for rname, rv in entries:
            rpath = (top, rname) if top == "Skills" else (top,)
            rline = tomlscan.line_of(lines, rpath)
            if not isinstance(rv, dict):
                low.add("DATA_TOP_VALUE", file, rline, "%s = ... is outside any [section]" % rname, ["Write  [Agi]  then  Name = \"...\""])
                continue
            key = resolve_row(cx, rname, file, rline) if True else None
            if key is None:
                continue
            for k, v in rv.items():
                kl = tomlscan.line_of(lines, rpath + (k,))
                if k == "Name":
                    if not isinstance(v, str):
                        low.add("DATA_VALUE_TYPE", file, kl, "Name needs text in quotes, not %s" % _typename(v))
                        continue
                    raw = v.encode("utf-8")
                    if any(ch < 0x20 or ch > 0x7e for ch in raw) or "{" in v or "}" in v:
                        low.add("TEXT_NAME_CHARS", file, kl, "Name = \"%s\": skill names may use plain ASCII letters, digits, spaces and "
                                "punctuation only (no tags, accents or symbols the name table can't hold)" % v)
                        continue
                    if len(raw) > NAME_MAX:
                        low.add("TEXT_NAME_TOO_LONG", file, kl, "Name = \"%s\" is %d bytes; a skill name holds at most %d (MSG.TBL: 19 bytes "
                                "with the end mark)" % (v, len(raw), NAME_MAX), ["Shorten it by %d." % (len(raw) - NAME_MAX)])
                        continue
                    name_needed = name_needed or (file, kl)
                elif k == "Description":
                    low.add("TEXT_KEY_UNAVAILABLE", file, kl, "skill descriptions (help/datSkillHelp.bmd) aren't available in this Orpheus: they "
                            "arrive with order 5, lane F9")
                else:
                    low.add("TEXT_FIELD_UNKNOWN", file, kl, "text sections have Name (and later Description), not \"%s\"" % k)
    if name_needed:
        lane = cx.cat.lane("data.skills.name") or "lane A4"
        if not cx.cat.available("data.skills.name", cx.target, cx.profile):
            low.add("TEXT_NAME_UNAVAILABLE", name_needed[0], name_needed[1], "Data.Skills.Name isn't available in this Orpheus (%s profile, %s). "
                    "It arrives with %s (names through the same publisher as Power)." % (cx.profile, cx.target, lane),
                    ["check validates the names now (length, characters); the game refuses the mod until then."])


LUA_TOKEN = re.compile(r"--\[\[.*?\]\]|--[^\n]*|\"(?:\\.|[^\"\\\n])*\"|'(?:\\.|[^'\\\n])*'|\[\[.*?\]\]", re.S)
MEMBER_RE = re.compile(r"(?<![\w.:])(" + "|".join(caps.ROOTS) + r")\s*([.:])\s*([A-Za-z_]\w*)")
FLOAT_RE = re.compile(r"(?<![\w.])\d+\.\d+(?![\w.])")


def lower_script(cx, path):
    low = cx.low
    file = rel(low.folder, path)
    low.has_scripts = True
    with open(path, "rb") as fh:
        text = fh.read().decode("utf-8", "replace")
    code = LUA_TOKEN.sub(lambda m: re.sub(r"[^\n]", " ", m.group(0)), text)
    low.add("SCRIPT_UNAVAILABLE", file, 0, "%s is a script: scripts need the script host (the restricted interpreter, lane B1, and its "
            "bindings, lane B2b; order 3), which this Orpheus doesn't have yet" % file,
            ["check lists below what the script uses and when each part arrives. Data patches (data/*.toml) work without a script."])
    seen = set()
    for m in MEMBER_RE.finditer(code):
        root, member = m.group(1), m.group(3)
        if root == "Member":
            continue
        name = root + "." + member
        line = code.count("\n", 0, m.start()) + 1
        if name in seen:
            continue
        seen.add(name)
        ok, why = caps.member_status(name, cx.cat, cx.target, cx.profile)
        if ok is None:
            close = difflib.get_close_matches(name, list(caps.PLANNED), n=1, cutoff=0.75)
            low.add("SCRIPT_MEMBER_UNKNOWN", file, line, "%s isn't in the Orpheus Mods API%s" % (name, ". Did you mean %s?" % close[0] if close else ""),
                    ["The API reference: docs/mods/index.md."])
        elif not ok:
            low.add("SCRIPT_MEMBER_UNAVAILABLE", file, line, "%s isn't available in this Orpheus (%s profile). %s" % (name, cx.profile, why),
                    ["Remove it, or guard it:  if Mod:Has(\"%s\") then ... end" % name])
    for m in FLOAT_RE.finditer(code):
        line = code.count("\n", 0, m.start()) + 1
        low.add("SCRIPT_FLOAT", file, line, "%s is a decimal number: gameplay scripts use whole numbers only (owner decision N1)" % m.group(0),
                ["Write Scale(x, 13, 10) instead of x * 1.3 (exact, one rounding toward zero)."])
        break


KNOWN_TOP = {"mod.toml", "README.txt", "README.md", "LICENSE", "LICENSE.txt", "CHANGELOG.md", "data.luau", "main.luau", ".gitignore"}
KNOWN_DIRS = {"data", "text", "scenes", "lib", "tests", "assets", "schema", "files", ".vscode", ".git"}


def lower_mod(folder, schema, names, cat, target, profile):
    low = Lowered(folder)
    m = read_manifest(low, cat, target, profile)
    if m is None:
        return low
    cx = Ctx(low, schema, names, cat, target, profile)
    data_dir = os.path.join(folder, "data")
    if os.path.isdir(data_dir):
        for f in sorted(os.listdir(data_dir)):
            p = os.path.join(data_dir, f)
            if f.lower().endswith(".toml") and os.path.isfile(p):
                lower_data_file(cx, p)
            elif os.path.isfile(p):
                low.add("FILE_UNEXPECTED", rel(folder, p), 0, "data/ holds .toml files; the game never reads %s" % f,
                        ["Rename it to .toml if it is a patch file (some editors add .txt)." if f.lower().endswith(".toml.txt") else
                         "Move or remove it."])
    text_dir = os.path.join(folder, "text")
    if os.path.isdir(text_dir):
        for f in sorted(os.listdir(text_dir)):
            p = os.path.join(text_dir, f)
            if f.lower().endswith(".toml") and os.path.isfile(p):
                lower_text_file(cx, p)
    if os.path.isfile(os.path.join(folder, "data.luau")):
        low.add("DATA_LUAU_UNAVAILABLE", "data.luau", 0, "data.luau needs the restricted interpreter (lane B1), which this Orpheus doesn't "
                "have yet", ["Write the same patches as data/*.toml (Patch.Add(Data.Skills.Agi, \"Power\", 5) is  [Agi]  Power.add = 5)."])
    scripts = []
    for top in ("main.luau",):
        if os.path.isfile(os.path.join(folder, top)):
            scripts.append(os.path.join(folder, top))
    for sub in ("scenes", "lib"):
        d = os.path.join(folder, sub)
        if os.path.isdir(d):
            for root, dirs, files in os.walk(d):
                dirs.sort()
                for f in sorted(files):
                    if f.endswith(".luau"):
                        scripts.append(os.path.join(root, f))
    for s in scripts:
        lower_script(cx, s)
    if os.path.isdir(os.path.join(folder, "files")):
        low.add("FILES_LAYER", "files/", 0, "files/ replaces whole game files (the legacy layer): the game's own check admits it, this tool "
                "doesn't look inside", ["Prefer data/*.toml patches: they merge with other mods field by field."])
    if os.path.isdir(os.path.join(folder, "tests")):
        low.add("TESTS_UNAVAILABLE", "tests/", 0, "tests/ run with `orpheus-mods test` (the test runner, lane D3, order 3); not yet")
    for f in sorted(os.listdir(folder)):
        p = os.path.join(folder, f)
        if os.path.isfile(p) and f not in KNOWN_TOP and not f.startswith("."):
            low.add("FILE_UNEXPECTED", f, 0, "%s isn't part of a mod (the game never reads it)%s" % (
                f, "; launch scripts are made on your own machine, never shared" if f.lower().endswith((".cmd", ".bat", ".sh")) else ""),
                ["`orpheus-mods pack` leaves it out." if not f.lower().endswith((".cmd", ".bat", ".sh", ".exe")) else
                 "Delete it: never run a Play.cmd that came with a download."])
        elif os.path.isdir(p) and f not in KNOWN_DIRS:
            close = difflib.get_close_matches(f.lower(), sorted(KNOWN_DIRS), n=1, cutoff=0.6)
            low.add("FILE_UNEXPECTED", f + "/", 0, "the folder %s/ isn't part of a mod%s" % (f, " (did you mean %s/?)" % close[0] if close else ""),
                    ["Mod folders: data/, text/, scenes/, lib/, tests/, assets/, files/."])
    for member, file, line in low.members:
        if not cat.available(member, target, profile):
            lane = cat.lane(member) or "a later lane"
            low.add("DATA_MEMBER_UNAVAILABLE", file, line, "Data.Skills.%s isn't available in this Orpheus (%s profile, %s). It arrives with %s "
                    "(the publisher that writes SKILL #1)." % (member.split(".")[-1].title().replace("_", ""), profile, target, lane),
                    ["check, plan --explain and the before -> after preview work now; the game refuses the mod until then."])
    if not low.patches and not low.has_scripts and not low.has_text and not any(d.severity == "error" for d in low.diags) and \
            not os.path.isdir(os.path.join(folder, "files")):
        low.add("MOD_EMPTY", "mod.toml", 0, "the mod changes nothing yet", ["Add data/skills.toml with  [Agi]  Power = 60."])
    return low


def plan_lines(low, rank):
    """the mod as plan-input lines (docs/p3/MODAPI-DATA.md §2)"""
    src = ["source", "data", low.id, low.version, "rank=%d" % rank]
    if low.needs:
        src.append("requires=" + ",".join(low.needs))
    if low.after:
        src.append("after=" + ",".join(low.after))
    if low.before:
        src.append("before=" + ",".join(low.before))
    if low.conflicts:
        src.append("incompatible=" + ",".join(low.conflicts))
    out = [" ".join(src)]
    for p in low.patches:
        v = "%d/%d" % (p["num"], p["den"]) if p["op"] == 3 else "%d" % p["value"]
        parts = ["patch", "%d" % p["serial"], p["row"], p["field"], ["?", "set", "add", "scale", "atLeast", "atMost"][p["op"]], v,
                 "at=%s:%d" % (p["file"], p["line"])]
        if p["expect"] is not None:
            parts.append("expect=%d" % p["expect"])
        if p["exclusive"]:
            parts.append("exclusive")
        out.append(" ".join(parts))
    return out
