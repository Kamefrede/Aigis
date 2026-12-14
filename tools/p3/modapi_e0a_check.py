#!/usr/bin/env python3
"""E0a: check the battle trace of the mod API (docs/p3/MODAPI-PROOF.md "Step 2").

Reads one or more mod logs (P4PC_MODS_LOG of a run with a package that observes `trace`, src/platform/mod/p3mod_trace.c) and
rebuilds, per battle, the ledger of ROOTS: one root per admission of btlOrderUpdate (a regular head or a queued interrupt),
reserved before the action's synchronous init (adm.reserve), published after turnNo++ (adm.commit), and closed exactly once by
btlOrderFinishAction / btlOrderFinishInterruptAction (finish / finish.int), by the end of the battle at the end of an action
(terminal), or, for what is still open, by the teardown (battle.end). Every result row, packet, One More packet and random
draw is attributed to the innermost open root.

A log only counts when it is NOT VACUOUS: it must hold the `package ... active` line of a package whose `on` bits include the trace
(0x4), at least one battle with both its battle.begin and battle.end, and trace lines inside it; a trace line of a battle that
has no battle.begin is a violation, and so is a log with no battle at all. `--expect` adds per-log minimums (battles, roots,
interrupt roots, hits, draws, result packets). Unapplied packets need a disposition: after the terminal they are "the battle
ended before they ran"; before it they are a violation.

Violations (exit 1):
  - a commit with no matching reservation, or a second commit of one reservation (a duplicate root);
  - a regular admission while another regular root of a DIFFERENT action is open (a missing close);
  - a close of an action that has no open root after the battle's first admission (a close with no root);
  - a root closed twice; a reservation never committed; a result packet applied twice, or applied with no creation;
  - a battle that ends (battle.end) with an open root and no terminal, or that has no battle.end.
Reported, not violations: finishes before the first admission (the startup rotations of btlMainInitStateUnitCreate), events
outside any root (orphans, by kind), packets created but never applied (the battle ended first), stalls, draws.

    python tools/p3/modapi_e0a_check.py LOG [LOG...] [--json OUT]
    python tools/p3/modapi_e0a_check.py LOG --expect battles=2,roots=20,hits=20,rand=300,interrupt=0
    python tools/p3/modapi_e0a_check.py --same LOG1 LOG2       both logs valid and non-empty, and the same event for event (flips included)
    python tools/p3/modapi_e0a_check.py --selftest             the negative fixtures: an empty log, a log without the trace,
                                                               a dropped commit, a dropped battle.begin, two empty logs
"""
import argparse
import collections
import hashlib
import json
import re
import sys
from pathlib import Path

T_RE = re.compile(r"^p3mod: T f=(\d+) b=(\d+) (\S+) (-?\d+) (-?\d+) (-?\d+) (-?\d+) amb=(\d+) priv=(\d+)$")
RAND_RE = re.compile(r"^p3mod: T f=(\d+) b=(\d+) rand (-?\d+) (-?\d+) (-?\d+) raw=(\d+) amb=(\d+) priv=(\d+)(?: who=(-?\d+))?"
                     r"(?: up=(-?\d+) site=(-?\d+) p=(-?\d+) own=(\d+):(-?\d+) ph=(-?\d+) pkt=(-?\d+) n=(\d+))?$")
STALL_RE = re.compile(r"^p3mod: T f=(\d+) stall branch=(-?\d+) id=(-?\d+) st=(-?\d+) polls=(\d+) from=(\d+)(?: held=(\d+))?$")
PKTREG_RE = re.compile(r"^p3mod: T f=(\d+) b=(\d+) pkt\.reg (-?\d+) (-?\d+) (-?\d+) who=(-?\d+) own=(\d+):(-?\d+) ph=(-?\d+) pkt=(-?\d+)$")
RAND_TABLE = Path(__file__).resolve().parent.parent.parent / "config" / "modapi" / "rand_sites.tsv"
OWN = {0: "outside", 1: "action", 2: "packet", 3: "main", 4: "phase"}           # include/p3mod/abi0.h P3M_OWN_*
PHASES = {0: "outside the battle task", 1: "rush toggle", 2: "packets 0", 3: "main state", 4: "actions", 5: "order", 6: "lights", 7: "units",
          8: "sound records", 9: "effects", 10: "camera", 11: "voice", 12: "sound", 13: "packets 1", 14: "3D draw packets"}
SETTLED = (1, 33, 34)     # STANDBY, DEAD, EXIT: the action is over (include/Battle/btlAction.h BtlActionState)


def load_rand_sites(path):
    """cid -> (function, count, purpose) of config/modapi/rand_sites.tsv (`site` rows only: a skipped row's draws are unknown)"""
    out = {}
    for line in Path(path).read_text(encoding="utf-8").splitlines():
        if not line.strip() or line.startswith("#"):
            continue
        p = line.split("\t")
        if p[1] == "site":
            out[int(p[0])] = (p[8], int(p[5]), p[7])
    return out
EV_RE = re.compile(r"^p3mod: ev (\S+) b=(\d+)(.*)$")
DEC_RE = re.compile(r"^p3mod: dec ")
PKG_RE = re.compile(r"^p3mod: package (\S+) v(\d+) active \(sha256 ([0-9a-f]+)\.\.\.\), provider (\S+) v\d+, owns (\S+), observes (\S+), on (0x[0-9a-f]+)$")


class Battle:
    def __init__(self, n):
        self.n = n
        self.roots = []            # dicts: serial, id, branch, state, closes, events
        self.stack = []            # open root indices, innermost last
        self.admitted = 0
        self.rotations = 0
        self.violations = []
        self.orphans = collections.Counter()
        self.kinds = collections.Counter()
        self.packets = collections.OrderedDict()   # key -> [root serial, ...] FIFO
        self.pkt_unapplied = 0
        self.stalls = collections.Counter()
        self.stall_polls = 0
        self.rand = collections.Counter()
        self.rand_raw = 0
        self.ambient = 0
        self.private = 0
        self.terminal = False
        self.ended = False
        self.callers = []
        self.one_more = collections.Counter()
        self.tails = {}            # action id -> root index: closed (READY published) but the action has not reached STANDBY/EXIT/DEAD yet
        self.overlaps = 0          # admissions while another action's tail is still running
        self.tail_draws = 0
        self.consumers = collections.Counter()
        self.ledger = []           # (n, consumer id, bound, value) of every draw: the per-consumer RNG identity
        self.consumer_ord = collections.Counter()
        self.unknown_sites = 0
        self.held = collections.Counter()
        self.held_next = {}        # branch -> the action a held stall waits for: the next admission of that branch must be it
        self.settle_lag = []       # frames from a root's close to its action's settle (STANDBY / DEAD / EXIT)
        self.unsettled_terminal = 0

    def v(self, msg):
        self.violations.append(msg)

    def top(self):
        return self.roots[self.stack[-1]] if self.stack else None

    def open_of(self, aid, branch=None):
        for i in reversed(self.stack):
            r = self.roots[i]
            if r["id"] == aid and (branch is None or r["branch"] == branch):
                return i
        return None

    def close(self, i, how, f):
        r = self.roots[i]
        if r["closed"]:
            self.v(f"f={f}: root {r['serial']} (action {r['id']}) closed twice ({r['closed']} then {how})")
            return
        if r["state"] != "committed":
            self.v(f"f={f}: root {r['serial']} (action {r['id']}) closed by {how} before its commit")
        r["closed"] = how
        r["closed_f"] = f
        self.stack.remove(i)
        self.tails[r["id"]] = i


def consumer_of(cur, sites, who, up, site, okind, oid, ph, pkt, packets):
    """(class, consumer id) of one draw: the draw SITE (function#ordinal of config/modapi/rand_sites.tsv) and its logical OWNER
    (the root of the action that runs, the tail of a closed root, a child init inside another root, a packet and the root that
    registered it, a main-state step, the battle task phase, or outside the battle task). None when the site is unknown."""
    cid, k = divmod(site, 256)
    if site <= 0 or cid not in sites or not 1 <= k <= sites[cid][1]:
        return None, None
    where = f"{sites[cid][0]}#{k}"
    if who > 0:
        i = cur.open_of(who) if cur else None
        if i is not None:
            return "root (own action)", f"{where}@root{cur.roots[i]['serial']}"
        if cur and who in cur.tails:
            return "tail of its closed root", f"{where}@tail{cur.roots[cur.tails[who]]['serial']}"
        j = (cur.open_of(up) if up > 0 else None) if cur else None
        if j is not None or (cur and up in cur.tails):
            r = cur.roots[j] if j is not None else cur.roots[cur.tails[up]]
            return "child init in a root", f"{where}@child{r['serial']}:a{who}"
        return ("action before the first admission (setup)" if not cur or cur.admitted == 0 else "action with no root"), f"{where}@a{who}"
    if pkt > 0:
        reg = packets.get(pkt)
        if reg is None:
            return "packet never registered", None
        return ("packet of a root" if reg["root"] else "packet of no root (" + reg["by"] + ")"), \
            f"{where}@pkt{pkt}" + (f"(root{reg['root']})" if reg["root"] else f"({reg['by']})")
    if okind == 3:
        return "main-state step", f"{where}@main{oid // 2}/{'init' if oid % 2 else 'update'}"
    if okind == 4:
        return "battle task phase", f"{where}@phase:{PHASES.get(oid, oid)}"
    return "outside the battle task", f"{where}@outside"


def analyse(paths, rand_table=None):
    battles = {}
    logs = {}
    cur = None
    pending = []               # caller lines before the battle opens (the caller starts it, then btlStart opens it)
    sites = load_rand_sites(rand_table or RAND_TABLE)
    for path in paths:
        info = logs[path] = dict(package=None, t_lines=0, stray=0, problems=[], outside_draws=0, outside_unknown=0, consumer_lines=0)
        cur = None
        packets = {}           # packet uid -> who registered it (the uid restarts per battle: the latest registration is the one)
        for raw in open(path, encoding="utf-8", errors="replace"):
            line = raw.rstrip("\n")
            m = PKG_RE.match(line)
            if m:
                info["package"] = dict(id=m.group(1), version=m.group(2), sha256=m.group(3), provider=m.group(4), owns=m.group(5),
                                       observes=m.group(6), on=m.group(7))
                continue
            if line.startswith("p3mod: T "):
                info["t_lines"] += 1
            m = EV_RE.match(line)
            if m:
                ev, b = m.group(1), int(m.group(2))
                if ev == "battle.begin":
                    cur = battles.setdefault((path, b), Battle(b))
                    cur.callers.extend(pending)
                    pending = []
                elif ev == "battle.end" and cur is not None:
                    for i in list(cur.stack):
                        r = cur.roots[i]
                        if not cur.terminal:
                            cur.v(f"battle.end with root {r['serial']} (action {r['id']}) open and no terminal")
                        cur.close(i, "teardown", "end")
                    left = sum(len(q) for q in cur.packets.values())
                    if left and not cur.terminal:
                        cur.v(f"{left} result packets created and never applied, and the battle had no terminal")
                    cur.pkt_unapplied += left      # disposition: the battle ended before they ran
                    for aid, i in list(cur.tails.items()):
                        r = cur.roots[i]
                        if r["closed"] in ("terminal", "teardown") or cur.terminal:
                            cur.unsettled_terminal += 1     # disposition: the battle was decided while it ran its tail
                        else:
                            cur.v(f"root {r['serial']} (action {aid}) closed by {r['closed']} at f={r.get('closed_f')} never settled (no STANDBY/DEAD/EXIT) and the battle had no terminal")
                    for br, aid in cur.held_next.items():
                        if not cur.terminal:
                            cur.v(f"a held {br} head (action {aid}) was never admitted, and the battle had no terminal")
                    cur.ended = True
                    cur = None
                continue
            m = STALL_RE.match(line)
            if m:
                if cur:
                    br = "queued" if m.group(2) == "1" else "null" if m.group(2) == "2" else "head"
                    cur.stalls[(br, int(m.group(4)))] += 1
                    cur.stall_polls += int(m.group(5))
                    if m.group(7) and int(m.group(7)):
                        cur.held[br] += int(m.group(7))
                        cur.held_next["int" if br == "queued" else "reg"] = int(m.group(3))
                continue
            m = PKTREG_RE.match(line)
            if m:
                uid, who, okind, oid, parent = int(m.group(3)), int(m.group(6)), int(m.group(7)), int(m.group(8)), int(m.group(10))
                root = None
                if cur and who > 0:
                    i = cur.open_of(who)
                    root = cur.roots[i]["serial"] if i is not None else cur.roots[cur.tails[who]]["serial"] if who in cur.tails else None
                elif parent > 0 and parent in packets:
                    root = packets[parent]["root"]
                by = f"a{who}" if who > 0 else f"pkt{parent}" if parent > 0 else f"main{oid // 2}" if okind == 3 else \
                    f"phase:{PHASES.get(oid, oid)}" if okind == 4 else "outside"
                packets[uid] = dict(root=root, by=by)
                continue
            m = RAND_RE.match(line)
            if m and m.group(11) is not None:
                # a draw with its consumer identity (site + owner)
                who, up, site, purpose = int(m.group(9)), int(m.group(10)), int(m.group(11)), int(m.group(12))
                okind, oid, ph, pkt, n = int(m.group(13)), int(m.group(14)), int(m.group(15)), int(m.group(16)), int(m.group(17))
                info["consumer_lines"] += 1
                if cur is None:
                    info["outside_draws"] += 1
                    if consumer_of(None, sites, who, up, site, okind, oid, ph, pkt, packets)[1] is None:
                        info["outside_unknown"] += 1
                    continue
                cur.rand[int(m.group(3))] += 1
                cur.rand_raw += int(m.group(6))
                cur.ambient += int(m.group(7))
                cur.private += int(m.group(8))
                if who < 0:
                    cur.v(f"f={m.group(1)}: a draw with the scope stack overflowed or unbalanced")
                    continue
                cls, cons = consumer_of(cur, sites, who, up, site, okind, oid, ph, pkt, packets)
                if cons is None:
                    cur.unknown_sites += 1
                    cur.v(f"f={m.group(1)}: draw {n} (bound {m.group(3)}) at an unknown site {site}" + (f" ({cls})" if cls else "") +
                          ": a datCalcRand call without a row in config/modapi/rand_sites.tsv")
                    cur.ledger.append((n, "UNKNOWN", int(m.group(3)), int(m.group(4))))   # (kept in the ledger: the ordinals stay checked)
                    continue
                if n != len(cur.ledger) + 1:
                    cur.v(f"f={m.group(1)}: draw ordinal {n}, expected {len(cur.ledger) + 1} (a draw is missing from the log)")
                cur.consumers[cls] += 1
                if cls in ("root (own action)", "tail of its closed root"):
                    i = cur.open_of(who) if cls.startswith("root") else cur.tails[who]
                    cur.roots[i]["draws"] += 1
                cur.consumer_ord[cons] += 1
                cur.ledger.append((n, cons, int(m.group(3)), int(m.group(4))))
                continue
            if m:
                if cur:
                    cur.rand[int(m.group(3))] += 1
                    cur.rand_raw += int(m.group(6))
                    cur.ambient += int(m.group(7))
                    cur.private += int(m.group(8))
                    who = int(m.group(9)) if m.group(9) is not None else None
                    if who is not None:
                        # the consumer is the action whose update or state init is running (src/platform/mod/p3mod_trace.c)
                        i = cur.open_of(who)
                        if who > 0 and i is not None:
                            cur.consumers["root (own action)"] += 1
                            cur.roots[i]["draws"] += 1
                        elif who > 0 and who in cur.tails:
                            cur.consumers["tail of its closed root"] += 1
                            cur.roots[cur.tails[who]]["draws"] += 1
                        elif who > 0:
                            cur.consumers["action with no root" + (" (setup)" if cur.admitted == 0 else "")] += 1
                        elif who < 0:
                            cur.v(f"f={m.group(1)}: a draw with the actor stack overflowed")
                        else:
                            cur.consumers["no action (main state, order, packets, camera...)"] += 1
                        continue
                    t = cur.top()
                    if t:
                        t["draws"] += 1
                        if cur.tails:
                            cur.both_draws = getattr(cur, "both_draws", 0) + 1
                    elif cur.tails:
                        cur.tail_draws += 1     # the tail of a closed root (ENDHOME and the like), attributed to it
                    else:
                        # outside every root: battle setup before the first admission, between roots, or after the terminal
                        cur.orphans["rand." + ("setup" if cur.admitted == 0 else "after-terminal" if cur.terminal else "between")] += 1
                continue
            m = T_RE.match(line)
            if not m:
                continue
            f, b, kind = int(m.group(1)), int(m.group(2)), m.group(3)
            a, bb, c, d = (int(m.group(i)) for i in range(4, 8))
            if kind in ("caller", "script.battle", "caller.resume"):
                if kind != "caller.resume":
                    (cur.callers if cur else pending).append((kind, a, bb))
                elif kind == "caller.resume":
                    key = (path, b)
                    if key in battles:
                        battles[key].callers.append((kind, a, bb))
                continue
            if cur is None:
                if b > 0:
                    info["stray"] += 1     # a trace line of battle b while no battle.begin was seen: the ledger cannot be opened
                continue
            cur.kinds[kind] += 1
            cur.ambient += int(m.group(8))
            cur.private += int(m.group(9))
            if kind == "state" and bb in SETTLED and a in cur.tails:
                # STANDBY / DEAD / EXIT: the closed root's action has settled: the action is over (docs/p3/MODAPI.md "Action over")
                r = cur.roots[cur.tails.pop(a)]
                r["settled"] = f
                cur.settle_lag.append(f - r.get("closed_f", f))
            if kind == "adm.reserve":
                branch = "int" if a == 1 else "reg"
                if branch in cur.held_next:
                    if cur.held_next[branch] != bb:
                        cur.v(f"f={f}: the held {branch} head was action {cur.held_next[branch]}, but action {bb} was admitted next (admission order)")
                    del cur.held_next[branch]
                if bb in cur.tails:
                    r = cur.roots[cur.tails[bb]]
                    cur.v(f"f={f}: action {bb} admitted again while its root {r['serial']} (closed by {r['closed']}) has not settled: "
                          "'action over' would come after its next turn began")
                if cur.tails:
                    cur.overlaps += 1
                if branch == "reg":
                    for i in cur.stack:
                        r = cur.roots[i]
                        if r["branch"] == "reg" and r["id"] != bb:
                            cur.v(f"f={f}: regular admission of action {bb} while regular root {r['serial']} (action {r['id']}) is open")
                cur.roots.append(dict(serial=len(cur.roots) + 1, id=bb, branch=branch, state="reserved", closed=None, events=0, draws=0, f=f))
                cur.stack.append(len(cur.roots) - 1)
            elif kind == "adm.commit":
                branch = "int" if a == 1 else "reg"
                t = cur.top()
                if t is None or t["id"] != bb or t["branch"] != branch:
                    cur.v(f"f={f}: commit of action {bb} ({branch}) matches no open reservation (innermost: {t and (t['id'], t['branch'], t['state'])})")
                elif t["state"] == "committed":
                    cur.v(f"f={f}: second commit of root {t['serial']} (action {bb}): a duplicate root")
                else:
                    t["state"] = "committed"
                    cur.admitted += 1
            elif kind in ("finish", "finish.int"):
                interrupt = bb == 1
                i = cur.open_of(a, "int" if interrupt else "reg")
                if i is None:
                    if cur.admitted == 0:
                        cur.rotations += 1
                    else:
                        cur.v(f"f={f}: {kind} of action {a} (interrupt={int(interrupt)}) with no open root")
                else:
                    how = kind if (kind == "finish" or interrupt) else "finish.extra"
                    if how == "finish.extra":
                        cur.one_more["extra-turn"] += 1
                    cur.close(i, how, f)
            elif kind == "terminal":
                cur.terminal = True
                i = cur.open_of(a)
                if i is not None:
                    cur.close(i, "terminal", f)
            elif kind == "pkt.create":
                key = (a, bb, c, d)
                cur.packets.setdefault(key, []).append(cur.top()["serial"] if cur.top() else 0)
                if not cur.top():
                    cur.orphans[kind] += 1
                else:
                    cur.top()["events"] += 1
            elif kind in ("pkt.apply", "pkt.drop"):
                key = (a, bb, c, d)
                q = cur.packets.get(key)
                if not q:
                    cur.v(f"f={f}: {kind} {key} with no created packet left (applied twice, or never created)")
                else:
                    q.pop(0)
                    if not q:
                        del cur.packets[key]
            else:
                t = cur.top()
                if t:
                    t["events"] += 1
                elif kind not in ("state", "end.count"):
                    cur.orphans[kind] += 1
                if kind == "pkt.state.apply":
                    cur.one_more["flags=%d" % bb] += 1
    for path, info in logs.items():
        mine = [bt for (pth, _), bt in battles.items() if pth == path]
        if info["package"] is None:
            info["problems"].append("no `p3mod: package ... active` line: hard off, refused, or not a mod log")
        elif not int(info["package"]["on"], 16) & 4:
            info["problems"].append(f"the package does not observe the trace (on {info['package']['on']}): no E0a events can be in this log")
        if not mine:
            info["problems"].append("no battle (no battle.begin line): nothing was checked")
        if info["stray"]:
            info["problems"].append(f"{info['stray']} trace lines of a battle with no battle.begin")
        if info["t_lines"] == 0:
            info["problems"].append("no trace line at all")
        for bt in mine:
            if not bt.roots:
                bt.v("a battle with no root (no admission was traced)")
    for key, bt in battles.items():
        if not bt.ended:
            bt.v("no battle.end (the log ends inside the battle)")
        for r in bt.roots:
            if r["state"] != "committed":
                bt.v(f"root {r['serial']} (action {r['id']}) reserved at f={r['f']} but never committed")
    return battles, logs


def report(battles):
    out = []
    bad = 0
    for (path, n), bt in sorted(battles.items(), key=lambda kv: (kv[0][0], kv[0][1])):
        closes = collections.Counter(r["closed"] for r in bt.roots)
        branches = collections.Counter(r["branch"] for r in bt.roots)
        row = dict(log=path, battle=n, roots=len(bt.roots), regular=branches["reg"], interrupt=branches["int"],
                   closes=dict(closes), rotations=bt.rotations, terminal=bt.terminal, orphans=dict(bt.orphans),
                   results=bt.kinds["results"], hits=bt.kinds["hit"], pkt_create=bt.kinds["pkt.create"], pkt_apply=bt.kinds["pkt.apply"],
                   pkt_drop=bt.kinds["pkt.drop"], pkt_unapplied=bt.pkt_unapplied, one_more=dict(bt.one_more),
                   stalls={f"{k[0]}:{k[1]}": v for k, v in bt.stalls.items()}, stall_polls=bt.stall_polls,
                   rand=sum(bt.rand.values()), rand_by_max={str(k): v for k, v in sorted(bt.rand.items())}, rand_raw=bt.rand_raw,
                   ambient_draws=bt.ambient, private_draws=bt.private, callers=bt.callers, violations=bt.violations,
                   tail_draws=bt.tail_draws, draws_root_and_tail=getattr(bt, "both_draws", 0), admissions_during_tail=bt.overlaps,
                   unsettled_at_end=len(bt.tails), draw_consumers=dict(bt.consumers), unknown_sites=bt.unknown_sites,
                   consumers=len(bt.consumer_ord), ledger_sha=hashlib.sha256("\n".join(f"{n} {c} {mx} {v}" for n, c, mx, v in bt.ledger)
                                                                           .encode()).hexdigest()[:16],
                   held=dict(bt.held), settle_lag_max=max(bt.settle_lag or [0]), settled=len(bt.settle_lag),
                   unsettled_terminal=bt.unsettled_terminal)
        row["_ledger"] = bt.ledger
        out.append(row)
        bad += len(bt.violations)
    return out, bad


def check_expect(rows, logs, expect):
    """per-log minimums: battles, roots, interrupt, hits, rand, packets"""
    problems = []
    for path in logs:
        mine = [r for r in rows if r["log"] == path]
        have = dict(battles=len(mine), roots=sum(r["roots"] for r in mine), interrupt=sum(r["interrupt"] for r in mine),
                    hits=sum(r["hits"] for r in mine), rand=sum(r["rand"] for r in mine), packets=sum(r["pkt_create"] for r in mine))
        for k, v in expect.items():
            if k not in have:
                raise SystemExit(f"--expect: unknown key {k} (battles, roots, interrupt, hits, rand, packets)")
            if have[k] < v:
                problems.append(f"{path}: {k} {have[k]} < expected {v}")
    return problems


def run(paths, expect=None, quiet=False, rand_table=None):
    battles, logs = analyse(paths, rand_table)
    rows, bad = report(battles)
    for path, info in logs.items():
        # every battle draw must carry its consumer identity (a log of the step-2 build without it is not E0a evidence any more)
        if any(r["log"] == path and r["rand"] for r in rows) and info["consumer_lines"] == 0:
            info["problems"].append("battle draws without consumer identity (no site=/own= on the rand lines: an older build)")
        if info["outside_unknown"]:
            info["problems"].append(f"{info['outside_unknown']} draws outside a battle at an unknown site")
    problems = [f"{p}: {x}" for p, info in logs.items() for x in info["problems"]]
    problems += check_expect(rows, logs, expect or {})
    if not quiet:
        for p, info in logs.items():
            k = info["package"]
            print(f"{p}: mode " + (f"package {k['id']} v{k['version']} sha256 {k['sha256']}..., provider {k['provider']}, owns {k['owns']}, observes {k['observes']}, on {k['on']}"
                                   if k else "NO PACKAGE LINE") + f"; {info['t_lines']} trace lines")
        for r in rows:
            print(f"{r['log']} battle {r['battle']}: {r['roots']} roots ({r['regular']} regular, {r['interrupt']} interrupt), closes {r['closes']}, "
                  f"rotations {r['rotations']}, terminal {r['terminal']}; results {r['results']}, hits {r['hits']}, packets {r['pkt_create']} created / "
                  f"{r['pkt_apply']} applied / {r['pkt_drop']} dropped / {r['pkt_unapplied']} unapplied (disposition: the battle ended first); one-more {r['one_more']}; "
                  f"stalls {r['stalls']} ({r['stall_polls']} polls); draws: {r['rand']} datCalcRand {r['rand_by_max']}, {r['rand_raw']} raw inside, "
                  f"{r['ambient_draws']} ambient, {r['private_draws']} private; tails: {r['tail_draws']} draws in a closed root's tail, "
                  f"{r['draws_root_and_tail']} while a root and another's tail are both open, {r['admissions_during_tail']} admissions during a tail, "
                  f"{r['unsettled_at_end']} unsettled at the end; orphans {r['orphans']}; callers {r['callers']}")
            print(f"  draw consumers: {r['rand']} draws, {r['rand'] - r['unknown_sites']} attributed to {r['consumers']} consumer ids "
                  f"(site@owner), {r['unknown_sites']} at an unknown site; by owner {r['draw_consumers']}; ledger sha {r['ledger_sha']}")
            print(f"  action over: {r['settled']} roots settled (largest lag close -> settle {r['settle_lag_max']} flips), "
                  f"{r['unsettled_terminal']} still in their tail when the battle was decided; held stalls {r['held']}")
            for v in r["violations"]:
                print(f"  VIOLATION {v}")
        for p, info in logs.items():
            if info["outside_draws"]:
                print(f"{p}: {info['outside_draws']} draws outside a battle ({info['outside_unknown']} at an unknown site)")
        for x in problems:
            print(f"  INVALID {x}")
        print(f"modapi_e0a_check: {len(rows)} battles, {bad} violations, {len(problems)} validity problems -> {'FAIL' if bad or problems else 'PASS'}")
    return rows, bad + len(problems)


# site id -> (kind, variant) of its reach counter (src/platform/mod/p3mod_trace.c p3mod_reach)
SITE_REACH = {
    "battle.begin": (50, 0), "battle.end": (51, 0), "resolve.enter": (52, 0), "resolve.leave": (53, 0), "damage.before_clamp": (54, 0),
    "trace.adm.reserve.int": (1, 1), "trace.adm.reserve.reg": (1, 0), "trace.adm.commit": (2, 0),
    "trace.stall.queued": (16, 1), "trace.stall.null": (16, 2), "trace.stall.head": (16, 0),
    "trace.state.set": (3, 0), "trace.state.delay0": (3, 1), "trace.state.pending": (3, 2), "trace.end.count": (4, 0),
    "trace.terminal": (7, 0), "trace.finish": (5, 0), "trace.finish.int": (6, 0), "trace.results": (8, 0), "trace.hit": (9, 0),
    "trace.pkt.create": (10, 0), "trace.pkt.drop": (18, 0), "trace.pkt.apply": (11, 0), "trace.pkt.state.create": (12, 0),
    "trace.pkt.state.apply": (13, 0), "trace.rand.enter": (20, 0), "trace.rand": (21, 0), "trace.raw": (22, 0),
    "trace.caller.field": (30, 1), "trace.caller.field.resume": (31, 1), "trace.caller.admini": (30, 2), "trace.caller.admini.resume": (31, 2),
    "trace.script.battle": (32, 0), "trace.actor.update.enter": (40, 0), "trace.actor.update.leave": (41, 0),
    "trace.actor.init.leave": (42, 0), "trace.actor.init.leave.delay0": (42, 1), "trace.actor.init.leave.pending": (42, 2),
    "fixture.hold.queued": (55, 1), "fixture.hold.head": (55, 0), "own.phase.0": (24, 0), "own.phase.14.end": (24, 0),
    "own.main.init": (26, 1), "own.main.update": (26, 0), "own.pkt.enter": (25, 0), "own.pkt.leave": (27, 0), "own.pkt.reg": (28, 0),
}
SITE_REACH.update({f"own.phase.{n}": (24, n) for n in range(1, 15)})
# the capture-only fact broker's sites (p3mod_broker.c: p3m_barrier reach 56.<domain>, p3m_fact reach 57.<site>)
SITE_REACH.update({"facts.tick": (56, 1), "facts.title": (56, 2), "facts.load": (56, 3), "facts.calendar.day": (57, 1),
                   "facts.field.enter": (57, 2), "facts.field.exit": (57, 3)})
RREACH_RE = re.compile(r"^p3mod: rreach (\S+)(.*)$")
REACH_RE = re.compile(r"^p3mod: reach (\S+)(.*)$")


def coverage(paths, table):
    """every site of the table with how often it ran in these logs (the last `reach` line of each log: the counters are cumulative)"""
    total = collections.Counter()
    rtotal = collections.Counter()
    for path in paths:
        # the counters are cumulative and a reach report spans several lines: the largest value of each key is its last
        last, rlast = {}, {}
        for raw in open(path, encoding="utf-8", errors="replace"):
            m = REACH_RE.match(raw.rstrip("\n"))
            if m:
                for kv in m.group(2).split():
                    k, v = kv.split("=")
                    kind, var = k.split(".")
                    last[(int(kind), int(var))] = max(last.get((int(kind), int(var)), 0), int(v))
            m = RREACH_RE.match(raw.rstrip("\n"))
            if m:
                for kv in m.group(2).split():
                    k, v = kv.split("=")
                    rlast[int(k)] = max(rlast.get(int(k), 0), int(v))
        total.update(last)
        rtotal.update(rlast)
    ids = [l.split("\t")[0] for l in open(table, encoding="utf-8") if l.strip() and not l.startswith("#") and l.split("\t")[1] == "site"]
    never = []
    for sid in ids:
        key = SITE_REACH.get(sid)
        n = total.get(key, 0) if key else None
        print(f"  {sid:34s} {('not mapped' if n is None else n)}")
        if not n:
            never.append(sid)
    print(f"modapi_e0a_check: coverage: {len(ids) - len(never)} of {len(ids)} placed sites ran; never ran: {', '.join(never) or 'none'}")
    sites = load_rand_sites(RAND_TABLE)
    ran = {s for s in rtotal if rtotal[s]}
    allsites = [cid * 256 + k for cid, (_, cnt, _) in sites.items() for k in range(1, cnt + 1)]
    byp = collections.Counter(sites[s // 256][2] for s in ran if s // 256 in sites)
    print(f"modapi_e0a_check: draw sites: {len(ran & set(allsites))} of {len(allsites)} ran ({sum(rtotal[s] for s in ran)} marked draws); "
          f"by purpose {dict(sorted(byp.items()))}; unknown ids marked: {sorted(ran - set(allsites)) or 'none'}")
    return never


def same(a, b):
    for p in (a, b):
        _, n = run([p], quiet=True)
        if n:
            print(f"DIFFERENT: {p} is not a valid, non-empty E0a log (run the checker on it alone)")
            return 1
    def events(p):
        return [l.rstrip("\n") for l in open(p, encoding="utf-8", errors="replace") if l.startswith(("p3mod: T ", "p3mod: ev ", "p3mod: dec "))]
    ea, eb = events(a), events(b)
    for i, (x, y) in enumerate(zip(ea, eb)):
        if x != y:
            print(f"DIFFERENT at event {i + 1}:\n  {x}\n  {y}")
            return 1
    if len(ea) != len(eb):
        print(f"DIFFERENT: {len(ea)} vs {len(eb)} events (one is a prefix of the other)")
        return 1
    print(f"SAME: {len(ea)} events")
    return 0


def selftest():
    import tempfile, os
    # sites of config/modapi/rand_sites.tsv: 44 btlOrderRebuild (3 calls), 71 datCalcCalcDamage (3 calls)
    good = """p3mod: package proof.b v1 active (sha256 e2941945f069430a...), provider orpheus.noop v1, owns 0x1, observes 0xf, on 0xf
p3mod: T f=10 b=0 caller 1 12 0 0 amb=0 priv=0
p3mod: ev battle.begin b=1 1=1
p3mod: T f=11 b=1 pkt.reg 5 3 1 who=0 own=4:3 ph=3 pkt=0
p3mod: T f=11 b=1 rand 60 53 0 raw=1 amb=0 priv=0 who=0 up=0 site=11265 p=3 own=3:4 ph=3 pkt=0 n=1
p3mod: T f=12 b=1 adm.reserve 0 1 5 0 amb=0 priv=0
p3mod: T f=12 b=1 state 1 2 1 0 amb=0 priv=0
p3mod: T f=12 b=1 adm.commit 0 1 1 0 amb=0 priv=0
p3mod: T f=13 b=1 results 1 0 1 0 amb=0 priv=0
p3mod: T f=13 b=1 rand 100 21 21 raw=2 amb=0 priv=0 who=1 up=0 site=18179 p=1 own=1:1 ph=4 pkt=0 n=2
p3mod: T f=13 b=1 hit 0 -23 0 5 amb=0 priv=0
p3mod: T f=13 b=1 pkt.create 1 5 -23 0 amb=0 priv=0
p3mod: T f=14 b=1 pkt.apply 1 5 -23 0 amb=0 priv=0
p3mod: T f=14 b=1 rand 3 2 21 raw=1 amb=0 priv=0 who=0 up=0 site=11266 p=3 own=2:5 ph=13 pkt=5 n=3
p3mod: T f=15 b=1 end.count 1 1 0 0 amb=0 priv=0
p3mod: T f=15 b=1 terminal 1 1 0 0 amb=0 priv=0
p3mod: ev battle.end b=1 1=1
"""
    # a finish, the closed root's tail, a held stall of the next head, its admission, then the closed action settles
    good2 = """p3mod: package fx v1 active (sha256 0000000000000000...), provider orpheus.fixture-stall v1, owns 0x2, observes 0xf, on 0x1d
p3mod: ev battle.begin b=1 1=1
p3mod: T f=12 b=1 adm.reserve 0 1 5 0 amb=0 priv=0
p3mod: T f=12 b=1 state 1 2 1 0 amb=0 priv=0
p3mod: T f=12 b=1 adm.commit 0 1 1 0 amb=0 priv=0
p3mod: T f=20 b=1 end.count 1 1 0 0 amb=0 priv=0
p3mod: T f=20 b=1 finish 1 0 0 0 amb=0 priv=0
p3mod: T f=20 b=1 state 1 32 31 0 amb=0 priv=0
p3mod: T f=21 b=1 rand 100 7 21 raw=2 amb=0 priv=0 who=1 up=0 site=18177 p=1 own=1:1 ph=4 pkt=0 n=1
p3mod: T f=45 stall branch=0 id=2 st=1 polls=24 from=21 held=24
p3mod: T f=45 b=1 adm.reserve 0 2 1 1 amb=0 priv=0
p3mod: T f=45 b=1 state 2 2 1 0 amb=0 priv=0
p3mod: T f=45 b=1 adm.commit 0 2 2 0 amb=0 priv=0
p3mod: T f=46 b=1 state 1 1 32 0 amb=0 priv=0
p3mod: T f=50 b=1 end.count 2 1 0 0 amb=0 priv=0
p3mod: T f=50 b=1 terminal 2 1 0 0 amb=0 priv=0
p3mod: ev battle.end b=1 1=1
"""
    readmit = (good2.replace("stall branch=0 id=2", "stall branch=0 id=1").replace("adm.reserve 0 2 1 1", "adm.reserve 0 1 1 1")
               .replace("state 2 2 1 0", "state 1 2 32 0").replace("adm.commit 0 2 2 0", "adm.commit 0 1 2 0")
               .replace("end.count 2 1", "end.count 1 2").replace("terminal 2 1", "terminal 1 1"))
    cases = [("good", good, 0), ("good2 (tail, held stall, settle)", good2, 0), ("empty", "", 1),
             ("hard off (no trace observed)", good.replace("on 0xf", "on 0x3"), 1),
             ("dropped adm.commit", good.replace("p3mod: T f=12 b=1 adm.commit 0 1 1 0 amb=0 priv=0\n", ""), 1),
             ("dropped battle.begin", good.replace("p3mod: ev battle.begin b=1 1=1\n", ""), 1),
             ("dropped battle.end", good.replace("p3mod: ev battle.end b=1 1=1\n", ""), 1),
             ("applied twice", good.replace("p3mod: T f=14 b=1 pkt.apply 1 5 -23 0 amb=0 priv=0\n", "p3mod: T f=14 b=1 pkt.apply 1 5 -23 0 amb=0 priv=0\n" * 2), 1),
             ("no trace lines (only ev)", "\n".join(l for l in good.splitlines() if not l.startswith("p3mod: T ")) + "\n", 1),
             ("a draw at an unknown site (site 0: a datCalcRand call with no row)", good.replace("site=18179", "site=0"), 1),
             ("a draw at a site id the table does not have", good.replace("site=18179", "site=18180"), 1),
             ("a draw in a packet that was never registered", good.replace("p3mod: T f=11 b=1 pkt.reg 5 3 1 who=0 own=4:3 ph=3 pkt=0\n", ""), 1),
             ("a draw missing from the log (ordinal gap)", good.replace("n=3", "n=4"), 1),
             ("draws without consumer identity (old format)", good.replace(" up=0 site=18179 p=1 own=1:1 ph=4 pkt=0 n=2", ""), 1),
             ("held stall, another head admitted (admission order)", good2.replace("stall branch=0 id=2", "stall branch=0 id=3"), 1),
             ("readmitted before its previous root settled (action over)", readmit, 1),
             ("closed root never settles, no terminal", good2.replace("p3mod: T f=50 b=1 terminal 2 1 0 0 amb=0 priv=0\n",
                                                                     "p3mod: T f=50 b=1 finish 2 0 0 0 amb=0 priv=0\np3mod: T f=51 b=1 state 2 1 32 0 amb=0 priv=0\n")
                                                       .replace("p3mod: T f=46 b=1 state 1 1 32 0 amb=0 priv=0\n", ""), 1),
             ("good2 variant: every root settles, no terminal", good2.replace("p3mod: T f=50 b=1 terminal 2 1 0 0 amb=0 priv=0\n",
                                                                     "p3mod: T f=50 b=1 finish 2 0 0 0 amb=0 priv=0\np3mod: T f=51 b=1 state 2 1 32 0 amb=0 priv=0\n"), 0)]
    fails = 0
    with tempfile.TemporaryDirectory() as tmp:
        paths = {}
        for name, text, want in cases:
            path = os.path.join(tmp, name.replace(" ", "_").replace("(", "").replace(")", "") + ".log")
            with open(path, "w", encoding="utf-8") as f:
                f.write(text)
            paths[name] = path
            _, n = run([path], quiet=True)
            if (n > 0) != bool(want):
                print(f"FAIL selftest case {name}: {n} problems")
                fails += 1
        _, n = run([paths["good"]], expect=dict(battles=2), quiet=True)
        if n == 0:
            print("FAIL selftest: --expect battles=2 passed with one battle")
            fails += 1
        import contextlib, io
        with contextlib.redirect_stdout(io.StringIO()):
            if same(paths["empty"], paths["empty"]) == 0:
                print("FAIL selftest: --same accepted two empty logs")
                fails += 1
            if same(paths["good"], paths["good"]) != 0:
                print("FAIL selftest: --same refused two equal good logs")
                fails += 1
    print(f"modapi_e0a_check: selftest {'ok' if not fails else 'FAILED'}")
    return 1 if fails else 0


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("logs", nargs="*")
    ap.add_argument("--json")
    ap.add_argument("--same", action="store_true")
    ap.add_argument("--expect", default="", help="per-log minimums, e.g. battles=2,roots=20,interrupt=1,hits=20,rand=300,packets=20")
    ap.add_argument("--selftest", action="store_true")
    ap.add_argument("--coverage", metavar="SITES_TSV", help="list every site of this table with how often it ran in the logs")
    a = ap.parse_args()
    if a.selftest:
        return selftest()
    if not a.logs:
        ap.error("no log")
    if a.coverage:
        coverage(a.logs, a.coverage)
        return 0
    if a.same:
        return same(*a.logs[:2])
    expect = {k: int(v) for k, v in (kv.split("=") for kv in a.expect.split(",") if kv)}
    rows, bad = run(a.logs, expect)
    if a.json:
        with open(a.json, "w", encoding="utf-8") as f:
            json.dump(rows, f, indent=1)
    return 1 if bad else 0

if __name__ == "__main__":
    sys.exit(main())
