#!/usr/bin/env python3
"""modproof_schema.py: the CLOSED, versioned schema of a proof manifest (config/modapi/proof/<increment>.json) and the generator of the
structure a proof needs from it (docs/p3/MODPROOF.md "The manifest schema").

    python tools/p3/modproof_schema.py check FILE...      validate manifests (exit 1 on the first refusal of each)
    python tools/p3/modproof_schema.py selftest           the negative tests: the two earlier false manifests, unknown fields, duplicate
                                                          keys and case ids, typos, contradictory or minimum-zero expectations, ...

A manifest is `"schema": "p3.proof/2"`. Nothing is copied by hand from another manifest: every field below is closed (an unknown field,
a duplicate JSON key or case id, a wrong type, a typo of a route, target, profile, member or role is a refusal before anything is built
or run), and the generator derives from it what the harness needs: per case the needs (the provider of its package from the REAL
package parser, not a regex over inline text), the profile, the gate expectation per target, the delivery and change predicates.

Release roles (REVIEW §8 "Release evidence per increment"; stage-0 review §2 item 5): a manifest names each of them once, as a case or as
a DEFERRED gate with its reason; a release verdict needs every required one PASS (UNAVAILABLE and DEFERRED are named as unmet, never
PASS)."""
import json
import re
import sys
from pathlib import Path

SCHEMA = "p3.proof/2"
TARGETS = ("lx", "w32", "w64", "l64", "android")
PROFILES = ("player", "dev", "proof", "stub")
STATUSES = ("off", "safe", "active", "refused", "compiled-out")
RELEASE_ROLES = ("clean-on", "compiled-out", "hard-off", "safe", "armed", "intended", "profile-refusal",
                 "profile-escalation", "bad-package", "runtime-failure", "rollback", "failed-last-mount", "arm-then-disable",
                 "control-after-plan")
ROLE_EXTRA = "extra"
ENV_KEY = re.compile(r"^P4PC_[A-Z0-9_]+$")
SITE = re.compile(r"^[a-z0-9._:\-/@+]{1,63}$")
REFUSAL_CODES = ("UNAVAILABLE", "UNKNOWN_MEMBER", "REVISION", "OLD_CLIENT", "NEWER_CLIENT", "DUPLICATE_NEED", "DIGEST", "UNLINKED",
                 "PROFILE", "SOURCE")


class SchemaError(Exception):
    def __init__(self, path, msg):
        super().__init__("%s: %s" % (path, msg))
        self.path, self.msg = path, msg


def _no_dups(pairs):
    seen = {}
    for k, v in pairs:
        if k in seen:
            raise SchemaError("json", "duplicate key %r" % k)
        seen[k] = v
    return seen


def load_strict(text):
    """JSON with duplicate keys refused (json.loads keeps the last silently) and no NaN/Infinity"""
    def bad_const(c):
        raise SchemaError("json", "constant %s" % c)
    return json.loads(text, object_pairs_hook=_no_dups, parse_constant=bad_const)


# ------------------------------------------------------------------------------------------------ field specs
def _type(path, v, t):
    ok = {"str": isinstance(v, str), "int": isinstance(v, int) and not isinstance(v, bool), "bool": isinstance(v, bool),
          "list": isinstance(v, list), "dict": isinstance(v, dict), "null": v is None}[t]
    if not ok:
        raise SchemaError(path, "wants %s, got %s" % (t, type(v).__name__))


def _closed(path, d, required, optional):
    _type(path, d, "dict")
    for k in d:
        if k not in required and k not in optional:
            raise SchemaError(path, "unknown field %r (allowed: %s)" % (k, ", ".join(sorted(list(required) + list(optional)))))
    for k in required:
        if k not in d:
            raise SchemaError(path, "missing field %r" % k)


def _strlist(path, v, allowed=None, nonempty=True, unique=True):
    _type(path, v, "list")
    if nonempty and not v:
        raise SchemaError(path, "empty list")
    for i, x in enumerate(v):
        _type("%s[%d]" % (path, i), x, "str")
        if allowed is not None and x not in allowed:
            raise SchemaError("%s[%d]" % (path, i), "%r is not one of %s" % (x, ", ".join(allowed)))
    if unique and len(set(v)) != len(v):
        raise SchemaError(path, "duplicate entries")


def parse_package(text):
    """the rules package text (orpheus-mod=0;k=v;...): the same rules as p3mod_host.c's parser for the fields the harness uses: every
    field once, known keys only; -> dict. (The game parses the same text; this only derives needs, it never decides Play.)"""
    out = {}
    known = ("orpheus-mod", "id", "version", "provider", "owns", "observes", "settings", "fixture")
    for part in text.split(";"):
        if "=" not in part:
            raise SchemaError("package", "field without '=': %r" % part)
        k, v = part.split("=", 1)
        if k not in known:
            raise SchemaError("package", "unknown package field %r" % k)
        if k in out:
            raise SchemaError("package", "duplicate package field %r" % k)
        out[k] = v
    for k in ("orpheus-mod", "id", "version", "provider"):
        if k not in out:
            raise SchemaError("package", "missing package field %r" % k)
    if out["orpheus-mod"] != "0":
        raise SchemaError("package", "orpheus-mod=%s (format 0 only)" % out["orpheus-mod"])
    for k in ("owns", "observes"):
        out[k] = [x for x in out.get(k, "").split(",") if x] if out.get(k) else []
        if len(set(out[k])) != len(out[k]):
            raise SchemaError("package", "duplicate name in %s" % k)
    return out


def _expect(path, e, man, routes, is_negative):
    _closed(path, e, ("status",), ("vs_control", "changed_routes", "unchanged_routes", "first_change", "cross_target", "deliveries",
                                    "deliveries_absent", "delivery_routes", "deliveries_more", "log_present", "log_present_routes", "log_absent",
                                    "refusal", "package", "gate"))
    _type(path + ".status", e["status"], "str")
    if e["status"] not in STATUSES:
        raise SchemaError(path + ".status", "%r is not one of %s" % (e["status"], ", ".join(STATUSES)))
    vc = e.get("vs_control", "identical")
    if vc not in ("identical", "changed"):
        raise SchemaError(path + ".vs_control", "identical or changed")
    if vc == "changed":
        for k in ("changed_routes", "unchanged_routes", "first_change"):
            if k not in e:
                raise SchemaError(path, "a change names %s (an unchanged route, the changed ones and the first changed site)" % k)
        _strlist(path + ".changed_routes", e["changed_routes"], routes)
        _strlist(path + ".unchanged_routes", e["unchanged_routes"], routes)
        # the reviewed route facts decide what CAN change: a battle route is never declared unchanged, a route without battles never changed
        for r in e["unchanged_routes"]:
            if r not in man["fixture"]["unchanged_routes"]:
                raise SchemaError(path + ".unchanged_routes", "%s is a battle route (fixture.battle_routes), not an unchanged one" % r)
        for r in e["changed_routes"]:
            if r not in man["fixture"]["battle_routes"]:
                raise SchemaError(path + ".changed_routes", "%s has no battle (fixture.unchanged_routes): it cannot change" % r)
        if set(e["changed_routes"]) & set(e["unchanged_routes"]):
            raise SchemaError(path, "a route is both changed and unchanged")
        if set(e["changed_routes"]) | set(e["unchanged_routes"]) != set(routes):
            raise SchemaError(path, "every fixture route is either changed or unchanged (unaccounted: %s)" %
                              ", ".join(sorted(set(routes) - set(e["changed_routes"]) - set(e["unchanged_routes"]))))
        fc = e["first_change"]
        _closed(path + ".first_change", fc, ("against", "site", "outcome"), ())
        if fc["outcome"] != "ACCEPT":
            raise SchemaError(path + ".first_change.outcome", "the first changed site of an intended change is an ACCEPT")
        if not SITE.match(fc["site"]):
            raise SchemaError(path + ".first_change.site", "not a site key")
    else:
        for k in ("changed_routes", "unchanged_routes", "first_change"):
            if k in e:
                raise SchemaError(path, "%s with vs_control identical is contradictory" % k)
    if e.get("cross_target", "identical") != "identical":
        raise SchemaError(path + ".cross_target", "identical (a known renderer exception is named per route, not switched off)")
    dl = e.get("deliveries", {})
    _type(path + ".deliveries", dl, "dict")
    more = e.get("deliveries_more", [])
    _type(path + ".deliveries_more", more, "list")
    for i, g in enumerate(more):
        gp = "%s.deliveries_more[%d]" % (path, i)
        _closed(gp, g, ("deliveries", "routes"), ())
        _type(gp + ".deliveries", g["deliveries"], "dict")
        if not g["deliveries"]:
            raise SchemaError(gp + ".deliveries", "an empty group")
        _strlist(gp + ".routes", man["fixture"]["battle_routes"] if g["routes"] == "battle_routes" else g["routes"], routes)
    for gp, dd in [(path + ".deliveries", dl)] + [("%s.deliveries_more[%d].deliveries" % (path, i), g["deliveries"]) for i, g in enumerate(more)]:
        for site, n in dd.items():
            if not SITE.match(site):
                raise SchemaError(gp, "not a site key: %r" % site)
            _type(gp + "." + site, n, "int")
            if n < 1:
                raise SchemaError(gp + "." + site, "a minimum of %d is no requirement (>= 1)" % n)
    if more and not dl:
        raise SchemaError(path + ".deliveries_more", "further groups of a case without deliveries")
    if dl and e["status"] != "active":
        raise SchemaError(path, "deliveries on a run whose status is %s" % e["status"])
    if e["status"] == "active" and not dl:
        raise SchemaError(path, "an active case names its deliveries (every claimed callback)")
    da = e.get("deliveries_absent", [])
    _strlist(path + ".deliveries_absent", da, nonempty=False)
    if set(da) & set(dl):
        raise SchemaError(path, "a site both required and absent: %s" % ", ".join(sorted(set(da) & set(dl))))
    if dl:
        dr = e.get("delivery_routes")
        if dr is None:
            raise SchemaError(path, "deliveries name their routes (delivery_routes)")
        if dr == "battle_routes":
            dr = man["fixture"]["battle_routes"]
        _strlist(path + ".delivery_routes", dr, routes)
    if "log_present_routes" in e:
        lr = e["log_present_routes"]
        if not e.get("log_present"):
            raise SchemaError(path + ".log_present_routes", "routes of no log_present line")
        _strlist(path + ".log_present_routes", man["fixture"]["battle_routes"] if lr == "battle_routes" else lr, routes)
    for k in ("log_present", "log_absent"):
        _strlist(path + "." + k, e.get(k, []), nonempty=False)
        for i, pat in enumerate(e.get(k, [])):
            try:
                re.compile(pat)
            except re.error as x:
                raise SchemaError("%s.%s[%d]" % (path, k, i), "bad regex: %s" % x)
    if e["status"] == "refused":
        if "refusal" not in e:
            raise SchemaError(path, "a refused run names its exact refusal (refusal: a regex of the gate's REFUSED line)")
        re.compile(e["refusal"])
    elif "refusal" in e:
        raise SchemaError(path + ".refusal", "only a refused run has a refusal")
    if "gate" in e:
        _closed(path + ".gate", e["gate"], ("code", "member"), ())
        if e["gate"]["code"] not in REFUSAL_CODES or e["status"] != "refused":
            raise SchemaError(path + ".gate", "an expected capability refusal (code in %s) of a refused run" % ", ".join(REFUSAL_CODES))
    if "package" in e:
        if e["status"] != "active" or e["package"] not in man["packages"]:
            raise SchemaError(path + ".package", "an active run's package (one of packages)")
    if e["status"] == "active" and "package" not in e:
        raise SchemaError(path, "an active case names the package that must be active (exact id and digest)")


def validate(man, caps=None):
    """-> the derived structure (dict) or SchemaError. CAPS: the capability catalogue (modproof.catalog()) to check member names."""
    _closed("$", man, ("schema", "increment", "about", "profile", "fixture", "packages", "cases"), ("deferred",))
    if man["schema"] != SCHEMA:
        raise SchemaError("$.schema", "%r (this harness reads %s only; a stage-0b manifest is refused, not guessed)" % (man["schema"], SCHEMA))
    for k in ("increment", "about"):
        _type("$." + k, man[k], "str")
    if man["profile"] not in PROFILES:
        raise SchemaError("$.profile", "%r" % man["profile"])
    fx = man["fixture"]
    _closed("$.fixture", fx, ("control", "routes", "targets", "battle_routes", "unchanged_routes"), ())
    _type("$.fixture.control", fx["control"], "str")
    _strlist("$.fixture.routes", fx["routes"])
    _strlist("$.fixture.targets", fx["targets"], TARGETS)
    _strlist("$.fixture.battle_routes", fx["battle_routes"], fx["routes"])
    _strlist("$.fixture.unchanged_routes", fx["unchanged_routes"], fx["routes"])
    if set(fx["battle_routes"]) & set(fx["unchanged_routes"]) or set(fx["battle_routes"]) | set(fx["unchanged_routes"]) != set(fx["routes"]):
        raise SchemaError("$.fixture", "every route is either a battle route or an unchanged route (reviewed route facts), never both")
    routes = fx["routes"]
    pk = man["packages"]
    _type("$.packages", pk, "dict")
    parsed = {}
    for name, text in pk.items():
        _type("$.packages." + name, text, "str")
        try:
            parsed[name] = parse_package(text)
        except SchemaError as x:
            raise SchemaError("$.packages." + name, x.msg)
        if parsed[name]["id"] != name:
            raise SchemaError("$.packages." + name, "the package id is %r" % parsed[name]["id"])
    cases = man["cases"]
    _type("$.cases", cases, "list")
    ids, roles, derived = set(), {}, []
    for i, c in enumerate(cases):
        p = "$.cases[%d]" % i
        _closed(p, c, ("id", "role", "why", "expect"), ("needs", "env", "build", "unavailable", "control", "requires"))
        if not SITE.match(c["id"]):
            raise SchemaError(p + ".id", "not a case key: %r" % c["id"])
        if c["id"] in ids:
            raise SchemaError(p + ".id", "duplicate case id %r" % c["id"])
        ids.add(c["id"])
        if c["role"] not in RELEASE_ROLES + (ROLE_EXTRA,):
            raise SchemaError(p + ".role", "%r is not a release role (%s) or extra" % (c["role"], ", ".join(RELEASE_ROLES)))
        if c["role"] != ROLE_EXTRA:
            if c["role"] in roles:
                raise SchemaError(p + ".role", "role %s already filled by case %s" % (c["role"], roles[c["role"]]))
            roles[c["role"]] = c["id"]
        env = c.get("env") or {}
        _type(p + ".env", env, "dict")
        for k, v in env.items():
            if not ENV_KEY.match(k):
                raise SchemaError(p + ".env", "not a P4PC_ variable: %r" % k)
            _type(p + ".env." + k, v, "str")
            if v.startswith("@inline:") or v.startswith("@sha:"):
                if v.split(":", 1)[1] not in pk:
                    raise SchemaError(p + ".env." + k, "names no package: %r" % v)
        prof = env.get("P4PC_MODS_PROFILE", man["profile"] if env.get("P4PC_MODS_PACKAGE") else None)
        if prof is not None and prof not in PROFILES:
            raise SchemaError(p + ".env.P4PC_MODS_PROFILE", "%r" % prof)
        pkg = None
        v = env.get("P4PC_MODS_PACKAGE", "")
        if v.startswith("@inline:"):
            pkg = parsed[v[8:]]
        needs = []
        for j, n in enumerate(c.get("needs", [])):
            _type("%s.needs[%d]" % (p, j), n, "list")
            if len(n) != 2 or not isinstance(n[0], str) or not isinstance(n[1], int) or isinstance(n[1], bool) or n[1] < 1:
                raise SchemaError("%s.needs[%d]" % (p, j), "[member, minimum revision >= 1]")
            needs.append((n[0], n[1], 0))
        if len({n[0] for n in needs}) != len(needs):
            raise SchemaError(p + ".needs", "duplicate member")
        if pkg:
            # the package's own claims are needs too: its provider, every decision it owns and every event it observes
            for m in [pkg["provider"]] + pkg["owns"] + pkg["observes"]:
                if m not in {n[0] for n in needs}:
                    needs.append((m, 1, 0))
        if caps is not None:
            for m, _, _ in needs:
                if m not in caps:
                    raise SchemaError(p + ".needs", "%r is not a catalogue member (typo?)" % m)
        if "build" in c:
            _closed(p + ".build", c["build"], ("cmake",), ())
            _type(p + ".build.cmake", c["build"]["cmake"], "str")
        if "control" in c and c["control"] not in ("commit",):
            raise SchemaError(p + ".control", "commit (the commit itself as its control: the cache-after-plan check)")
        if "requires" in c:
            _strlist(p + ".requires", c["requires"])
        ex = c["expect"]
        _expect(p + ".expect", ex, man, routes, False)
        if ex["status"] == "compiled-out" and "build" not in c:
            raise SchemaError(p, "compiled-out without a build variant")
        if ex["status"] == "active" and not pkg:
            raise SchemaError(p, "an active case without an inline package")
        if ex["status"] == "active" and parsed[ex["package"]] is not pkg:
            raise SchemaError(p + ".expect.package", "is not the package the case selects")
        if ex.get("vs_control") == "changed" and ex["first_change"]["against"] not in ids | {x["id"] for x in cases}:
            raise SchemaError(p + ".expect.first_change.against", "names no case")
        if pkg and ex["status"] == "active":
            alls = list(ex.get("deliveries", {})) + [s for g in ex.get("deliveries_more", []) for s in g["deliveries"]]
            for site in alls:
                base = site.rsplit(".", 1)[0] if site.endswith((".accept", ".defer", ".error")) else site
                if base.startswith("fact.") and "facts" in pkg["observes"]:
                    continue               # one fact kind of the broker's `facts` event (`ret ev fact.<kind>`)
                if base not in pkg["owns"] + pkg["observes"]:
                    raise SchemaError(p + ".expect.deliveries", "%s is not claimed by package %s (a delivery it cannot receive)" % (site, pkg["id"]))
            for m in pkg["owns"] + [o for o in pkg["observes"] if o != "trace"]:
                pre = "fact." if m == "facts" else m + "."
                if not any(s == m or s.startswith(pre) for s in alls):
                    raise SchemaError(p + ".expect.deliveries", "claimed callback %s has no required delivery (every claimed callback is exercised)" % m)
        if "gate" in ex and ex["gate"]["member"] not in {n[0] for n in needs}:
            raise SchemaError(p + ".expect.gate.member", "is not a need of the case")
        un = c.get("unavailable")
        if un is not None and "gate" in ex:
            raise SchemaError(p, "unavailable (the role's capability is missing) and expect.gate (the refusal IS the proof) exclude each other")
        if un is None and not env and "build" not in c and c["role"] in ("armed", "intended", "runtime-failure", "rollback"):
            raise SchemaError(p, "a positive role with nothing to run")
        if un is not None:
            _closed(p + ".unavailable", un, ("why", "refusal"), ())
            _closed(p + ".unavailable.refusal", un["refusal"], ("code", "member"), ())
            if un["refusal"]["code"] not in REFUSAL_CODES:
                raise SchemaError(p + ".unavailable.refusal.code", "%r" % un["refusal"]["code"])
            if un["refusal"]["member"] not in {n[0] for n in needs}:
                raise SchemaError(p + ".unavailable.refusal.member", "is not a need of the case")
        derived.append(dict(id=c["id"], role=c["role"], needs=needs, profile=prof or man["profile"], package=pkg, case=c))
    dfr = man.get("deferred", {})
    _type("$.deferred", dfr, "dict")
    for role, why in dfr.items():
        if role not in RELEASE_ROLES:
            raise SchemaError("$.deferred", "%r is not a release role" % role)
        if role in roles:
            raise SchemaError("$.deferred", "%s is both a case (%s) and deferred" % (role, roles[role]))
        _type("$.deferred." + role, why, "str")
        if len(why) < 20:
            raise SchemaError("$.deferred." + role, "a deferral says why (at least a sentence)")
    missing = [r for r in RELEASE_ROLES if r not in roles and r not in dfr]
    if missing:
        raise SchemaError("$.cases", "release roles neither covered nor deferred: %s" % ", ".join(missing))
    for d in derived:
        for r in d["case"].get("requires", []):
            if r not in ids:
                raise SchemaError("$.cases." + d["id"] + ".requires", "names no case %r" % r)
    return dict(cases=derived, roles=roles, deferred=dfr, packages=parsed)


def load(path, caps=None):
    text = Path(path).read_text(encoding="utf-8")
    man = load_strict(text)
    return man, validate(man, caps)


# ------------------------------------------------------------------------------------------------ selftest
def selftest():
    import copy
    here = Path(__file__).resolve().parent
    good_path = here.parent.parent / "config" / "modapi" / "proof" / "0b.json"
    fails = []
    n = 0
    try:
        good = load_strict(good_path.read_text(encoding="utf-8"))
        validate(good)
    except SchemaError as x:
        print("modproof_schema selftest: the shipped 0b.json is refused: %s" % x)
        return 1

    def refused(name, man=None, text=None, want=None):
        nonlocal n
        n += 1
        try:
            validate(load_strict(text) if text is not None else man)
        except SchemaError as x:
            if want and want not in str(x):
                fails.append("%s: refused, but for %s (wanted %r)" % (name, x, want))
            return
        except (KeyError, TypeError, AttributeError) as x:
            fails.append("%s: crashed with %r instead of a SchemaError" % (name, x))
            return
        fails.append("%s: accepted" % name)

    # the two earlier FALSE manifests (stage-0 review §2): their oracle said ng was not a changed route; today the schema refuses both shapes
    for f in sorted((here / "tests" / "modproof" / "manifests").glob("false-*.json")):
        refused(f.stem, text=f.read_text(encoding="utf-8"))
    for f in sorted((here / "tests" / "modproof" / "manifests").glob("bad-*.json")):
        refused(f.stem, text=f.read_text(encoding="utf-8"))
    m = copy.deepcopy(good); m["cases"][0]["typo_field"] = 1
    refused("unknown case field", m, want="unknown field")
    m = copy.deepcopy(good); m["extra"] = 1
    refused("unknown top field", m, want="unknown field")
    refused("duplicate json key", text='{"schema": "p3.proof/2", "schema": "p3.proof/2"}', want="duplicate key")
    m = copy.deepcopy(good); m["cases"].append(copy.deepcopy(m["cases"][0]))
    refused("duplicate case id", m, want="duplicate case id")
    m = copy.deepcopy(good); m["fixture"]["targets"].append("w65")
    refused("target typo", m, want="w65")
    m = copy.deepcopy(good); m["schema"] = "p3.proof/1"
    refused("old schema", m, want="schema")
    c = next(x for x in good["cases"] if x["role"] == "armed")
    m = copy.deepcopy(good); next(x for x in m["cases"] if x["role"] == "armed")["expect"]["deliveries"]["battle.begin"] = 0
    refused("minimum zero", m, want="no requirement")
    m = copy.deepcopy(good); next(x for x in m["cases"] if x["role"] == "armed")["expect"]["deliveries"].pop("battle.end")
    refused("claimed callback without delivery", m, want="claimed callback battle.end")
    m = copy.deepcopy(good); next(x for x in m["cases"] if x["role"] == "armed")["expect"]["deliveries"]["rand"] = 1
    refused("delivery not claimed", m, want="not claimed")
    m = copy.deepcopy(good); x = next(x for x in m["cases"] if x["role"] == "intended")["expect"]; x["unchanged_routes"] = []
    refused("no unchanged route", m)
    # the oracle of both false manifests in this schema: ng (a battle route) not among the changed routes
    m = copy.deepcopy(good); x = next(x for x in m["cases"] if x["role"] == "intended")["expect"]
    x["changed_routes"] = ["visit", "fn430"]; x["unchanged_routes"] = x["unchanged_routes"] + ["ng"]
    refused("false oracle (ng unchanged) in p3.proof/2", m, want="ng is a battle route")
    m = copy.deepcopy(good); x = next(x for x in m["cases"] if x["role"] == "intended")["expect"]
    x["changed_routes"] = ["visit", "fn430"]
    refused("false oracle (ng unaccounted) in p3.proof/2", m, want="unaccounted")
    m = copy.deepcopy(good); x = next(x for x in m["cases"] if x["role"] == "intended")["expect"]; x["changed_routes"] = x["changed_routes"][:-1]
    refused("unaccounted route", m, want="unaccounted")
    m = copy.deepcopy(good); x = next(x for x in m["cases"] if x["role"] == "hard-off")["expect"]; x["changed_routes"] = ["ng"]
    refused("contradictory: identical with changed routes", m, want="contradictory")
    m = copy.deepcopy(good); x = next(x for x in m["cases"] if x["role"] == "bad-package")["expect"]; x.pop("refusal")
    refused("refused without its exact refusal", m, want="exact refusal")
    m = copy.deepcopy(good); m["cases"] = [x for x in m["cases"] if x["role"] != "rollback"]
    refused("a release role neither covered nor deferred", m, want="rollback")
    m = copy.deepcopy(good); x = next(x for x in m["cases"] if x["role"] == "armed"); x["needs"].append(["battle.begn", 1])
    n += 1
    try:
        validate(m, caps={"battle.begin": 1, "battle.end": 1, "damage.before_clamp": 1, "trace": 1, "orpheus.noop": 1})
        fails.append("a member typo was accepted")
    except SchemaError:
        pass
    m = copy.deepcopy(good); m["packages"]["proof.b"] += ";owns=battle.end"
    refused("duplicate package field", m, want="duplicate package field")
    m = copy.deepcopy(good); x = next(x for x in m["cases"] if x["role"] == "armed")["expect"]; x["deliveries_absent"].append("battle.begin")
    refused("required and absent", m, want="both required and absent")
    # the join: the broker manifest's groups (deliveries_more, log_present_routes) are closed and checked like the rest
    broker_path = here.parent.parent / "config" / "modapi" / "proof" / "o1-broker.json"
    if broker_path.exists():
        bk = load_strict(broker_path.read_text(encoding="utf-8"))
        n += 1
        try:
            validate(bk)
        except SchemaError as x:
            fails.append("the shipped o1-broker.json is refused: %s" % x)
        m = copy.deepcopy(bk); next(x for x in m["cases"] if x["role"] == "armed")["expect"]["deliveries_more"][0]["deliveries"]["rand"] = 1
        refused("deliveries_more: a delivery the package does not claim", m, want="not claimed")
        m = copy.deepcopy(bk); next(x for x in m["cases"] if x["role"] == "armed")["expect"]["deliveries_more"][0]["routes"] = ["s2426"]
        refused("deliveries_more: a route typo", m, want="s2426")
        m = copy.deepcopy(bk); next(x for x in m["cases"] if x["role"] == "armed")["expect"]["deliveries_more"][0]["extra"] = 1
        refused("deliveries_more: an unknown field", m, want="unknown field")
        m = copy.deepcopy(bk); x = next(x for x in m["cases"] if x["id"] == "negatives")["expect"]; x.pop("log_present")
        refused("log_present_routes without log_present", m, want="no log_present")
        m = copy.deepcopy(bk); x = next(x for x in m["cases"] if x["role"] == "armed")["expect"]
        x["deliveries"] = {k: v for k, v in x["deliveries"].items() if not k.startswith("fact.")}; x.pop("deliveries_more")
        refused("facts claimed without a fact delivery", m, want="claimed callback facts")
    for f in fails:
        print("modproof_schema selftest FAIL: %s" % f)
    print("modproof_schema selftest: %d negative manifests, %d failed" % (n, len(fails)))
    return 1 if fails else 0


def main(argv):
    if argv[:1] == ["selftest"]:
        return selftest()
    if argv[:1] == ["check"] and len(argv) > 1:
        rc = 0
        for f in argv[1:]:
            try:
                load(f)
                print("%s: ok" % f)
            except SchemaError as x:
                print("%s: REFUSED %s" % (f, x))
                rc = 1
        return rc
    print(__doc__)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
