"""orpheus-mods: make, check, preview, explain, pack and diagnose Orpheus mods (docs/mods/commands.md; docs/p3/MODAPI-TOOL.md).

    orpheus-mods new NAME [--template number|names|countdown] [--id ID] [--dir PARENT]
    orpheus-mods check [MOD...] [--disc ISO | --pristine FILE] [--profile P] [--target T]
    orpheus-mods plan [MOD...] [--explain] [--choices FILE] [--pick ROW FIELD MOD] [--write-input FILE] [--canonical]
    orpheus-mods plan --input FILE [--explain] [--canonical]
    orpheus-mods pack [MOD] [--out DIR] [--force]
    orpheus-mods doctor [MOD...] [--disc ISO] [--show-paths]
    orpheus-mods docs --out DIR [--check]
    orpheus-mods extract GAME/PATH... --disc ISO [--out FOLDER]       (whole-file mods: a game file from your own disc, at its disc path)
    orpheus-mods edit FILE --at OFFSET (--u8|--s8|--u16|--s16|--u32|--s32 VALUE | --text TEXT --size N)
    orpheus-mods play FOLDER [--game P3PC] [--seconds N]              (the game with FOLDER through the mods gate, dev profile, own saves)
    orpheus-mods skills [NAME...] --disc ISO                          (each skill's id, name, Power and where they are in the game files)
    orpheus-mods texture-pack DUMP KEY... --out PACK                  (copy dumped textures into a pack folder under the names the game matches)

Exit codes: 0 = fine (check: playable in this Orpheus), 3 = valid but uses something this Orpheus doesn't offer yet (planning and preview
only), 1 = refused (errors, a conflict, a planner refusal), 2 = usage. Nothing here starts the game or writes outside the paths named."""
import argparse
import hashlib
import io
import os
import platform
import re
import shutil
import struct
import sys
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
if HERE not in sys.path:
    sys.path.insert(0, HERE)

import caps  # noqa: E402
import datafiles  # noqa: E402
import disc as discmod  # noqa: E402
import filemods  # noqa: E402
import lower  # noqa: E402
import planner  # noqa: E402

TOOL_VERSION = "0.2 (order 2, D1/D2: whole-file mods: check, extract, edit, play; data mods: check, preview, explain, pack)"
CONSTRAINT_WORDS = {
    "power.percent": "Power is a percent of HP for this skill",
    "power.random": "this skill heals a random amount up to Power",
    "power.signed": "a negative Power is not less damage",
    "power.unread": "the game doesn't read Power for this kind of skill, so a change would do nothing",
    "power.weapon": "a weapon skill's damage comes from the attack stat, not from Power",
    "power.fullheal": "100 means 'full heal' for this skill; a change across 100 changes what the skill is",
}


def host_target():
    sysname = platform.system()
    bits64 = struct.calcsize("P") == 8
    if sysname == "Windows":
        return "w64" if bits64 else "w32"
    if "ANDROID_ROOT" in os.environ:
        return "android"
    return "l64" if bits64 else "lx"


class Env:
    def __init__(self, args):
        self.schema = planner.default_schema()
        self.cat = caps.Catalogue()
        self.profile = getattr(args, "profile", None) or "player"
        self.target = getattr(args, "target", None) or host_target()
        self.disc = None
        self.disc_names = None
        self.pristine_rows = None   # id -> {field: value}
        self.pristine_file = None   # [(row, {field: value})]
        self.elf_sha256 = "-"
        self.disc_error = None
        self.game_planner = getattr(args, "game_planner", None) or os.environ.get("ORPHEUS_MODS_GAME_PLANNER")
        disc_path = getattr(args, "disc", None) or os.environ.get("ORPHEUS_MODS_DISC")
        pfile = getattr(args, "pristine", None)
        if pfile:
            self.pristine_file, names = read_pristine_file(pfile)
            self.disc_names = names or None
        elif disc_path:
            try:
                d = discmod.Disc(disc_path)
                self.elf_sha256 = d.check()
                self.pristine_rows = discmod.skill_rows(d, self.schema)
                self.disc_names = discmod.skill_names(d)
                d.close()
                self.disc = True
            except discmod.DiscError as e:
                self.disc_error = str(e)
        self.names = lower.Names(self.schema, self.disc_names)

    def pristine_for(self, key):
        if self.pristine_file is not None:
            for row, vals in self.pristine_file:
                if row == key:
                    return vals
            return None
        if self.pristine_rows is not None:
            r = self.schema.find_row(key)
            return self.pristine_rows.get(r[1]) if r else None
        return None

    @property
    def has_pristine(self):
        return self.pristine_file is not None or self.pristine_rows is not None


def read_pristine_file(path):
    """test values shaped like the media's (the corpus convention): `pristine ROW F=V...` and `name ROW TEXT` lines"""
    rows, names = [], {}
    sch = planner.default_schema()
    with open(path, "r", encoding="utf-8") as fh:
        for line in fh:
            t = line.split()
            if not t or t[0].startswith("#"):
                continue
            if t[0] == "pristine":
                rows.append((t[1], {k: int(v) for k, v in (x.split("=", 1) for x in t[2:])}))
            elif t[0] == "name" and len(t) >= 3:
                r = sch.find_row(t[1])
                if r:
                    names[r[1]] = line.split(None, 2)[2].rstrip("\n")
    return rows, names


def read_choices(path):
    out = []
    if path and os.path.isfile(path):
        with open(path, "r", encoding="utf-8") as fh:
            for line in fh:
                t = line.split()
                if len(t) == 5 and t[0] == "choice":
                    out.append(tuple(t[1:]))
    return out


def build_input(env, mods, choices):
    lines = ["orpheus-plan-input 1", "# lowered by orpheus-mods from the mod folders; pristine values from the player's disc (or test values)",
             "limit data=1", "disc SLUS-21621 %s" % env.elf_sha256, "schema %s" % env.schema.sha256]
    rows = []
    for low in mods:
        for r in low.rows:
            if r not in rows:
                rows.append(r)
    for r in rows:
        vals = env.pristine_for(r)
        if vals:
            lines.append("pristine %s %s" % (r, " ".join("%s=%d" % kv for kv in vals.items())))
    for i, low in enumerate(mods):
        if low.patches:  # a mod with no data patch is no data source (scripts and text have no plan kind yet)
            lines += lower.plan_lines(low, i + 1)
    for ch in choices:
        lines.append("choice %s %s %s %s" % ch)
    return "\n".join(lines) + "\n"


def fmt_diag(mod_id, d, width):
    sev = {"error": "ERROR", "unavailable": "UNAVAILABLE", "warning": "WARNING", "note": "NOTE"}[d.severity]
    where = d.file + (":%d" % d.line if d.line else "")
    head = "%-12s %s  %s  %s  [%s]" % (sev, mod_id, where, d.text, d.code)
    out = [head]
    for h in d.hints:
        out.append(" " * 13 + h)
    return out


def map_refusal(env, mods, plan):
    """a planner refusal as a diagnostic at the first source line it names"""
    text = plan.refusal
    m = re.search(r"([A-Za-z0-9._:+-]+) \((?:set|add|scale|atLeast|atMost) [^)]* at ([^ ):]+):(\d+)\)", text)
    owner, file, line = (m.group(1), m.group(2), int(m.group(3))) if m else (mods[0].id if mods else "-", "", 0)
    code = "PLAN_CONFLICT" if plan.code == planner.ERR_FIELD else "PLAN_REFUSED"
    friendly = friendly_refusal(env, plan, mods)
    hints = []
    if friendly:
        hints.append("The game's planner says: %s: %s" % (planner.code_name(plan.code), text))
        msg = friendly
    else:
        msg = "%s: %s" % (planner.code_name(plan.code), text)
    if plan.code == planner.ERR_FIELD and plan.conflict_digest:
        hints.append("Pick one value: `orpheus-mods plan ... --explain` shows the choice; `--pick %s %s MOD` records it." % (
            plan.conflict_row, plan.conflict_field))
    return owner, lower.Diag(code, file or "-", line, msg, hints)


def label_of(env, key):
    return env.names.display.get(key, key)


def friendly_refusal(env, plan, mods):
    t = plan.refusal
    m = re.search(r"(skill/\S+) (\w+) must be between (-?\d+) and (-?\d+)", t)
    if plan.code == planner.ERR_DATA_VALUE and m:
        v = re.search(r"\((?:set|atLeast|atMost) (-?\d+)", t)
        return "%s %s must be between %s and %s (it is stored as a 16-bit number). You wrote %s." % (
            label_of(env, m.group(1)), m.group(2), m.group(3), m.group(4), v.group(1) if v else "?")
    m = re.search(r"(skill/\S+) (\w+) would be (-?\d+) \(pristine (-?\d+)\), which breaks constraint (\S+) \(when ([^:]+): ([^)]+)\)", t)
    if plan.code == planner.ERR_DATA_SEMANTIC and m:
        return "%s %s would be %s (disc %s), but %s (%s: %s)." % (label_of(env, m.group(1)), m.group(2), m.group(3), m.group(4),
                                                                CONSTRAINT_WORDS.get(m.group(5), "a rule of the game"), m.group(5), m.group(7))
    m = re.search(r"expects (skill/\S+) (\w+) to be (-?\d+) in the pristine data, but it is (-?\d+)", t)
    if plan.code == planner.ERR_DATA_STALE and m:
        return "%s %s.expect = %s, but your disc has %s: the mod was made for other data. Check the value and update .expect." % (
            label_of(env, m.group(1)), m.group(2), m.group(3), m.group(4))
    m = re.search(r"(skill/\S+) (\w+) \(pristine (-?\d+)\): (\d+) packages set different values", t)
    if plan.code == planner.ERR_FIELD and m:
        return "%s mods set %s %s to different values (disc %s). The player picks one; nothing is decided by load order." % (
            m.group(4), label_of(env, m.group(1)), m.group(2), m.group(3))
    m = re.search(r"(skill/\S+) (\w+) would be (-?\d+), outside (-?\d+)\.\.(-?\d+)", t)
    if plan.code == planner.ERR_DATA_VALUE and m:
        return "%s %s would end up %s, outside %s..%s: the operations together go past what the field can hold." % (
            label_of(env, m.group(1)), m.group(2), m.group(3), m.group(4), m.group(5))
    return None


def applicable_constraints(env, inp, key, field):
    out = []
    vals = {pr[1]: pr[2] for pr in inp.pristine if pr[0] == key}
    for cid, cfield, when, rule, _ in env.schema.constraints:
        if cfield != field:
            continue
        ok = True
        for cond in when.split(";"):
            w = cond.split()
            if len(w) != 3 or w[0] not in vals:
                ok = False
                break
            v = vals[w[0]]
            if w[1] == "has":
                ok = ok and (v & int(w[2], 0)) != 0
            else:
                ok = ok and v in [int(x, 0) for x in w[2].split(",")]
        if ok:
            out.append((cid, rule))
    return out


def preview_lines(env, inp, plan):
    c = getattr(plan, "_ctx", None)
    out = []
    if c is None or not c.computed:
        return out
    for d in c.dvals:
        key = c.dpatch(d.first).row
        label = "Skills.%s.%s" % (label_of(env, key), d.f[0])
        owner = c.inp.choices[d.choice][3] if d.choice >= 0 else None
        contrib = "; ".join(planner.describe(c, k) + ("  (not picked)" if owner and c.dpatch(k).op == planner.OP_SET and
                                                          c.src(c.dref[k][0]).id != owner else "") for k in range(d.first, d.last + 1))
        out.append("  %-26s %6d -> %-6d %s" % (label, d.pristine, d.final, contrib))
        notes = []
        for cid, rule in applicable_constraints(env, inp, key, d.f[0]):
            notes.append("%s for %s: %s (%s)" % ("allowed" if rule.startswith("range") else rule.split()[0], label_of(env, key),
                                                 rule.replace("range ", ""), CONSTRAINT_WORDS.get(cid, cid)))
        if owner:
            notes.append("your recorded pick: %s (conflict %s...)" % (owner, c.inp.choices[d.choice][2][:16]))
        if d.final != d.pristine:
            notes.append("Undo: set it back to %d, or delete the line." % d.pristine)
        else:
            notes.append("(unchanged: the operations cancel out)")
        for n in notes:
            out.append(" " * 29 + n)
    return out


def load_mods(env, folders):
    return [lower.lower_mod(f, env.schema, env.names, env.cat, env.target, env.profile) for f in folders]


def run_check(env, folders, choices, out, explain=False, pick=None, choices_path=None, write_input=None, canonical=False, cmd="check"):
    mods = load_mods(env, folders)
    diags = [(low.id, d) for low in mods for d in low.diags]
    errors = [d for _, d in diags if d.severity == "error"]
    header = "orpheus-mods %s: %s (%s profile, %s; data schema %s, decomp %s)" % (
        cmd, ", ".join("%s %s" % (m.id, m.version) for m in mods), env.profile, env.target, env.schema.sha256[:16], env.schema.pin[:12])
    out.append(header)
    if env.disc_error:
        diags.append(("-", lower.Diag("DISC_BAD", "(disc)", 0, env.disc_error, ["Give the path of your own Persona 3 FES (USA) .iso."])))
        errors.append(diags[-1][1])
    plan = inp = None
    if not errors:
        text = build_input(env, mods, choices)
        if write_input:
            with open(write_input, "w", encoding="utf-8", newline="\n") as fh:
                fh.write(text)
        inp, _ = planner.parse_input(text)
        plan = planner.resolve(inp, env.schema)
        if env.game_planner:
            d = game_planner_check(env, text, inp, plan, write_input)
            if d is not None:
                diags.append(("-", d))
                errors.append(d)
        if pick:
            plan = record_pick(env, inp, plan, pick, choices_path, out, mods, choices)
        any_patch = any(m.patches for m in mods)
        if plan.code != planner.OK:
            nopristine = plan.code == planner.ERR_INPUT and plan.refusal.startswith("no pristine value")
            if nopristine and not env.has_pristine:
                diags.append((mods[0].id if mods else "-", lower.Diag(
                    "DISC_MISSING", "(disc)", 0, "no disc given: the patches are checked, but the before -> after preview and the game's "
                    "rules that depend on a skill's kind need your disc's values",
                    ["Run again with --disc PATH/TO/your-Persona-3-FES.iso (read only; nothing is copied)."])))
            else:
                owner, d = map_refusal(env, mods, plan)
                diags.append((owner, d))
                errors.append(d)
        elif any_patch and not env.has_pristine:
            pass
    diags.sort(key=lambda od: (next((i for i, m in enumerate(mods) if m.id == od[0]), 99), od[1].file, od[1].line))
    width = max([len(m.id) for m in mods] + [1])
    if diags:
        out.append("")
        for mod_id, d in diags:
            out.extend(fmt_diag(mod_id, d, width))
    if plan is not None and plan.code == planner.OK:
        pv = preview_lines(env, inp, plan)
        if pv:
            out.append("")
            out.append("Preview (%s; nothing ran):" % ("pristine values from your disc" if env.disc else "pristine TEST values from %s" %
                                                       "--pristine" if env.pristine_file is not None else "pristine values"))
            out.extend(pv)
    if plan is not None and plan.code == planner.ERR_FIELD and plan.conflict_digest:
        out.append("")
        out.extend(choice_prompt(env, inp, plan, folders))
    if explain and inp is not None:
        out.append("")
        out.append("The game's plan --explain (src/platform/mod/modplan.c; the same text `p3pc --orpheus-mods plan --explain` prints):")
        out.append(planner.explain(inp, plan, env.schema).rstrip("\n"))
    if canonical and plan is not None:
        out.append(plan.canonical.rstrip("\n"))
    unavailable = [d for _, d in diags if d.severity == "unavailable"]
    out.append("")
    if errors:
        out.append("Result: REFUSED (%d error%s%s). Nothing was started; the game would start with every mod off." % (
            len(errors), "s" if len(errors) != 1 else "", ", %d unavailable" % len(unavailable) if unavailable else ""))
        return 1
    hashes = " (plan %s, content %s)" % (plan.plan_sha256[:16], plan.content_sha256[:16]) if plan is not None and plan.code == planner.OK else ""
    if unavailable:
        out.append("Result: CHECKED, NOT PLAYABLE YET: valid%s, but %d thing%s %s not available in this Orpheus (%s profile, %s). "
                   "Nothing was started." % (hashes, len(unavailable), "s" if len(unavailable) != 1 else "", "are" if len(unavailable) != 1 else "is",
                                             env.profile, env.target))
        return 3
    out.append("Result: OK%s. Nothing was started." % hashes)
    return 0


def game_planner_check(env, text, inp, plan, write_input):
    """the same plan input through the game's own planner (modplan.c): `--game-planner "p3pc --orpheus-mods plan --explain --canonical
    --input {}"` or `"modplan_test --explain {}"`; the tool's answer must be byte-identical, else it is not trusted"""
    import shlex
    import subprocess
    import tempfile
    path = write_input
    if not path:
        fd, path = tempfile.mkstemp(prefix="orpheus-mods-", suffix=".plan")  # left in the temp folder: nothing is deleted
        with os.fdopen(fd, "w", encoding="utf-8", newline="\n") as fh:
            fh.write(text)
    # {python}: a Python interpreter (this one; a frozen tool has none of its own: the first python on PATH)
    py = sys.executable if not getattr(sys, "frozen", False) else (shutil.which("python3") or shutil.which("python") or "python")
    args = [a.replace("{}", path).replace("{python}", py) for a in shlex.split(env.game_planner, posix=os.name != "nt")]
    try:
        r = subprocess.run(args, capture_output=True, env=dict(os.environ, MODPLAN_CANONICAL="1"), timeout=120)
    except (OSError, subprocess.SubprocessError) as e:
        return lower.Diag("GAME_PLANNER_DIFFERS", "(plan)", 0, "the game's planner could not run (%s)" % e)
    got = r.stdout.replace(b"\r\n", b"\n").decode("latin-1")
    want = planner.explain(inp, plan, env.schema) + plan.canonical
    if got != want or r.returncode != (0 if plan.code == planner.OK else 1):
        first = next((i for i, (x, y) in enumerate(zip(got.split("\n"), want.split("\n"))) if x != y), min(len(got), len(want)))
        return lower.Diag("GAME_PLANNER_DIFFERS", "(plan)", 0, "the game's planner answers differently (exit %d; first differing line %d): this "
                          "tool's answer is not trusted; report it with `orpheus-mods doctor`" % (r.returncode, first + 1),
                          ["The game decides: run the game's own `p3pc --orpheus-mods plan --explain` for the plan it will use."])
    return None


def choice_prompt(env, inp, plan, folders):
    c = planner.explain_data(inp, plan, env.schema)
    key, field = plan.conflict_row, plan.conflict_field
    setters, pristine, others = [], None, []
    for pr in inp.pristine:
        if pr[0] == key and pr[1] == field:
            pristine = pr[2]
    for k in range(len(c.dref)):
        p = c.dpatch(k)
        if p.row != key or p.field != field:
            continue
        sid = c.src(c.dref[k][0]).id
        if p.op == planner.OP_SET:
            setters.append((sid, p.value, p.at))
        else:
            others.append(planner.describe(c, k))
    lines = ["Pick one value for Skills.%s.%s (disc %s). These mods set it:" % (label_of(env, key), field, pristine)]
    stale = [ch for ch in inp.choices if ch[0] == key and ch[1] == field and ch[2] != plan.conflict_digest]
    if stale:
        lines[0:0] = ["Your earlier pick (%s) was for a different set of mods, versions or values (conflict %s...); the set changed, so it "
                      "no longer counts: pick again." % (stale[0][3], stale[0][2][:16])]
    for i, (sid, v, at) in enumerate(setters):
        lines.append("  %s) %-24s sets %-6d %s" % ("abcdefghijklmnopqrstuvwxyz"[i % 26], sid, v, at))
    m = re.search(r"; (\S+) loads after the others by its own declaration", plan.refusal)
    if m:
        lines.append("  The launcher suggests %s's value (it loads after the others by its own `after`/`needs`): that orders mods, it "
                     "never picks for you." % m.group(1))
    if others:
        lines.append("  Whatever you pick, these still apply on top: %s" % "; ".join(others))
    lines.append("Record your pick (written to the choices file as `choice %s %s %s MOD`):" % (key, field, plan.conflict_digest[:16] + "..."))
    lines.append("  orpheus-mods plan %s --pick %s %s MOD" % (" ".join(os.path.basename(os.path.normpath(f)) for f in folders), key, field))
    lines.append("The pick is kept for exactly this set of mods, versions and values; if one of them changes, you are asked again.")
    return lines


def record_pick(env, inp, plan, pick, path, out, mods, choices):
    row, field, owner = pick
    if plan.code != planner.ERR_FIELD or plan.conflict_row != row or plan.conflict_field != field or not plan.conflict_digest:
        out.append("--pick %s %s %s: there is no open conflict on %s %s to pick for (the plan says: %s)" % (
            row, field, owner, row, field, "OK" if plan.code == planner.OK else planner.code_name(plan.code)))
        return plan
    c = planner.explain_data(inp, plan, env.schema)
    setters = set(c.src(c.dref[k][0]).id for k in range(len(c.dref)) if c.dpatch(k).row == row and c.dpatch(k).field == field and
                  c.dpatch(k).op == planner.OP_SET)
    if owner not in setters:
        out.append("--pick: %s sets no value for %s %s (the setters: %s)" % (owner, row, field, ", ".join(sorted(setters))))
        return plan
    line = "choice %s %s %s %s" % (row, field, plan.conflict_digest, owner)
    existing = ""
    if os.path.isfile(path):
        with open(path, "r", encoding="utf-8") as fh:
            existing = fh.read()
    if not existing:
        existing = ("# orpheus-mods choices: the player's D4 picks (\"which value wins\"), one per conflict set. A pick is kept for exactly the set\n"
                    "# of mods, versions and values it was made for (the digest); if one changes the plan asks again.\n"
                    "orpheus-mods-choices 1\n")
    with open(path, "w", encoding="utf-8", newline="\n") as fh:
        fh.write(existing + ("" if existing.endswith("\n") else "\n") + line + "\n")
    out.append("Recorded in %s: %s" % (os.path.basename(path), line))
    choices.append((row, field, plan.conflict_digest, owner))
    text = build_input(env, mods, choices)
    inp2, _ = planner.parse_input(text)
    inp.__dict__.update(inp2.__dict__)
    return planner.resolve(inp, env.schema)


# ---- new ----

TEMPLATES = {
    "number": {
        "mod.toml": 'id = "{id}"\nname = "{name}"\nversion = "1.0.0"\napi = 1\n',
        "data/skills.toml": (
            "# Change one number, then run:  orpheus-mods check --disc YOUR.iso\n"
            "# check shows Agi's Power on your disc (40) -> your value, and refuses a value the game can't use.\n"
            "# Agi is a formula skill: Power 0..32767 is allowed; a sensible range to try is 40..200.\n"
            "# Undo: set it back to 40 (or delete the Power line).\n"
            "\n[Agi]\nPower = 60\n"),
        "README.txt": (
            "{name}: the smallest mod. It changes one number: the Power of the skill Agi.\n\n"
            "1. Open data/skills.toml and change 60 (try 40..200; the disc says 40).\n"
            "2. Run  orpheus-mods check --disc YOUR.iso  (your own Persona 3 FES disc image; read only).\n"
            "   It prints  Skills.Agi.Power  40 -> 60  and whether this Orpheus can play the change yet.\n"
            "3. Share it with  orpheus-mods pack  (a zip of your own files only).\n\n"
            "Power is the input of the damage formula, not the damage itself. Saves: a changed skill is gameplay, so the game keeps\n"
            "this mod's saves in their own slots (managed) and never touches your ordinary memory card.\n"),
    },
    "names": {
        "mod.toml": 'id = "{id}"\nname = "{name}"\nversion = "1.0.0"\napi = 1\n',
        "text/skills.toml": (
            "# Skill names: at most 18 bytes each (plain ASCII). A name is only text: the skill keeps its key (skill/agi), so data\n"
            "# patches and other mods that name [Agi] still find it.\n"
            "\n[Agi]\nName = \"Fire I\"\n\n[Agilao]\nName = \"Fire II\"\n\n[Agidyne]\nName = \"Fire III\"\n\n[Maragi]\nName = \"Fire I (all)\"\n"),
        "README.txt": (
            "{name}: renames four skills. `orpheus-mods check` validates every name (length, characters) now; the game shows them\n"
            "once lane A4 (skill names through the publisher) is in your Orpheus.\n"),
    },
    "countdown": {
        "mod.toml": 'id = "{id}"\nname = "{name}"\nversion = "1.0.0"\napi = 1\n',
        "main.luau": (
            "--!strict\n"
            "-- A full-moon countdown in the corner. Redrawn when the day changes and after a load; never every frame.\n"
            "UI.Hud:Tracker(\"moon\", {{\n"
            "    label = \"Full moon\",\n"
            "    corner = \"TopRight\",\n"
            "    on = {{ Calendar.DayStarted, Game.Loaded }},   -- signal objects, not strings\n"
            "    value = function(): string\n"
            "        local days = Calendar.DaysToFullMoon\n"
            "        if days == 0 then return \"TONIGHT\" end\n"
            "        return days .. \" day\" .. (if days == 1 then \"\" else \"s\")\n"
            "    end,\n"
            "}})\n"),
        "README.txt": (
            "{name}: a full-moon countdown. Scripts need the script host (order 3: lanes B1, B2b, X23); until then\n"
            "`orpheus-mods check` lists what the script uses and when each part arrives.\n"),
    },
}


def cmd_new(a, out):
    name = a.name
    folder = os.path.join(a.dir or ".", name)
    if os.path.exists(folder):
        out.append("orpheus-mods new: %s already exists; pick another name (nothing was changed)" % name)
        return 1
    mid = a.id or re.sub(r"[^a-z0-9]+", "-", name.lower()).strip("-")
    if not lower.ID_RE.match(mid):
        out.append("orpheus-mods new: the id \"%s\" may only use a-z, 0-9 and . - _ (give one with --id)" % mid)
        return 2
    title = " ".join(w[:1].upper() + w[1:] for w in re.split(r"[-_.\s]+", name) if w)
    files = TEMPLATES[a.template]
    for rel_path in sorted(files):
        p = os.path.join(folder, *rel_path.split("/"))
        os.makedirs(os.path.dirname(p), exist_ok=True)
        with open(p, "w", encoding="utf-8", newline="\n") as fh:
            fh.write(files[rel_path].format(id=mid, name=title))
    out.append("Made %s/ (template %s, id %s):" % (name, a.template, mid))
    for rel_path in sorted(files):
        out.append("  %s" % rel_path)
    out.append("Next: orpheus-mods check %s --disc YOUR.iso" % name)
    return 0


# ---- pack ----

PACK_DIRS = {"data": (".toml",), "text": (".toml",), "scenes": (".luau",), "lib": (".luau",), "tests": (".luau",), "schema": (".luau",),
             "assets": (".png", ".ogg", ".wav")}
PACK_TOP = {"mod.toml", "README.txt", "README.md", "LICENSE", "LICENSE.txt", "CHANGELOG.md", "data.luau", "main.luau"}
PACK_FILE_MAX = 4 << 20
PACK_TOTAL_MAX = 32 << 20
PACK_COUNT_MAX = 512
ZIP_DATE = (1980, 1, 1, 0, 0, 0)


def pack_files(folder, problems):
    files = []
    for f in sorted(os.listdir(folder)):
        p = os.path.join(folder, f)
        if os.path.islink(p):
            problems.append("%s is a link: links are never packed" % f)
            continue
        if os.path.isfile(p):
            if f in PACK_TOP:
                files.append(f)
            elif f.lower().endswith((".cmd", ".bat", ".sh", ".ps1", ".exe", ".dll", ".so", ".dylib")):
                problems.append("%s: launch scripts and programs are never packed (players make their own; never run one that came with a "
                                "download)" % f)
        elif os.path.isdir(p):
            if f == "files":
                problems.append("files/: whole game files (the legacy layer) aren't packed by orpheus-mods (no retail files in a pack); share "
                                "data/*.toml patches instead")
            elif f in PACK_DIRS:
                for root, dirs, fs in os.walk(p):
                    dirs.sort()
                    for x in sorted(fs):
                        rp = os.path.relpath(os.path.join(root, x), folder).replace(os.sep, "/")
                        if os.path.islink(os.path.join(root, x)):
                            problems.append("%s is a link: links are never packed" % rp)
                        elif x.lower().endswith(PACK_DIRS[f]):
                            files.append(rp)
                        elif x.lower().endswith((".tbl", ".bin", ".bmd", ".bf", ".pak", ".cvm", ".iso", ".elf", ".ps2", ".psu", ".max")):
                            problems.append("%s: game data and saves are never packed" % rp)
    lower_seen = {}
    for rp in files:
        k = rp.lower()
        if k in lower_seen:
            problems.append("%s and %s differ only in case" % (lower_seen[k], rp))
        lower_seen[k] = rp
    return files


def cmd_pack(a, env, out):
    folder = a.mod or "."
    lines = []
    rc = run_check(env, [folder], [], lines, cmd="pack")
    if rc == 1:
        out.extend(lines)
        out.append("pack: refused (fix the errors above first)")
        return 1
    low = lower.lower_mod(folder, env.schema, env.names, env.cat, env.target, env.profile)
    problems = []
    files = pack_files(folder, problems)
    total = 0
    blobs = []
    for rp in files:
        with open(os.path.join(folder, *rp.split("/")), "rb") as fh:
            b = fh.read()
        if len(b) > PACK_FILE_MAX:
            problems.append("%s is %d bytes (at most %d per file)" % (rp, len(b), PACK_FILE_MAX))
        total += len(b)
        blobs.append((rp, b))
    if total > PACK_TOTAL_MAX or len(files) > PACK_COUNT_MAX:
        problems.append("the mod is too large (%d files, %d bytes; at most %d files, %d bytes)" % (len(files), total, PACK_COUNT_MAX, PACK_TOTAL_MAX))
    refused = [p for p in problems if not p.startswith("files/")] if False else problems
    if refused:
        for p in refused:
            out.append("pack: %s" % p)
        out.append("pack: refused (%d problem%s; nothing was written)" % (len(refused), "s" if len(refused) != 1 else ""))
        return 1
    manifest = ["orpheus-pack 1", "id %s" % low.id, "version %s" % low.version, "api 1", "schema %s" % env.schema.sha256]
    for rp, b in blobs:
        manifest.append("file %s %d %s" % (hashlib.sha256(b).hexdigest(), len(b), rp))
    mtext = ("\n".join(manifest) + "\n").encode("utf-8")
    digest = hashlib.sha256(mtext).hexdigest()
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, "w") as z:
        def add(name, data):
            zi = zipfile.ZipInfo(low.id + "/" + name, date_time=ZIP_DATE)
            zi.compress_type = zipfile.ZIP_DEFLATED
            zi.external_attr = 0o644 << 16
            zi.create_system = 3
            z.writestr(zi, data, compresslevel=9)
        add("orpheus-pack.txt", mtext)
        for rp, b in blobs:
            add(rp, b)
    data = buf.getvalue()
    outdir = a.out or "."
    os.makedirs(outdir, exist_ok=True)
    zpath = os.path.join(outdir, "%s-%s.zip" % (low.id, low.version))
    if os.path.exists(zpath) and not a.force:
        out.append("pack: %s exists (use --force to replace it; nothing was written)" % os.path.basename(zpath))
        return 1
    with open(zpath, "wb") as fh:
        fh.write(data)
    zsha = hashlib.sha256(data).hexdigest()
    with open(zpath + ".sha256", "w", encoding="utf-8", newline="\n") as fh:
        fh.write("%s  %s\n" % (zsha, os.path.basename(zpath)))
    out.append("Packed %s (%d files, %d bytes):" % (os.path.basename(zpath), len(blobs), len(data)))
    for rp, b in blobs:
        out.append("  %s" % rp)
    out.append("zip sha256      %s" % zsha)
    out.append("package digest  %s  (sha256 of orpheus-pack.txt: the files and their hashes)" % digest)
    if rc == 3:
        out.append("Note: the pack is valid, but uses things this Orpheus doesn't offer yet (`orpheus-mods check` lists them): players "
                   "can check and preview it, the game refuses it until then.")
    return 0


# ---- doctor ----

def cmd_doctor(a, env, out):
    def show(p):
        if a.show_paths:
            return p
        return "<...>/" + os.path.basename(os.path.normpath(p))  # only the last name: --show-paths for the whole path
    out.append("orpheus-mods doctor (support report: no saves, no game text, paths hidden unless --show-paths)")
    out.append("  tool           %s" % TOOL_VERSION)
    py = sys.version_info
    out.append("  python         %d.%d.%d %s" % (py[0], py[1], py[2], "ok" if py >= (3, 11) else "TOO OLD: orpheus-mods needs 3.11+ (tomllib)"))
    out.append("  system         %s, target %s, profile %s" % (platform.system(), env.target, env.profile))
    out.append("  data schema    %s (decomp pin %s, %s)" % (env.schema.sha256, env.schema.pin[:12], datafiles.describe("schema.txt")))
    avail = [m for m in env.cat.rows if env.cat.available(m, env.target, env.profile)]
    out.append("  catalogue      %d members, %d available for %s/%s (%s)" % (len(env.cat.rows), len(avail), env.profile, env.target,
                                                                               datafiles.describe("capabilities.tsv")))
    data_avail = [m for m in env.cat.rows if env.cat.rows[m]["kind"] == "data" and env.cat.available(m, env.target, env.profile)]
    out.append("  data members   %s" % (", ".join(data_avail) if data_avail else "none available yet (planning and preview only; the publisher is lane A3)"))
    dpath = a.disc or os.environ.get("ORPHEUS_MODS_DISC")
    if not dpath:
        out.append("  disc           not given (--disc PATH or ORPHEUS_MODS_DISC): check works, the preview needs it")
    elif env.disc_error:
        out.append("  disc           %s: PROBLEM: %s" % (show(os.path.abspath(dpath)), env.disc_error))
    else:
        out.append("  disc           %s: Persona 3 FES (USA), executable sha256 %s..." % (show(os.path.abspath(dpath)), env.elf_sha256[:16]))
    rc = 0
    for folder in a.mods or ["."]:
        out.append("")
        out.append("Mod folder %s:" % show(os.path.abspath(folder)))
        problems = doctor_folder(folder)
        for p in problems:
            out.append("  - " + p)
        if not problems:
            out.append("  no common mistakes found")
        lines = []
        r = run_check(env, [folder], [], lines)
        out.append("  check: " + lines[-1].replace("Result: ", ""))
        rc = max(rc, 1 if r == 1 else 0)
    return rc


def doctor_folder(folder):
    p = []
    if not os.path.isdir(folder):
        return ["it is not a folder"]
    if not os.path.isfile(os.path.join(folder, "mod.toml")):
        subs = [s for s in os.listdir(folder) if os.path.isfile(os.path.join(folder, s, "mod.toml"))]
        if subs:
            p.append("mod.toml is in %s/: the zip was unpacked into an extra folder; use that folder" % subs[0])
        else:
            p.append("no mod.toml (every mod folder has one)")
    else:
        with open(os.path.join(folder, "mod.toml"), "rb") as fh:
            raw = fh.read()
        if raw.startswith(b"\xef\xbb\xbf"):
            p.append("mod.toml starts with a byte-order mark (fine, but some tools dislike it: save as UTF-8 without BOM)")
        if raw.startswith(b"\xff\xfe") or raw.startswith(b"\xfe\xff"):
            p.append("mod.toml is saved as UTF-16: save it as UTF-8")
    for root, dirs, files in os.walk(folder):
        dirs[:] = sorted(d for d in dirs if d not in (".git",))
        for f in sorted(files):
            rp = os.path.relpath(os.path.join(root, f), folder).replace(os.sep, "/")
            low = f.lower()
            if low.endswith((".toml.txt", ".luau.txt")):
                p.append("%s: the editor added .txt; rename it to %s" % (rp, f[:-4]))
            if low in ("play.cmd", "play.sh", "play.bat"):
                p.append("%s: a launch script inside the mod: never run one that came with a download (orpheus-mods makes its own)" % rp)
            if low.endswith(".lua"):
                p.append("%s: Orpheus scripts are .luau" % rp)
    for d in sorted(os.listdir(folder)):
        if os.path.isdir(os.path.join(folder, d)) and d != d.lower() and d.lower() in ("data", "text", "scenes", "lib", "tests", "assets"):
            p.append("%s/: folder names are lower case (%s/); some systems care" % (d, d.lower()))
    return p


def main(argv=None):
    # piped output is UTF-8 on every system (a frozen tool ignores PYTHONIOENCODING; Windows would pick the ANSI code page): a terminal keeps its own
    for stream in (sys.stdout, sys.stderr):
        if hasattr(stream, "reconfigure") and not stream.isatty():
            stream.reconfigure(encoding="utf-8", errors="replace")
    ap = argparse.ArgumentParser(prog="orpheus-mods", description="make, check, preview, explain and pack Orpheus mods")
    # docs and bundle are the build's (CI, release), not a player's: left out of --help (the beginner test: a beginner tried `orpheus-mods docs` 4 times)
    sub = ap.add_subparsers(dest="cmd", metavar="{new,check,plan,pack,doctor,extract,edit,skills,texture-pack,play}")

    def common(p, disc=True):
        p.add_argument("--profile", choices=caps.PROFILES[:3], default="player", help="the Orpheus profile to check against (default player)")
        p.add_argument("--target", choices=caps.TARGETS, help="the platform to check against (default: this machine)")
        if disc:
            p.add_argument("--disc", help="your Persona 3 FES (USA) .iso (read only), or ORPHEUS_MODS_DISC")
            p.add_argument("--pristine", help=argparse.SUPPRESS)  # test values shaped like the media's (the corpus convention)
    p = sub.add_parser("new", help="make a mod folder from a template")
    p.add_argument("name")
    p.add_argument("--template", choices=sorted(TEMPLATES), default="number")
    p.add_argument("--id")
    p.add_argument("--dir")
    p = sub.add_parser("check", help="check mods and preview their changes")
    p.add_argument("mods", nargs="*")
    p.add_argument("--choices", help="the choices file (D4 picks) to plan with")
    p.add_argument("--write-input", help="write the lowered plan input here")
    p.add_argument("--game-planner", help="cross-check with the game's planner: a command with {} for the input file")
    common(p)
    p = sub.add_parser("plan", help="plan mods together: what combines, who wins, the pick prompt")
    p.add_argument("mods", nargs="*")
    p.add_argument("--explain", action="store_true")
    p.add_argument("--canonical", action="store_true")
    p.add_argument("--choices", default="orpheus-mods.choices")
    p.add_argument("--pick", nargs=3, metavar=("ROW", "FIELD", "MOD"))
    p.add_argument("--input", help="plan a plan-input file as the game's CLI does (p3pc --orpheus-mods plan --input)")
    p.add_argument("--write-input", help="write the lowered plan input here")
    p.add_argument("--game-planner", help="cross-check with the game's planner: a command with {} for the input file")
    common(p)
    p = sub.add_parser("pack", help="zip a mod (its own files only) with its digest")
    p.add_argument("mod", nargs="?")
    p.add_argument("--out")
    p.add_argument("--force", action="store_true")
    common(p)
    p = sub.add_parser("doctor", help="environment and common mistakes (a support report)")
    p.add_argument("mods", nargs="*")
    p.add_argument("--show-paths", action="store_true")
    common(p)
    p = sub.add_parser("docs", description="generate the mod docs (docs/mods) from the schema and the catalogue")
    p.add_argument("--out", required=True)
    p.add_argument("--check", action="store_true", help="compare instead of writing (CI)")
    p = sub.add_parser("bundle", description="make the single-file tool orpheus-mods.pyz (for the release)")
    p.add_argument("out")
    p = sub.add_parser("extract", help="copy game files from your own disc into a mod folder, at their disc paths (whole-file mods)")
    p.add_argument("paths", nargs="+", metavar="GAME/PATH")
    p.add_argument("--disc", help="your Persona 3 FES (USA) .iso (read only), or ORPHEUS_MODS_DISC")
    p.add_argument("--out", default="mod", help="the mod folder (default: mod)")
    p.add_argument("--force", action="store_true", help="replace a file that is already there")
    p.add_argument("--list", action="store_true", help="list the disc's files whose path contains each GAME/PATH instead")
    p = sub.add_parser("edit", help="change a number or a text inside a game file of your mod folder, showing before -> after")
    p.add_argument("file")
    p.add_argument("--at", required=True, help="the byte offset in the file (decimal, or hex as 0x532)")
    g = p.add_mutually_exclusive_group(required=True)
    for k in ("u8", "s8", "u16", "s16", "u32", "s32"):
        g.add_argument("--" + k, metavar="VALUE", help="write a %s (little endian)" % k)
    g.add_argument("--text", help="write a text (ASCII), padded with zero bytes to --size")
    p.add_argument("--size", type=int, help="with --text: the bytes the game keeps for it (a skill name: 19)")
    p = sub.add_parser("skills", help="list skills: id, name, Power and their places in BTL/BATTLE/SKILL.TBL and MSG.TBL (from your disc)")
    p.add_argument("names", nargs="*")
    p.add_argument("--disc", help="your Persona 3 FES (USA) .iso (read only), or ORPHEUS_MODS_DISC")
    p = sub.add_parser("texture-pack", help="copy textures of a `p3pc --texture-dump` folder into a texture pack folder, named as the game matches them")
    p.add_argument("dump")
    p.add_argument("keys", nargs="+", metavar="KEY", help="the P4TEX-V1 key (the PNG's file name without .png; the first 8+ letters are enough)")
    p.add_argument("--out", required=True, help="the texture pack folder (made when missing)")
    p.add_argument("--force", action="store_true")
    p = sub.add_parser("play", help="start the game with a mod folder through the mods gate (dev profile, saves of their own), then show what it read")
    p.add_argument("folder")
    p.add_argument("--game", help="the p3pc program (default: ORPHEUS_GAME, next to this tool, or on PATH)")
    p.add_argument("--seconds", type=int, help="stop the game after N seconds (tests; it is asked to quit first)")
    p.add_argument("--anyway", action="store_true", help="start even when check says no file of the folder replaces a game file")
    p.add_argument("--dir", help="where play keeps the run's saves, receipt and log (default: a folder per mod under your user folder)")
    p.add_argument("--disc", help="data mods: your Persona 3 FES (USA) .iso for the lowering (or ORPHEUS_MODS_DISC); the game reads its own disc")
    a = ap.parse_args(argv)
    out = []
    if a.cmd is None:
        ap.print_help()
        return 2
    if a.cmd == "new":
        rc = cmd_new(a, out)
    elif a.cmd == "docs":
        import docsgen
        rc = docsgen.run(a.out, a.check, out)
    elif a.cmd == "bundle":
        rc = bundle(a.out, out)
    elif a.cmd == "extract":
        rc = cmd_extract(a, out)
    elif a.cmd == "edit":
        rc = cmd_edit(a, out)
    elif a.cmd == "skills":
        rc = cmd_skills(a, out)
    elif a.cmd == "texture-pack":
        rc = cmd_texture_pack(a, out)
    elif a.cmd == "play":
        import play
        rc = play.run(a, out)
    elif a.cmd in ("check", "plan") and a.mods and all(filemods.is_file_mod(f) for f in a.mods):
        rc = cmd_check_files(a, out)
    elif a.cmd == "plan" and a.input:
        with open(a.input, "rb") as fh:
            rc, text, err = planner.plan_text(fh.read().decode("latin-1"))
        if err:
            sys.stdout.write(err)
            return 2
        if not a.explain and not a.canonical:
            inp, _ = planner.parse_input(open(a.input, "rb").read().decode("latin-1"))
            plan = planner.resolve(inp)
            out.append("OK mode %s, %d sources, plan %s content %s" % (planner.mode_name(plan.mode), plan.n, plan.plan_sha256, plan.content_sha256)
                       if plan.code == planner.OK else "REFUSED %s: %s" % (planner.code_name(plan.code), plan.refusal))
        else:
            sys.stdout.write(text if a.canonical else text.split("orpheus-launch-plan ", 1)[0])
    else:
        env = Env(a)
        if a.cmd == "check":
            rc = run_check(env, a.mods or ["."], read_choices(a.choices), out, write_input=a.write_input)
        elif a.cmd == "plan":
            rc = run_check(env, a.mods or ["."], read_choices(a.choices), out, explain=a.explain, pick=a.pick, choices_path=a.choices,
                           write_input=a.write_input, canonical=a.canonical, cmd="plan")
        elif a.cmd == "pack":
            rc = cmd_pack(a, env, out)
        else:
            rc = cmd_doctor(a, env, out)
    if out:
        sys.stdout.write("\n".join(out) + "\n")
    return rc


def cmd_check_files(a, out):
    """check / plan --explain of whole-file folders (no mod.toml): which files replace a game file, the game's own reasons for the rest"""
    dpath = getattr(a, "disc", None) or os.environ.get("ORPHEUS_MODS_DISC")
    keys, why = (None, "no disc image given (--disc YOUR.iso or ORPHEUS_MODS_DISC)") if not dpath else filemods.disc_keys(dpath)
    if dpath and keys is None:
        why = "the disc image cannot be used: %s" % why
    rc = 0
    for i, folder in enumerate(a.mods):
        if i:
            out.append("")
        if not os.path.isdir(folder):
            out.append("orpheus-mods check: %s is not a folder" % folder)
            rc = max(rc, 1)
            continue
        rc = max(rc, filemods.report(folder, keys, why, out))
    out.append("")
    out.append("The game says the same: p3pc --orpheus-mods %s --mods FOLDER%s. Nothing was started." % (
        "plan --explain" if a.cmd == "plan" else "check", " (with the disc it plays)" if keys is not None else ""))
    return rc


def cmd_extract(a, out):
    dpath = a.disc or os.environ.get("ORPHEUS_MODS_DISC")
    if not dpath:
        out.append("orpheus-mods extract: give your own disc image: --disc PATH/TO/Persona3FES.iso (read only; nothing else is copied)")
        return 2
    try:
        d = discmod.Disc(dpath)
        d.check()
        keys = discmod.keys(d)
    except discmod.DiscError as e:
        out.append("orpheus-mods extract: the disc image cannot be used: %s" % e)
        return 1
    rc = 0
    for want in a.paths:
        key = want.replace("\\", "/").strip("/").upper()
        if a.list:
            hits = sorted(k for k in keys if key in k)
            out.append("%d files of the disc have \"%s\" in their path%s" % (len(hits), want, ":" if hits else ""))
            out.extend("  %s (%d bytes)" % (k, keys[k]) for k in hits[:200])
            if len(hits) > 200:
                out.append("  ... and %d more" % (len(hits) - 200))
            continue
        if key not in keys:
            near = sorted(k for k in keys if k.endswith("/" + key.rsplit("/", 1)[-1]))
            out.append("%s is not a file of the disc%s" % (want, "; did you mean: " + ", ".join(near[:5]) if near else
                                                          " (orpheus-mods extract --list %s --disc ... lists matching paths)" % key.rsplit("/", 1)[-1]))
            rc = 1
            continue
        target = os.path.join(a.out, *key.split("/"))
        if os.path.exists(target) and not a.force:
            out.append("%s is already there (your edits stay; --force replaces it with the disc's file)" % target.replace(os.sep, "/"))
            rc = max(rc, 1)
            continue
        os.makedirs(os.path.dirname(target), exist_ok=True)
        data = discmod.read_key(d, key)
        with open(target + ".tmp", "wb") as fh:
            fh.write(data)
        os.replace(target + ".tmp", target)
        out.append("wrote %s (%d bytes, from your disc: do not share it; share only what you change)" % (target.replace(os.sep, "/"), len(data)))
    d.close()
    return rc


def cmd_skills(a, out):
    dpath = a.disc or os.environ.get("ORPHEUS_MODS_DISC")
    if not dpath:
        out.append("orpheus-mods skills: give your own disc image: --disc PATH/TO/Persona3FES.iso (or ORPHEUS_MODS_DISC)")
        return 2
    try:
        d = discmod.Disc(dpath)
        d.check()
        names = discmod.skill_names(d)
        sk = d.btl().read("BATTLE/SKILL.TBL")
        msg = d.btl().read("BATTLE/MSG.TBL")
        d.close()
    except discmod.DiscError as e:
        out.append("orpheus-mods skills: the disc image cannot be used: %s" % e)
        return 1
    sch = planner.default_schema()
    prod = sch.products["skills.journey"]
    stride, count = int(prod["stride"]), int(prod["count"])
    power_at = next(f[7] for f in sch.fields if f[0] == "Power" and f[2] == "skills.journey")
    rows_at = discmod.banks(sk)[int(prod["bank"])][0]
    names_at = discmod.banks(msg)[1][0]
    want = [n.lower() for n in a.names]
    out.append("%-4s %-19s %6s  %-27s %s" % ("id", "name", "Power", "Power: BTL/BATTLE/SKILL.TBL", "name: BTL/BATTLE/MSG.TBL (19 bytes)"))
    shown = 0
    for i in range(count):
        n = names.get(i, "")
        if want and n.lower() not in want:
            continue
        at = rows_at + i * stride + power_at
        out.append("%-4d %-19s %6d  --s16 at 0x%-16x --text at 0x%x" % (i, n or "-", struct.unpack_from("<h", sk, at)[0], at, names_at + 19 * i))
        shown += 1
    if want and not shown:
        out.append("no skill is named %s (names are as the game spells them, e.g. Agi, Bufu, Zio)" % ", ".join(a.names))
        return 1
    return 0


def cmd_texture_pack(a, out):
    """a one-texture PCSX2-layout pack from the dump: <PCSX2 name>.png (the game's pack reader matches that name; docs/p3/TEXTURE-REPLACE.md)"""
    folder = os.path.join(a.dump, "textures", "p4tex-v1")
    names_file = os.path.join(folder, "pcsx2-names.txt")
    if not os.path.isfile(names_file):
        out.append("orpheus-mods texture-pack: %s has no textures/p4tex-v1/pcsx2-names.txt: make the dump with `p3pc --texture-dump %s` "
                   "(this Orpheus or later)" % (a.dump, a.dump))
        return 1
    pairs = {}
    for line in open(names_file, encoding="ascii", errors="replace"):
        parts = line.split()
        if len(parts) == 2:
            pairs.setdefault(parts[0].lower(), []).append(parts[1])
    os.makedirs(a.out, exist_ok=True)
    rc = 0
    for want in a.keys:
        w = want.lower()
        if w.endswith(".png"):
            w = w[:-4]
        hits = sorted(k for k in pairs if k.startswith(w))
        if len(w) < 8 or len(hits) != 1:
            out.append("%s: %s" % (want, "give at least 8 letters of the key" if len(w) < 8 else
                                   "no dumped texture has this key (or it has no PCSX2 name)" if not hits else
                                   "%d keys start like this; give more letters" % len(hits)))
            rc = 1
            continue
        key = hits[0]
        src = os.path.join(folder, key + ".png")
        if not os.path.isfile(src):
            out.append("%s: the dump has no %s.png" % (want, key))
            rc = 1
            continue
        for name in sorted(set(pairs[key])):
            dst = os.path.join(a.out, name + ".png")
            if os.path.exists(dst) and not a.force:
                out.append("%s is already there (your edits stay; --force replaces it)" % dst.replace(os.sep, "/"))
                rc = max(rc, 1)
                continue
            with open(src, "rb") as fh:
                data = fh.read()
            with open(dst, "wb") as fh:
                fh.write(data)
            out.append("wrote %s (texture %s...): recolour this copy, then play with --textures %s" % (dst.replace(os.sep, "/"), key[:16], a.out))
    return rc


def cmd_edit(a, out):
    try:
        at = filemods.parse_int(a.at)
        kind = next(k for k in ("u8", "s8", "u16", "s16", "u32", "s32", "text") if getattr(a, k) is not None)
        value = a.text if kind == "text" else filemods.parse_int(getattr(a, kind))
        before, after = filemods.edit_bytes(a.file, at, kind, value, a.size)
    except FileNotFoundError:
        out.append("orpheus-mods edit: %s does not exist (orpheus-mods extract copies a game file from your disc first)" % a.file)
        return 1
    except ValueError as e:
        out.append("orpheus-mods edit: %s (nothing was changed)" % e)
        return 1
    out.append("%s at 0x%x: %s -> %s" % (a.file.replace(os.sep, "/"), at, before, after))
    return 0


def bundle(path, out):
    files = ["__main__.py", "cli.py", "planner.py", "lower.py", "caps.py", "disc.py", "tomlscan.py", "datafiles.py", "docsgen.py", "filemods.py", "play.py"]
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, "w") as z:
        for f in files:
            zi = zipfile.ZipInfo(f, date_time=ZIP_DATE)
            zi.compress_type = zipfile.ZIP_DEFLATED
            with open(os.path.join(HERE, f), "rb") as fh:
                z.writestr(zi, fh.read())
        for name in ("schema.txt", "capabilities.tsv", "fields.tsv", "constraints.tsv"):
            zi = zipfile.ZipInfo("data/" + name, date_time=ZIP_DATE)
            zi.compress_type = zipfile.ZIP_DEFLATED
            z.writestr(zi, datafiles.read(name))
    with open(path, "wb") as fh:
        fh.write(b"#!/usr/bin/env python3\n" + buf.getvalue())
    out.append("wrote %s (%d bytes, sha256 %s): run it with  python %s check MOD" % (
        os.path.basename(path), len(buf.getvalue()) + 23, hashlib.sha256(open(path, "rb").read()).hexdigest(), os.path.basename(path)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
