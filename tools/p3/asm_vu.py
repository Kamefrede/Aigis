#!/usr/bin/env python3
"""Inline R5900 VU0 macro-mode / MMI asm statements of the Persona 3 decomp -> C on the VU0 model (include/p4pc/vu0.h).

tools/p3_mirror.py shim_asm used to replace every GNU asm statement by P3_ASM_UNSUPPORTED() (a trap), so every function holding one was cut down to a
trap: the effect system (mdlEffect.c: 435 statements), the effect VU helpers (effect_vu0_internal.h), the battle formation and the shadow code. Those
statements are a small closed set -- the VU0 COP2 operations (vadd/vsub/vmul/vmadd/vmsub/vopmula/vmove/vitof0/vftoi0/vsqrt/vrsqrt, lqc2/sqc2, qmtc2/qmfc2/cfc2) that
work on one shared register file, a few MMI packs (ppach/ppacb/pextlb/pextlh/pextuw/pcpyld/pexew/prot3w) and the odd lw/sw/lui/addiu/mfc1/mtc1 -- so they run
on `p4pc_vu0`, the model Izanagi uses for Persona 4's VU0 code (include/p4pc/vu0.h: the same register file, EE rounding, VU clamping).

translate(body) takes the text between the parentheses of `asm volatile ( ... )` and returns one C statement (a `do { } while (0)` block on a single line, so that
it also sits inside a #define body), or None when the statement holds anything outside that set (the caller then keeps P3_ASM_UNSUPPORTED()).

Operands: "r"/"f" inputs are evaluated once into 128-bit locals (the EE's general registers are 128 bits wide: qmtc2 moves all of them), "=r"/"=f"/"+r" outputs are
written back with their own size, "m" operands are lvalues whose address is the memory operand (`%k`, or `off(%k)` with an "r" base, or a bare C identifier as in
`sw $2, packedSlot`), `$2`..`$5` are scratch 128-bit registers local to the statement, `$zero` is zero. Clobber lists are ignored: the register file is global.
"""
import re

X, Y, Z, W = 8, 4, 2, 1
LANE = {"x": 0, "y": 1, "z": 2, "w": 3}
VU_ACC = 32

STR = re.compile(r'"((?:[^"\\]|\\.)*)"')
VFREG = re.compile(r"^\$?vf(\d+)([xyzw]?)$")
GPREG = re.compile(r"^\$(\d+)$")
VI = re.compile(r"^\$?vi(\d+)$")
OPERAND = re.compile(r"^%(\d+)$")
MEMBASE = re.compile(r"^(-?\d+|0x[0-9A-Fa-f]+)?\((.+)\)$")
VUOP = re.compile(r"^v(add|sub|mul|madd|msub|max|min)(a?)([xyzwqi]?)(?:\.([xyzw]+))?$")
SKIP_MNEMONICS = {"nop", "sync", "sync.l", "sync.p", "vwaitq", ".set"}


class Unsupported(Exception):
    pass


def split_top(text, sep):
    """split on `sep` outside strings and parentheses"""
    out, depth, quote, cur = [], 0, None, []
    i = 0
    while i < len(text):
        c = text[i]
        if quote:
            cur.append(c)
            if c == "\\" and i + 1 < len(text):
                i += 1
                cur.append(text[i])
            elif c == quote:
                quote = None
        elif c in "\"'":
            quote = c
            cur.append(c)
        elif c in "([{":
            depth += 1
            cur.append(c)
        elif c in ")]}":
            depth -= 1
            cur.append(c)
        elif c == sep and depth == 0:
            out.append("".join(cur))
            cur = []
        else:
            cur.append(c)
        i += 1
    out.append("".join(cur))
    return out


def unescape(s):
    return s.replace("\\n", "\n").replace("\\t", " ").replace('\\"', '"').replace("\\\\", "\\")


def parse_operands(section):
    """'"=r"(x), "m"(y)' -> [(constraint, expr)]"""
    ops = []
    section = section.strip()
    if not section:
        return ops
    for item in split_top(section, ","):
        item = item.strip()
        m = re.match(r'^(?:\[\w+\]\s*)?"([^"]*)"\s*\((.*)\)$', item, re.S)
        if not m:
            raise Unsupported("operand " + item)
        ops.append((m.group(1), m.group(2).strip()))
    return ops


def parse_body(body):
    sections = split_top(body, ":")
    if not sections:
        raise Unsupported("empty")
    tmpl = "".join(unescape(s) for s in STR.findall(sections[0]))
    if STR.sub("", sections[0]).strip():
        raise Unsupported("template is not a string literal")
    outs = parse_operands(sections[1]) if len(sections) > 1 else []
    ins = parse_operands(sections[2]) if len(sections) > 2 else []
    return tmpl, outs, ins


class Emit:
    def __init__(self, outs, ins):
        self.ops = outs + ins  # operand k = outs[k] for k < len(outs), then the inputs
        self.nouts = len(outs)
        self.gprs = set()
        self.code = []

    # ---- registers
    def vf(self, tok):
        m = VFREG.match(tok.strip())
        if not m:
            raise Unsupported("vf " + tok)
        return int(m.group(1)), (LANE[m.group(2)] if m.group(2) else None)

    def gpr(self, tok):
        tok = tok.strip()
        if tok in ("$zero", "$0"):
            return "_p3z"
        m = GPREG.match(tok)
        if m:
            self.gprs.add(int(m.group(1)))
            return "_p3g%s" % m.group(1)
        m = OPERAND.match(tok)
        if m:
            k = int(m.group(1))
            if k >= len(self.ops) or self.ops[k][0].strip("=+&")[:1] not in ("r", "f"):
                raise Unsupported("gpr operand " + tok)
            return "_p3o%d" % k
        raise Unsupported("gpr " + tok)

    def addr(self, tok):
        """memory operand -> C expression of type uint8_t *"""
        tok = tok.strip()
        m = OPERAND.match(tok)
        if m:
            k = int(m.group(1))
            if k >= len(self.ops) or "m" not in self.ops[k][0]:
                raise Unsupported("mem operand " + tok)
            return "(uint8_t *)_p3m%d" % k
        m = MEMBASE.match(tok)
        if m:
            off = int(m.group(1), 0) if m.group(1) else 0
            base = m.group(2).strip()
            mo = OPERAND.match(base)
            if mo and int(mo.group(1)) < len(self.ops) and "m" in self.ops[int(mo.group(1))][0]:
                # `0(%k)` on a memory operand (MWCC prints the operand's own address): the object's address plus the offset
                return "((uint8_t *)_p3m%s + %d)" % (mo.group(1), off)
            if re.fullmatch(r"[A-Za-z_]\w*", base):
                # a C variable named where a register is expected (MWCC's C-local operand): its pointer value is the base
                return "((uint8_t *)(uintptr_t)(%s) + %d)" % (base, off)
            return "(uint8_t *)(uintptr_t)(uint32_t)(%s.w[0] + %d)" % (self.gpr(base), off)
        if re.fullmatch(r"[A-Za-z_]\w*", tok):
            return "(uint8_t *)&%s" % tok
        raise Unsupported("addr " + tok)

    # ---- instructions
    def line(self, text):
        text = text.split("#")[0].strip()
        if not text:
            return
        parts = text.split(None, 1)
        mn = parts[0]
        args = [a.strip() for a in split_top(parts[1], ",")] if len(parts) > 1 else []
        if mn in SKIP_MNEMONICS:
            return
        c = self.code
        if mn == "lw":
            c.append("p3a_lw(&%s, %s);" % (self.gpr(args[0]), self.addr(args[1])))
        elif mn == "sw":
            c.append("p3a_sw(&%s, %s);" % (self.gpr(args[0]), self.addr(args[1])))
        elif mn == "lq":
            c.append("p3a_lq(&%s, %s);" % (self.gpr(args[0]), self.addr(args[1])))
        elif mn == "sq":
            c.append("p3a_sq(&%s, %s);" % (self.gpr(args[0]), self.addr(args[1])))
        elif mn == "lui":
            c.append("p3a_li(&%s, (uint32_t)(%s) << 16);" % (self.gpr(args[0]), args[1]))
        elif mn == "addiu":
            c.append("p3a_addiu(&%s, &%s, %s);" % (self.gpr(args[0]), self.gpr(args[1]), args[2]))
        elif mn in ("mfc1", "mtc1"):
            if mn == "mtc1" and args[1] in ("$f0",):
                return  # a dead copy into $f0 (the macros leave the FPU register unused)
            if args[1].startswith("$f") or args[1].startswith("f"):
                raise Unsupported("fpr " + args[1])
            # the float operand is held as a 128-bit local whose lane 0 is the float's bits: mfc1/mtc1 are moves of lane 0
            if mn == "mfc1":
                c.append("p3a_mov32(&%s, &%s);" % (self.gpr(args[0]), self.gpr(args[1])))
            else:
                c.append("p3a_mov32(&%s, &%s);" % (self.gpr(args[1]), self.gpr(args[0])))
        elif mn in ("qmtc2", "qmtc2.ni"):
            r, _ = self.vf(args[1])
            c.append("p4_vu0_qmtc2(%d, &%s);" % (r, self.gpr(args[0])))
        elif mn in ("qmfc2", "qmfc2.ni"):
            r, _ = self.vf(args[1])
            c.append("p4_vu0_qmfc2(&%s, %d);" % (self.gpr(args[0]), r))
        elif mn in ("cfc2", "cfc2.ni"):
            m = VI.match(args[1])
            if not m:
                raise Unsupported("cfc2 " + args[1])
            c.append("p3a_cfc2(&%s, %s);" % (self.gpr(args[0]), m.group(1)))
        elif mn == "lqc2":
            r, _ = self.vf(args[0])
            c.append("p4_vu0_lqc2(%d, %s);" % (r, self.addr(args[1])))
        elif mn == "sqc2":
            r, _ = self.vf(args[0])
            c.append("p4_vu0_sqc2(%s, %d);" % (self.addr(args[1]), r))
        elif mn in ("ppach", "ppacb", "pextlb", "pextlh", "pextuw", "pcpyld"):
            d, s, t = (self.gpr(a) for a in args)
            c.append("%s = p3a_%s(%s, %s);" % (d, mn, s, t))
        elif mn in ("pexew", "prot3w"):
            d, t = (self.gpr(a) for a in args)
            c.append("%s = p3a_%s(%s);" % (d, mn, t))
        elif mn == "vmove.xyzw" or mn.startswith("vmove."):
            (fd, _), (fs, _) = self.vf(args[0]), self.vf(args[1])
            c.append("p4_vu0_move(%d, %d, %d);" % (fd, self.mask(mn), fs))
        elif mn.startswith(("vitof0.", "vftoi0.")):
            (fd, _), (fs, _) = self.vf(args[0]), self.vf(args[1])
            c.append("p4_vu0_%s(%d, %d, %d);" % ("itof" if mn.startswith("vitof0") else "ftoi", fd, self.mask(mn), fs))
        elif mn == "vsqrt":
            ft, bc = self.vf(args[1])
            c.append("p4_vu0_sqrt(%d, %d);" % (ft, 0 if bc is None else bc))
        elif mn == "vrsqrt":
            (fs, fbc), (ft, tbc) = self.vf(args[1]), self.vf(args[2])
            c.append("p4_vu0_rsqrt(%d, %d, %d, %d);" % (fs, 0 if fbc is None else fbc, ft, 0 if tbc is None else tbc))
        elif mn == "vopmula.xyz":
            (fs, _), (ft, _) = self.vf(args[1]), self.vf(args[2])
            c.append("p4_vu0_opmula(%d, %d);" % (fs, ft))
        elif mn == "vopmsub.xyz":
            (fd, _), (fs, _), (ft, _) = self.vf(args[0]), self.vf(args[1]), self.vf(args[2])
            c.append("p4_vu0_opmsub(%d, %d, %d);" % (fd, fs, ft))
        else:
            m = VUOP.match(mn)
            if not m or m.group(1) in ("max", "min"):
                raise Unsupported("mnemonic " + mn)
            op, acc, bcl, dest = m.group(1), m.group(2), m.group(3), m.group(4)
            if dest is None:
                raise Unsupported("no dest " + mn)
            mask = self.mask(mn)
            if acc:
                if args[0].strip() not in ("$ACC", "ACC"):
                    raise Unsupported("acc dest " + args[0])
                fd = VU_ACC
            else:
                fd, _ = self.vf(args[0])
            (fs, _) = self.vf(args[1])
            if bcl == "q":
                if op != "mul" or acc:
                    raise Unsupported("q form " + mn)
                if args[2].strip() not in ("$Q", "Q"):
                    raise Unsupported("q operand " + args[2])
                c.append("p4_vu0_mulq(%d, %d, %d);" % (fd, mask, fs))
                return
            if bcl == "i":
                raise Unsupported("i form " + mn)
            ft, tbc = self.vf(args[2])
            bc = LANE[bcl] if bcl else None
            if bc is None and tbc is not None:
                raise Unsupported("field on a plain operand " + text)
            if bc is not None and tbc is not None and tbc != bc:
                raise Unsupported("broadcast mismatch " + text)
            c.append("p4_vu0_%s(%d, %d, %d, %d, %s);" % (op, fd, mask, fs, ft, "P4_VU_NOBC" if bc is None else bc))

    def mask(self, mn):
        d = mn.split(".", 1)[1]
        v = 0
        for ch in d:
            v |= {"x": X, "y": Y, "z": Z, "w": W}[ch]
        return v


def translate(body):
    try:
        tmpl, outs, ins = parse_body(body)
        em = Emit(outs, ins)
        lines = [l for l in re.split(r"[\n]", tmpl)]
        for ln in lines:
            for piece in ln.split(";"):
                em.line(piece)
    except (Unsupported, IndexError, ValueError):
        return None
    ops = em.ops
    pre, post = [], []
    for k, (cons, expr) in enumerate(ops):
        kind = cons.replace("=", "").replace("+", "").replace("&", "")
        if kind == "m":
            pre.append("uintptr_t _p3m%d = (uintptr_t)&(%s);" % (k, expr))
        elif kind in ("r", "f"):
            is_out = cons.startswith("=") or cons.startswith("+")
            if cons.startswith("="):
                pre.append("P4Mmi128 _p3o%d; __builtin_memset(&_p3o%d, 0, sizeof _p3o%d);" % (k, k, k))
            elif kind == "f":
                pre.append("float _p3t%d = (float)(%s); P4Mmi128 _p3o%d; __builtin_memset(&_p3o%d, 0, sizeof _p3o%d); p3a_set_bits(&_p3o%d, &_p3t%d, sizeof _p3t%d);" % (k, expr, k, k, k, k, k, k))
            else:
                pre.append("__typeof__(0 ? (%s) : (%s)) _p3t%d = (%s); P4Mmi128 _p3o%d; __builtin_memset(&_p3o%d, 0, sizeof _p3o%d); "
                           "p3a_set_operand(&_p3o%d, &_p3t%d, sizeof _p3t%d, __builtin_classify_type(_p3t%d) == 5);" % (expr, expr, k, expr, k, k, k, k, k, k, k))
            if is_out:
                post.append("p3a_get_operand(&(%s), sizeof(%s), &_p3o%d, __builtin_classify_type(%s) == 5);" % (expr, expr, k, expr))
        else:
            return None
    decl = "".join("P4Mmi128 _p3g%d; __builtin_memset(&_p3g%d, 0, sizeof _p3g%d); " % (n, n, n) for n in sorted(em.gprs))
    stmt = "do { P4Mmi128 _p3z; __builtin_memset(&_p3z, 0, sizeof _p3z); %s%s%s%s } while (0)" % (decl, " ".join(pre), " ".join(em.code), " ".join(post))
    return stmt.replace("\n", " ")
