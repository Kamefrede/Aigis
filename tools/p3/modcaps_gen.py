#!/usr/bin/env python3
"""modcaps_gen.py: config/modapi/capabilities.tsv -> src/platform/mod/modcaps_table.inc (docs/p3/MODPROOF.md "Capability manifests").

    python tools/p3/modcaps_gen.py            write the table
    python tools/p3/modcaps_gen.py --check    exit 1 when the committed table is not what the TSV gives (the host test runs this)

Refuses (exit 2): a duplicate member, a member/owner that is not a canonical key, an unknown kind/tier/target/profile, a stable
member (nothing is promoted at 0b), an available member without a target or profile, rows out of the canonical order are fine
(the table is sorted by member, bytewise, which is the order mc_check reports refusals in)."""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
TSV = ROOT / "config" / "modapi" / "capabilities.tsv"
OUT = ROOT / "src" / "platform" / "mod" / "modcaps_table.inc"
KEY = re.compile(r"^[a-z0-9._:\-/@+]{1,63}$")
KINDS = ("decision", "event", "diagnostic", "provider", "format", "contract", "service", "data", "participant")
TIERS = ("private", "preview", "stable")
TARGETS = {"lx": 1, "l64": 2, "w32": 4, "w64": 8, "android": 16}
PROFILES = {"player": 1, "dev": 2, "proof": 4, "stub": 8}


def bits(spec, table, what, member):
    if spec == "*":
        return sum(table.values())
    if spec == "-":
        return 0
    v = 0
    for p in spec.split(","):
        if p not in table:
            raise SystemExit("modcaps_gen: %s: unknown %s %r" % (member, what, p))
        if v & table[p]:
            raise SystemExit("modcaps_gen: %s: %s %r named twice" % (member, what, p))     # (`player,player` is not `dev`)
        v |= table[p]
    return v


def cstr(s):
    return '"' + s.replace("\\", "\\\\").replace('"', '\\"') + '"'


def rows(path=TSV):
    out, seen = [], set()
    for n, line in enumerate(Path(path).read_text(encoding="utf-8").splitlines(), 1):
        if not line.strip() or line.startswith("#") or line.startswith("member\t"):
            continue
        p = line.split("\t")
        if len(p) != 8:
            raise SystemExit("modcaps_gen: line %d: %d columns, want 8" % (n, len(p)))
        m, kind, tier, rev, tg, pr, owner, note = p
        if not KEY.fullmatch(m) or not KEY.fullmatch(owner):
            raise SystemExit("modcaps_gen: line %d: member/owner not a canonical key: %r %r" % (n, m, owner))
        if m in seen:
            raise SystemExit("modcaps_gen: line %d: duplicate member %s" % (n, m))
        seen.add(m)
        if kind not in KINDS or tier not in TIERS:
            raise SystemExit("modcaps_gen: line %d: kind %r / tier %r" % (n, kind, tier))
        if tier == "stable":
            raise SystemExit("modcaps_gen: line %d: %s is stable: nothing is promoted before a release without breaks (REVIEW §8)" % (n, m))
        if not rev.isdigit() or not 1 <= int(rev) <= 65535:
            raise SystemExit("modcaps_gen: line %d: revision %r" % (n, rev))
        t, q = bits(tg, TARGETS, "target", m), bits(pr, PROFILES, "profile", m)
        if (t == 0) != (q == 0):
            raise SystemExit("modcaps_gen: line %d: %s has targets without profiles or profiles without targets" % (n, m))
        out.append(dict(member=m, kind=kind, tier=tier, rev=int(rev), targets=t, profiles=q, owner=owner, note=note))
    out.sort(key=lambda r: r["member"].encode())
    return out


def host_catalogue():
    """the build's ONE capability catalogue (docs/p3/MODAPI-CONTRACTS.md §3): decision names of p3mod_host.c kDecisionNames, event
    names by bit of kEventNames (bit 2 `trace` is the diagnostic flag), and the planner's catalogue-only decisions (modplan.c
    mp_input_init `decisions[i].name` rows that no provider can own, e.g. ai.tables) -> {name: kind}"""
    host = (ROOT / "src" / "platform" / "mod" / "p3mod_host.c").read_text(encoding="utf-8")
    plan = (ROOT / "src" / "platform" / "mod" / "modplan.c").read_text(encoding="utf-8")
    out = {}
    m = re.search(r"kDecisionNames\[[^]]*\]\s*=\s*\{([^}]*)\}", host)
    e = re.search(r"kEventNames\[\]\s*=\s*\{([^}]*)\}", host)
    if not m or not e:
        raise SystemExit("modcaps_gen: p3mod_host.c has no kDecisionNames / kEventNames table: the catalogue moved, update this check")
    for n in re.findall(r'"([^"]+)"', m.group(1)):
        out[n] = "decision"
    for bit, n in enumerate(re.findall(r'"([^"]+)"', e.group(1))):
        out[n] = "diagnostic" if bit == 2 else "event"
    for n in re.findall(r'decisions\[\d+\]\.name, sizeof [^,]+, "([^"]+)"', plan):
        out.setdefault(n, "decision")
    # the fact kinds of the capture-only broker (p3mod_broker.c kKindNames): catalogue members `fact.<kind>` (B2a)
    broker = (ROOT / "src" / "platform" / "mod" / "p3mod_broker.c").read_text(encoding="utf-8")
    k = re.search(r"kKindNames\[[^]]*\]\s*=\s*\{([^}]*)\}", broker)
    if not k:
        raise SystemExit("modcaps_gen: p3mod_broker.c has no kKindNames table: the broker's kinds moved, update this check")
    for n in re.findall(r'"([^"]+)"', k.group(1)):
        out["fact." + n] = "event"
    return out


def registry():
    """the linked providers of p3mod_registry.c: {id: (fixture?, test-build only?)}"""
    reg = (ROOT / "src" / "platform" / "mod" / "p3mod_registry.c").read_text(encoding="utf-8")
    test_at = reg.find("#ifdef P3MOD_TEST_PROVIDERS")
    out = {}
    for m in re.finditer(r'P3M_ABI_MINOR,\s*([A-Za-z0-9_| ]+?),\s*"([^"]+)"', reg):
        out[m.group(2)] = ("P3M_PROVIDER_FIXTURE" in m.group(1), test_at >= 0 and m.start() > test_at)
    if not out:
        raise SystemExit("modcaps_gen: no provider found in p3mod_registry.c: the registry moved, update this check")
    return out


def cross_check(rs):
    """every name of the host catalogue has a row of the same kind; every decision/event/diagnostic row is a host name. The TSV adds
    availability per target/profile, it never defines a name (one catalogue per build)."""
    cat, problems = host_catalogue(), []
    kinds = {r["member"]: r["kind"] for r in rs}
    for n, k in sorted(cat.items()):
        if kinds.get(n) != k:
            problems.append("%s: the host catalogue has it as %s, capabilities.tsv as %s" % (n, k, kinds.get(n, "(missing)")))
    # providers are members too (a proof-only provider can never arm in a player run): every linked provider has a row; a fixture
    # provider is available only to proof/stub; a test-build provider is available nowhere in a game build
    reg = registry()
    for pid, (fixture, testonly) in sorted(reg.items()):
        r = next((x for x in rs if x["member"] == pid), None)
        if r is None or r["kind"] != "provider":
            problems.append("%s: a linked provider without a provider row" % pid)
        elif fixture and r["profiles"] & 0x3:
            problems.append("%s: a test fixture provider available to player/dev" % pid)
        elif testonly and r["targets"]:
            problems.append("%s: linked only in host-test builds but available on game targets" % pid)
    for r in rs:
        if r["kind"] == "provider" and r["member"] not in reg:
            problems.append("%s: a provider row that p3mod_registry.c does not link" % r["member"])
    for r in rs:
        # (a planned public member, unavailable everywhere, is not a host name yet: Battle.Started projects battle.begin later)
        if r["kind"] in ("decision", "event", "diagnostic") and (r["targets"] or r["tier"] == "private") and r["member"] not in cat:
            problems.append("%s: a %s row that the host catalogue does not name" % (r["member"], r["kind"]))
    return problems


def render(rs):
    lines = ["/* GENERATED by tools/p3/modcaps_gen.py from config/modapi/capabilities.tsv: do not edit. Sorted by member (bytewise). */"]
    for r in rs:
        lines.append("    {%s, %s, %s, %du, 0x%02xu, 0x%02xu, %s}," % (cstr(r["member"]), cstr(r["kind"]), cstr(r["tier"]), r["rev"], r["targets"],
                                                                     r["profiles"], cstr(r["owner"])))
    return "\n".join(lines) + "\n"


def main(argv):
    probs = cross_check(rows())
    if probs:
        print("modcaps_gen: capabilities.tsv disagrees with the build's capability catalogue (p3mod_host.c / modplan.c):")
        for x in probs:
            print("  " + x)
        return 2
    text = render(rows())
    if "--check" in argv:
        cur = OUT.read_text(encoding="utf-8") if OUT.exists() else ""
        if cur != text:
            print("modcaps_gen: %s is stale (run tools/p3/modcaps_gen.py)" % OUT.relative_to(ROOT))
            return 1
        print("modcaps_gen: table up to date (%d members)" % len(rows()))
        return 0
    OUT.write_text(text, encoding="utf-8", newline="\n")
    print("modcaps_gen: wrote %s (%d members)" % (OUT.relative_to(ROOT), len(rows())))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
