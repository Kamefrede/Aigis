#!/usr/bin/env python3
"""btl_state.py: the running battle of a retail savestate or an Orpheus RAM dump (the units' HP / SP / ailments / buffs, the actions and their states), and a comparer of two of them.

    btl_state.py show IMAGE...                 one block per image
    btl_state.py diff A B [--names=a,b]        the field-level difference of two images' battles (exit 1 when they differ)
    btl_state.py brief IMAGE...                one line per image: action states, party, foes (HP/SP/bad)

Layouts come from fields.json (gen_fields.py: Battle, BtlUnit, BtlAction, DatUnit of the decomp headers); gBtl is at the retail address in the port too. A unit is a BtlUnit (genus 0 party,
1 enemy, 2 persona; charId = the party member id / the enemy id) whose DatUnit holds the numbers the game rules use.
"""
import os, struct, sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import p2s

F = p2s.F
EE = 0x02000000


def ok(a):
    return 0x100000 <= a < EE - 0x40


def units(r):
    """[dict] of every BtlUnit of gBtl->unitLists (genus order, list order) or None when no battle runs"""
    g = r.u32(F.sym("gBtl"))
    if not ok(g):
        return None
    ul = F.field("Battle", "unitLists")["off"]
    o_char, o_gen, o_id, o_dat, o_next = (F.field("BtlUnit", n)["off"] for n in ("charId", "genus", "id", "datUnit", "next"))
    dat = {n: F.field("DatUnit", n) for n in ("flags", "id", "id2", "level", "hp", "sp", "bad", "aiTactic", "buffFlags", "buffClearFlags", "buffLevels", "buffTurns", "passiveTrigger")}
    out = []
    for genus in range(4):
        u, n = r.u32(g + ul + 8 * genus), 0
        while ok(u) and n < 16:
            d = r.u32(u + o_dat)
            rec = {"genus": genus, "idx": n, "charId": r.u16(u + o_char), "uid": r.u32(u + o_id)}
            if ok(d):
                for name, f in dat.items():
                    if f["count"] > 1:
                        rec[name] = r.bytes(d + f["off"], f["size"]).hex()
                    elif f["esize"] == 1:
                        rec[name] = r.u8(d + f["off"])
                    elif f["esize"] == 2:
                        rec[name] = r.u16(d + f["off"])
                    else:
                        rec[name] = r.u32(d + f["off"])
            out.append(rec)
            u = r.u32(u + o_next)
            n += 1
    return out


def actions(r):
    """[(currState, charId of the unit, turnCount)] of the battle's action list"""
    g = r.u32(F.sym("gBtl"))
    if not ok(g):
        return None
    head = r.u32(g + F.field("Battle", "actionList")["off"])
    o_state, o_unit, o_turn, o_next = (F.field("BtlAction", n)["off"] for n in ("currState", "unit", "turnCount", "next"))
    o_char = F.field("BtlUnit", "charId")["off"]
    out, a, n = [], head, 0
    while ok(a) and n < 16:
        un = r.u32(a + o_unit)
        out.append((r.u16(a + o_state), r.u16(un + o_char) if ok(un) else None, r.u32(a + o_turn)))
        a = r.u32(a + o_next)
        n += 1
    return out


def header(r):
    """the battle's own words: flags, scriptFlags, flags2, openingSide, endMode (which side opened: ambush / advantage), the formation selection"""
    g = r.u32(F.sym("gBtl"))
    if not ok(g):
        return None
    out = {}
    for n in ("flags", "scriptFlags", "flags2", "openingSide", "endMode", "formSelected", "aliveEnemyCountAtPlacement", "turnTimerMask"):
        f = F.field("Battle", n)
        out[n] = r.u32(g + f["off"]) if f["size"] == 4 else r.u16(g + f["off"])
    return out


def brief(r):
    us = units(r)
    if us is None:
        return "no battle"
    names = {0: "pc", 1: "ec", 2: "ps"}
    parts = []
    for u in us:
        if u["genus"] == 2:
            continue
        parts.append("%s%d:%s/%s/%s%s" % (names[u["genus"]], u["charId"], u.get("hp"), u.get("sp"), hex(u.get("bad", 0)), "/b" + hex(u["buffFlags"]) if u.get("buffFlags") else ""))
    return "actions %s | %s" % ([a[0] for a in actions(r)], " ".join(parts))


def show(r):
    us = units(r)
    if us is None:
        print("no battle")
        return
    print("battle:", " ".join("%s=%s" % (k, hex(v)) for k, v in header(r).items()))
    print("actions (state, unit charId, turnCount):", actions(r))
    for u in us:
        print(" ", " ".join("%s=%s" % (k, hex(v) if isinstance(v, int) and k in ("bad", "buffFlags", "buffClearFlags", "flags", "uid") else v) for k, v in u.items()))


def diff(ra, rb, na="A", nb="B"):
    ua, ub = units(ra), units(rb)
    lines = []
    if ua is None or ub is None:
        return ["battle: %s %s" % (na, "none" if ua is None else "running") + " / %s %s" % (nb, "none" if ub is None else "running")] if (ua is None) != (ub is None) else []
    ka = {(u["genus"], u["idx"]): u for u in ua}
    kb = {(u["genus"], u["idx"]): u for u in ub}
    for k in sorted(set(ka) | set(kb)):
        a, b = ka.get(k), kb.get(k)
        if a is None or b is None:
            lines.append("unit genus %d #%d only in %s" % (k[0], k[1], na if b is None else nb))
            continue
        for f in a:
            if f != "uid" and a[f] != b.get(f):
                lines.append("genus %d #%d (charId %d / %d) %s: %s %s | %s %s" % (k[0], k[1], a["charId"], b["charId"], f, na, a[f], nb, b.get(f)))
    ha, hb = header(ra), header(rb)
    for k in ha:
        if ha[k] != hb[k]:
            lines.append("battle.%s: %s %s | %s %s" % (k, na, hex(ha[k]), nb, hex(hb[k])))
    sa, sb = actions(ra), actions(rb)
    # state 32 (BtlAction idle-weapon animation: a random 120-359 frame timer, `action->idleWeaponAnimTimer`) is a standby state that fires when the timer runs out: compared as state 1
    norm = lambda l: [1 if x[0] == 32 else x[0] for x in l]
    if norm(sa) != norm(sb):
        lines.append("action states: %s %s | %s %s" % (na, [x[0] for x in sa], nb, [x[0] for x in sb]))
    return lines


def main():
    a = sys.argv[1:]
    if len(a) < 2 or a[0] not in ("show", "diff", "brief"):
        print(__doc__)
        return 2
    cmd, rest = a[0], a[1:]
    names = ("A", "B")
    for x in list(rest):
        if x.startswith("--names="):
            names = tuple(x[8:].split(","))
            rest.remove(x)
    if cmd == "diff":
        ls = diff(p2s.Ram.load(rest[0]), p2s.Ram.load(rest[1]), *names)
        print("\n".join(ls) if ls else "battle states equal")
        return 1 if ls else 0
    for p in rest:
        r = p2s.Ram.load(p)
        if cmd == "brief":
            print(os.path.basename(p), brief(r))
        else:
            print(os.path.basename(p))
            show(r)
    return 0


if __name__ == "__main__":
    sys.exit(main())
