#!/usr/bin/env python3
"""Compiler launcher for the decomp mirror: the EE's add, subtract, divide and square root (docs/porting.md, "EE float mode").

    ee_float_cc.py [--modes=div,sqrt,addhw] <clang> <args...> -c file.c -o file.o

The game's float code runs with MXCSR round-toward-zero (include/p4pc/hostmath.h), which is right for multiplication but not for the other four operations: the
golden traces (retail code run in PCSX2, tools/mipsdiff/replay_notes.md) show add.s/sub.s as a guard-bit truncating adder and div.s/sqrt.s rounded to nearest, with
x / 0 and sqrt of a negative number defined. The launcher compiles the unit to unoptimised LLVM IR (the type information a source-level rewrite would need), rewrites
exactly those operations, and compiles the IR to the object file with the same flags:

  fadd / fsub float   -> call p4pc_ee_add / p4pc_ee_sub        (include/p4pc/eefloat.h, src/platform/ee_float.c)    mode `add`
                      -> the host adder inline, see addhw_ir        (x86-64, i386 / i686, AArch64 and ARM with VFP; any other target keeps the call)    mode `addhw`
                      -> the same with every sum checked against the integer adder (src/platform/ee_float.c p4pc_ee_add_verify)    mode `addhwchk`
  fdiv float          -> call p4pc_ee_div                                                                           mode `div`
                      -> the host divider inline in double precision and rounded to nearest there, see DIVNEAR_IR (the P4_EE_FLOAT=OFF builds)    mode `divnear`
  sqrtf(x), llvm.sqrt.f32 -> call p4pc_ee_sqrt                                                                      mode `sqrt`
                      -> the host root inline in double precision and rounded to nearest there, see SQRTNEAR_IR (the P4_EE_FLOAT=OFF builds)    mode `sqrtnear`

The helpers are pure (readnone) so the optimiser can still schedule and combine them. madd.s / msub.s were measured as fused single truncations too and match fewer
golden calls than a plain multiply followed by the add (six functions lose 35 cases, one gains 1), so they are not rewritten beyond their add.
P4_EE_FLOAT_REPORT=<file> appends one "unit function div sqrt add" line per function with something rewritten (tools/ee_float_sites.py compares that with the retail
div.s/sqrt.s counts).

Builds made by tools/p3/local/lbuild.sh (docs/p3/LOCAL-RUN.md) set two more things, both harmless when absent:
  P3W_CC_MAP / P3W_CC_CWD  the compile runs through canonical paths (tools/p3/local/lcc.py, whose functions are repeated here): every argument, and the options of this launcher,
                           have the real source tree and build directory replaced by the canonical ones, the compile runs in the canonical build directory, and the dependency
                           file is rewritten to the real paths afterwards. The same sources then compile to the same object, and hash the same, whichever worktree builds them.
  P3W_CCACHE=<ccache>      the whole compile of a unit (the optional printf rewrite, the IR rewrite and the optimised back end) is one ccache entry: this process runs
                           `ccache <clang> <args>` with CCACHE_PREFIX naming itself, so ccache hashes the real compiler, the arguments and the preprocessed unit, and only on a
                           miss runs this script again (P3W_EE_INNER=1, the options in P3W_EE_OPTS) to compile. The files that decide the output (this script, build_cache.py,
                           gen_port.py, port64/gptr_rewrite.py, port64/printf_rewrite.py: CCACHE_EXTRAFILES) and the options (CCACHE_NAMESPACE) are part of the hash.
Without P3W_CCACHE a `ccache` on PATH still caches the front end alone (the CI images); with it that is off (a hard-linked .ll would be rewritten in place).
"""
import hashlib
import math
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import build_cache

# options of the original command that the IR compile does not need (they only matter to the front end)
DROP_WITH_ARG = {"-I", "-include", "-isystem", "-MF", "-MT", "-MQ", "-o", "-Xclang", "-iquote", "-idirafter", "-imacros", "-x"}
DROP_PREFIX = ("-I", "-D", "-std=", "-MD", "-MMD", "-isystem", "-include", "-iquote", "-x")

NAME = r"%[\w.$-]+"
FLAGS = r"(?:(?:fast|nnan|ninf|nsz|arcp|contract|afn|reassoc) )*"
TAIL = r"((?:, !\w+ !\d+)*)\s*$"   # trailing metadata attachments (!dbg with -g)
RE_FDIV = re.compile(rf"^(\s*)({NAME}) = fdiv {FLAGS}float ([^\s,]+), ([^\s,]+){TAIL}")
RE_FADD = re.compile(rf"^(\s*)({NAME}) = fadd {FLAGS}float ([^\s,]+), ([^\s,]+){TAIL}")
RE_FSUB = re.compile(rf"^(\s*)({NAME}) = fsub {FLAGS}float ([^\s,]+), ([^\s,]+){TAIL}")
RE_SQRT = re.compile(rf"^(\s*)({NAME}) = (?:tail )?call (?:[\w()]+ )*float @(?:llvm\.sqrt\.f32|sqrtf)\(float (?:[a-z]+(?:\([^)]*\))? )*([^\s,)]+)\)(?: #\d+)?{TAIL}")
RE_DEFINE = re.compile(r"^define .* @(\"[^\"]+\"|[\w.$-]+)\(")

# Mode `addhw`: the EE adder as the host's own add instruction in the EE float mode (round toward zero, flush to zero), inlined at every site, no call and no run-time
# switch (src/platform/ee_float.c, include/p4pc/eefloat.h). Every target that has the host adder in that mode gets it: x86-64, i386 / i686 (SSE: the mirror is built with
# -mfpmath=sse), AArch64 and 32-bit ARM with VFP (prepared: no ARM target is built or run yet; hostmath.h has no FPSCR mode for it).
#
# The sequence has two ways to the sum, and one check of the sum. Where the target says so (`sign_test`, below) a sign test (one xor and a branch) chooses the way:
#
#   (sign test: xor of the two bit patterns, a branch on its sign bit.) With it, the two ways are:
#   equal signs   the host adder is the EE adder, as it is (the dropped bits of the smaller operand lie below the truncation point of the sum: the round-toward-zero sum
#                 of two operands of one sign is the guard-bit adder's), so the operands are added as they are. 58-67% of the adds of the bench scenes
#                 (docs/p3/OVERHEAD-PLAN.md section 3) are this way.
#   opposite signs   The EE adder keeps one guard bit below the larger operand's last place and drops the smaller operand's bits below it; the host adder, under round
#                 toward zero, truncates the exact sum. The two differ only when the exponents are two or more apart (one apart: no bit is dropped). So the smaller operand's
#                 low bits are cleared first (the sum of the larger operand and the cleared one is representable in 26 bits, whose truncation is the EE's) and the hardware
#                 adds. The clearing mask depends on the exponent difference only, so one table (p4pc_ee_addmask: 1022 words, the first 511 the first operand's mask and the
#                 next 511 the second's, both indexed by the difference d = first - second exponent field, so there is one index and no arithmetic on it) gives the mask
#                 of each operand (all ones when the exponent is not two or more below the other's), and the way has no branch on the data: the two exponents move to the
#                 integer unit, the masks are loaded straight into float registers (x86, AArch64: ANDed there, the operands never leave the float unit; 32-bit ARM: ANDed in
#                 the integer unit), a mask of zero (difference 25 or more) clears the sign too (the larger operand plus a zero of either sign is the larger operand).
#                 Without it every pair takes the masked way, which is exact for equal signs as well (the masks only clear bits the EE drops).
#                 Whether the test pays was measured on x86 (docs/p3/OVERHEAD-PLAN.md "Status of rows 1 and 2": perf on the bench scenes, Zen 5): it does not; the masked way
#                 is about as many instructions as the test plus the plain add, and the data-dependent branch costs cycles. So the `vec` targets (x86, AArch64: the masked way
#                 stays in the float unit) go without it, the `gpr` target (32-bit ARM: every mask goes through the integer unit, in-order cores, not measured) keeps it. The
#                 modes `addhws` (always test) and `addhwm` (never) force either; `addhwchk` adds the check of every sum and follows the same choice.
#   the check     An exponent-255 operand (the EE reads it as +-FLT_MAX; the host adds it to an Inf or a NaN) is the one pair the hardware does not add as the EE does,
#                 and it shows in the sum: round toward zero never overflows to an Inf, so a sum whose exponent field is 255 can only come from an exponent-255 operand (equal
#                 signs: Inf or NaN plus anything; opposite signs: the exponent-255 operand is never the one whose bits are cleared, so Inf or NaN stays), and every such pair gives
#                 one. That sum takes p4pc_ee_add_slow_bits (src/platform/ee_float.c), the integer adder, on the original operands (the cleared ones are not the EE's
#                 operands when the other one is an exponent-255 value: the EE reads it as exponent 254). One test and one cold block for both ways.
#
# The operands go through an empty asm so that the optimiser cannot fold the add of two constants with the round-to-nearest rules it assumes (the EE mode is a run-time
# state), nor `x - 0.0` to `x` (which keeps a denormal x the hardware flushes); an operand that is a literal still gives the optimiser its exponent. The slow call takes and
# returns the operands' bits in integer registers (preserve_all where the target has it, so that call sites keep their registers; on 32-bit x86 an asm call to a thunk that
# saves the float registers). Needs typed-pointer-free IR (LLVM 15 and later) and the EE mode on every thread that runs the code. A target not listed in ADDHW_TARGETS keeps the call to p4pc_ee_add.
# tools/p3/tests/ee_add_inline_test.c (the launcher-compiled adders against p4pc_ee_add_bits, hundreds of millions of operand pairs per target) and the addhwchk mode (every
# sum of a whole route against the integer adder) guard it; tools/p3/tests/ee_libm_p3_test.c compiles the libm cores through this launcher and hashes their results.
#
# arch -> (the asm register class of a float, how the mask meets the operand, the pointer width, the slow call: a convention keyword, or `thunk` = 32-bit x86, where no
# convention keeps the float registers: the call is an inline asm that clobbers eax only, to p4pc_ee_add_slow_thunk (src/platform/ee_float.c), which saves xmm0-xmm7)
ADDHW_TARGETS = {
    "x86_64": ("x", "vec", 64, "preserve_allcc "),
    "i386": ("x", "vec", 32, "thunk"), "i486": ("x", "vec", 32, "thunk"), "i586": ("x", "vec", 32, "thunk"), "i686": ("x", "vec", 32, "thunk"),
    "aarch64": ("w", "vec", 64, "preserve_allcc "), "arm64": ("w", "vec", 64, "preserve_allcc "),
    "arm": ("t", "gpr", 32, ""),   # and every other little-endian arm* / thumb* arch name (addhw_constraint)
}
ADDHW_TABLE = 1022
ARM_VFP = ("+vfp2", "+vfp2sp", "+vfp3", "+vfp3d16", "+vfp3d16sp", "+vfp3sp", "+vfp4", "+vfp4d16", "+vfp4d16sp", "+vfp4sp", "+fp-armv8", "+fp-armv8d16", "+fp-armv8d16sp", "+fp-armv8sp", "+neon")
EXP255 = 0x7F800000


def addhw_ir(target, dbg=None, check=False, sign_test=True, symbol_prefix=""):
    """The two inline adders: add and sub differ in the last operation, in which sign relation takes the plain way and in the sign the slow call passes. `target` =
    ADDHW_TARGETS' row of the module. `dbg` = (the first free metadata id, the DICompileUnit's id, its DIFile's id) when the module has debug info: each adder then
    is a DISubprogram of its own with every instruction located in it, so that a profiler and the P4PC_FPTRAP report name the inlined frame (p4pc_ee_add_inl, matched by
    config/fptrap_expected.json), not the guest function it was inlined into."""
    cls, flavour, bits, cc = target
    ity = "i64" if bits == 64 else "i32"
    thunk = cc == "thunk"
    if thunk:
        cc = ""
    thunk_symbol = symbol_prefix + "p4pc_ee_add_slow_thunk"     # named in the asm text, not passed as an operand: an `i` operand is no constant under -fPIC
    out = []
    for name, op in (("add", "fadd"), ("sub", "fsub")):
        # check build (mode addhwchk): every sum is compared with the integer adder (p4pc_ee_add_verify) before it is returned
        negate = "  %nb2 = fneg float %b\n" if check and name == "sub" else ""
        verify = f"  call void @p4pc_ee_add_verify(float %a, float {'%nb2' if name == 'sub' else '%b'}, float %r)\n" if check else ""
        # the slow call gets the bits of a and of the operand the EE adds (b, or -b)
        yy = "  %yy = xor i32 %y, -2147483648\n" if name == "sub" else ""
        yarg = "%yy" if name == "sub" else "%y"
        # `plain` is taken when the stored signs are equal for add, different for sub (the EE adds a and -b)
        plain_when = "false" if name == "add" else "true"
        branch = "  br i1 %opp, label %masked, label %plain" if name == "add" else "  br i1 %opp, label %plain, label %masked"
        if thunk:
            slowcall = 'call i32 asm sideeffect "call ' + thunk_symbol + '", "={{eax}},{{ecx}},{{edx}},~{{dirflag}},~{{fpsr}},~{{flags}}"(i32 %x, i32 {yarg})'
        else:
            slowcall = f"call {cc}i32 @p4pc_ee_add_slow_bits(i32 %x, i32 {{yarg}})"
        dx = "%dx" if bits == 64 else "%d"
        dx_def = "  %dx = sext i32 %d to i64\n" if bits == 64 else ""
        if flavour == "vec":
            # the masks go straight into float registers and are ANDed there
            mask_ops = """  %mav = insertelement <4 x i32> zeroinitializer, i32 %ma, i32 0
  %mbv = insertelement <4 x i32> zeroinitializer, i32 %mb, i32 0
  %av = insertelement <4 x float> zeroinitializer, float %a, i32 0
  %bv = insertelement <4 x float> zeroinitializer, float %b, i32 0
  %avi = bitcast <4 x float> %av to <4 x i32>
  %bvi = bitcast <4 x float> %bv to <4 x i32>
  %cai = and <4 x i32> %avi, %mav
  %cbi = and <4 x i32> %bvi, %mbv
  %caf = bitcast <4 x i32> %cai to <4 x float>
  %cbf = bitcast <4 x i32> %cbi to <4 x float>
  %ca0 = extractelement <4 x float> %caf, i32 0
  %cb0 = extractelement <4 x float> %cbf, i32 0
"""
        else:
            # no vector unit assumed: the operands' bits are in integer registers already (the sign test), AND there
            mask_ops = """  %cai = and i32 %x, %ma
  %cbi = and i32 %y, %mb
  %ca0 = bitcast i32 %cai to float
  %cb0 = bitcast i32 %cbi to float
"""
        if not sign_test:
            # every pair takes the masked way, which is exact for either sign relation (the default where the masked way is cheap, see the header)
            entry_branch = "  br label %masked\n"
        else:
            entry_branch = f"""  %sg = xor i32 %x, %y
  %opp0 = icmp slt i32 %sg, 0
  %opp = call i1 @llvm.expect.with.probability.i1(i1 %opp0, i1 {plain_when}, double 0.6)
{branch}
"""
        out.append(f"""
define internal float @p4pc_ee_{name}_inl(float %a, float %b) alwaysinline nounwind willreturn {{
entry:
  %x = bitcast float %a to i32
  %y = bitcast float %b to i32
{entry_branch}
plain:
  %pa = call float asm "", "={cls},0"(float %a)
  %pb = call float asm "", "={cls},0"(float %b)
  %pr = {op} float %pa, %pb
  br label %merge

masked:
  %xe = and i32 %x, {EXP255}
  %ye = and i32 %y, {EXP255}
  %dd = sub i32 %xe, %ye
  %d = ashr i32 %dd, 23
{dx_def}  %ja = add {ity} {dx}, 255
  %jb = add {ity} {dx}, 766
  %pa2 = getelementptr inbounds [{ADDHW_TABLE} x i32], ptr @p4pc_ee_addmask, {ity} 0, {ity} %ja
  %pb2 = getelementptr inbounds [{ADDHW_TABLE} x i32], ptr @p4pc_ee_addmask, {ity} 0, {ity} %jb
  %ma = load i32, ptr %pa2, align 4
  %mb = load i32, ptr %pb2, align 4
{mask_ops}  %ca = call float asm "", "={cls},0"(float %ca0)
  %cb = call float asm "", "={cls},0"(float %cb0)
  %mr = {op} float %ca, %cb
  br label %merge

merge:
  %r = phi float [ %pr, %plain ], [ %mr, %masked ]
  %ri = bitcast float %r to i32
  %re = and i32 %ri, {EXP255}
  %big = icmp eq i32 %re, {EXP255}
  %cold = call i1 @llvm.expect.i1(i1 %big, i1 false)
  br i1 %cold, label %slow, label %done

slow:
{yy}  %sb = {slowcall.format(yarg=yarg)}
  %sf = bitcast i32 %sb to float
  ret float %sf

done:
{negate}{verify}  ret float %r
}}
""")
    out.append(f"""
@p4pc_ee_addmask = external hidden constant [{ADDHW_TABLE} x i32], align 4
declare i1 @llvm.expect.i1(i1, i1)
declare i1 @llvm.expect.with.probability.i1(i1, i1, double)
""" + ("" if thunk else f"declare {cc}i32 @p4pc_ee_add_slow_bits(i32, i32) nounwind readnone willreturn\n") + ("declare void @p4pc_ee_add_verify(float, float, float)\n" if check else ""))
    text = "".join(out)
    return addhw_decorate(text, dbg) if dbg else text


def addhw_decorate(text, dbg):
    """Debug locations for the inline adders (see addhw_ir). Metadata ids: sp, loc for each adder, then the shared subroutine type."""
    first, cu, file = dbg
    typ = first + 4
    out = []
    meta = []
    n = 0
    sp = loc = 0
    for line in text.splitlines(keepends=True):
        m = re.match(r"define internal float @(p4pc_ee_(?:add|sub)_inl)\(", line)
        if m:
            sp, loc = first + 2 * n, first + 2 * n + 1
            n += 1
            line = line.replace(" {", f" !dbg !{sp} {{")
            meta.append(f"!{sp} = distinct !DISubprogram(name: {chr(34)}{m.group(1)}{chr(34)}, scope: !{file}, file: !{file}, line: 1, type: !{typ}, scopeLine: 1, spFlags: DISPFlagDefinition, unit: !{cu})")
            meta.append(f"!{loc} = !DILocation(line: 1, scope: !{sp})")
        elif sp and line.startswith("  ") and not line.startswith("  ;") and line.strip():
            line = line.rstrip(chr(10)) + f", !dbg !{loc}" + chr(10)
        out.append(line)
    meta.append(f"!{typ} = !DISubroutineType(types: !{{}})")
    return "".join(out) + chr(10).join(meta) + chr(10)


def addhw_debug_ids(text):
    """(first free metadata id, the DICompileUnit id, its DIFile id) of a module with debug info, else None."""
    cu = re.search(r"^!llvm\.dbg\.cu = !\{!(\d+)", text, re.M)
    if not cu:
        return None
    ids = [int(x) for x in re.findall(r"^!(\d+) = ", text, re.M)]
    f = re.search(rf"^!{cu.group(1)} = distinct !DICompileUnit\(.*?file: !(\d+)", text, re.M)
    return (max(ids) + 1, int(cu.group(1)), int(f.group(1))) if f and ids else None


def addhw_sign_test(target, modes):
    """Does the inline adder test the operands' signs first? `addhws` forces it, `addhwm` forces the masked way for every pair; by default only the targets whose masked way
    needs the integer unit (flavour `gpr`: 32-bit ARM, whose in-order cores pay for every transfer and table load) test; the `vec` targets do not (measured on x86: the
    masked way is about as many instructions as the test and the plain add, and the branch costs cycles, header comment)."""
    if "addhws" in modes:
        return True
    if "addhwm" in modes:
        return False
    return target[1] == "gpr"


def addhw_symbol_prefix(text):
    """The prefix of a C symbol in the module's object format: `_` on 32-bit Windows (COFF), none elsewhere."""
    m = re.search(r'^target triple = "([^"]+)"', text, re.M)
    t = m.group(1) if m else ""
    return "_" if t.startswith(("i386", "i486", "i586", "i686")) and ("windows" in t or "mingw" in t or "win32" in t) else ""


def addhw_constraint(text):
    """ADDHW_TARGETS' row of the module's target for the inline adder, or None when the target (or the IR dialect) keeps the call."""
    m = re.search(r'^target triple = "([^"]+)"', text, re.M)
    if not m or not re.search(r"\bptr\b", text):
        return None
    arch = m.group(1).split("-")[0]
    row = ADDHW_TARGETS.get(arch)
    if row is None and arch.startswith(("arm", "thumb")) and not arch.startswith(("armeb", "thumbeb", "arm64")):
        row = ADDHW_TARGETS["arm"]      # armv6kz, armv7a, thumbv7em, ...: little-endian 32-bit ARM
    if row is None:
        return None
    if row[0] == "x" and "+sse2" not in text:
        return None     # a unit built without SSE keeps its floats in x87 registers: no register class for the masked operand
    if row[0] == "t" and not any(f in text for f in ARM_VFP):
        return None     # 32-bit ARM without a VFP (soft float): there is no float register to hold the masked operand
    return row


DECLS = {
    "add": "declare float @p4pc_ee_add(float, float) nounwind readnone willreturn\ndeclare float @p4pc_ee_sub(float, float) nounwind readnone willreturn\n",
    "div": "declare float @p4pc_ee_div(float, float) nounwind readnone willreturn\n",
    "sqrt": "declare float @p4pc_ee_sqrt(float) nounwind readnone willreturn\n",
}


# Mode `divnear`: the EE's division inline, for the builds whose add and multiply stay the host's (P4_EE_FLOAT=OFF: the Vita and its Linux reference). Their game
# thread rounds toward zero, so a plain division gave a quotient that should be whole one step under (44 frames read 43.999996).
# The quotient of two floats is never halfway between two floats, and never so near it that a double cannot tell. So half a float's last place is added to the double's bits
# and the bits below the float's are cleared: the narrowing is then exact, and the result is the same in every rounding mode (past the float range a thread that rounds to nearest still
# makes Inf), and when the optimiser folds it.
# x / 0 is +-FLT_MAX, as on the EE. An operand of exponent 255 is not looked at: no operation of a thread that rounds toward zero makes one.
# The two instructions on the bits are vector ones, so that the quotient stays in the float unit: a double is a 64-bit NEON register on ARM and half an SSE one on x86.
DIVNEAR_VECTOR = """  %l = insertelement <2 x double> zeroinitializer, double %q, i32 0
  %v = bitcast <2 x double> %l to <2 x i64>
  %h = add <2 x i64> %v, <i64 268435456, i64 0>
  %t = and <2 x i64> %h, <i64 -536870912, i64 0>
  %d = bitcast <2 x i64> %t to <2 x double>
  %n = extractelement <2 x double> %d, i32 0
"""
DIVNEAR_VECTOR_ARM = """  %v = bitcast double %q to <1 x i64>
  %h = add <1 x i64> %v, <i64 268435456>
  %w = bitcast <1 x i64> %h to <2 x i32>
  %t = and <2 x i32> %w, <i32 -536870912, i32 -1>
  %n = bitcast <2 x i32> %t to double
"""
DIVNEAR_IR = """
define internal float @p4pc_ee_div_inl(float %a, float %b) alwaysinline nounwind willreturn {{
entry:
  %zero = fcmp oeq float %b, 0.0
  %cold = call i1 @llvm.expect.i1(i1 %zero, i1 false)
  br i1 %cold, label %by_zero, label %divide

by_zero:
  %ai = bitcast float %a to i32
  %bi = bitcast float %b to i32
  %x = xor i32 %ai, %bi
  %s = and i32 %x, -2147483648
  %m = or i32 %s, 2139095039
  %z = bitcast i32 %m to float
  ret float %z

divide:
  %ad = fpext float %a to double
  %bd = fpext float %b to double
  %q = fdiv double %ad, %bd
{vector}  %r = fptrunc double %n to float
  ret float %r
}}
"""

# Mode `sqrtnear`: the EE's square root inline, for the same builds and rounded the same way. A number halfway between two floats has 25 significant bits, the last one set, so its square
# has more than a float's 24: no float has its root there, and the nearest a root comes is about 2^-50 of itself, which a double tells in every rounding mode.
# The root of a negative number is its magnitude's, as on the EE.
SQRTNEAR_IR = """
define internal float @p4pc_ee_sqrt_inl(float %a) alwaysinline nounwind willreturn {{
  %ad = fpext float %a to double
  %m = call double @llvm.fabs.f64(double %ad)
  %q = call double @llvm.sqrt.f64(double %m)
{vector}  %r = fptrunc double %n to float
  ret float %r
}}
"""
NEAR = {     # operation: (mode, definition, the intrinsics it needs)
    "div": ("divnear", DIVNEAR_IR, ("i1 @llvm.expect.i1(i1, i1)",)),
    "sqrt": ("sqrtnear", SQRTNEAR_IR, ("double @llvm.fabs.f64(double)", "double @llvm.sqrt.f64(double)")),
}


def near_ir(key, text):
    _, definition, intrinsics = NEAR[key]
    arm = re.search(r'^target triple = "(?:arm|thumb)', text, re.M)
    out = [definition.format(vector=DIVNEAR_VECTOR_ARM if arm else DIVNEAR_VECTOR)]
    for intrinsic in intrinsics:
        name = re.search(r"@[\w.]+", intrinsic).group(0)
        if not re.search(rf"^declare .*{re.escape(name)}\(", text, re.M):
            out.append(f"declare {intrinsic}\n")
    return "".join(out)


def is_power_of_two(operand):
    """Is this IR operand a constant whose quotients are exact (the optimiser multiplies by the reciprocal)?"""
    try:
        value = struct.unpack(">d", bytes.fromhex(operand[2:]))[0] if operand.startswith("0x") else float(operand)
    except ValueError:
        return False
    return value != 0.0 and abs(math.frexp(value)[0]) == 0.5


class Fn:
    def __init__(self):
        self.n = 0
        self.div = self.sqrt = self.add = 0

    def tmp(self):
        self.n += 1
        return f"%ee{self.n}"


def rewrite_function(lines, modes, inline_add=False):
    """lines: the body of one function (after `define`, up to and including `}`)."""
    st = Fn()
    div_call = "p4pc_ee_div_inl" if "divnear" in modes else "p4pc_ee_div"
    sqrt_call = "p4pc_ee_sqrt_inl" if "sqrtnear" in modes else "p4pc_ee_sqrt"
    do_div, do_sqrt, do_add = "div" in modes or "divnear" in modes, "sqrt" in modes or "sqrtnear" in modes, "add" in modes or any(m.startswith("addhw") for m in modes)
    out = []
    for line in lines:
        if do_add:
            hit = False
            for rx, fn in ((RE_FADD, "p4pc_ee_add"), (RE_FSUB, "p4pc_ee_sub")):
                m = rx.match(line)
                if m and inline_add:
                    ind, res, a, b, tail = m.groups()
                    out.append(f"{ind}{res} = call float @{fn}_inl(float {a}, float {b}){tail}\n")
                    st.add += 1
                    hit = True
                    break
                if m:
                    ind, res, a, b, tail = m.groups()
                    out.append(f"{ind}{res} = call float @{fn}(float {a}, float {b}){tail}\n")
                    st.add += 1
                    hit = True
                    break
            if hit:
                continue
        m = RE_FDIV.match(line) if do_div else None
        if m and not ("divnear" in modes and is_power_of_two(m.group(4))):
            ind, res, a, b, tail = m.groups()
            out.append(f"{ind}{res} = call float @{div_call}(float {a}, float {b}){tail}\n")
            st.div += 1
            continue
        m = RE_SQRT.match(line) if do_sqrt else None
        if m:
            ind, res, a, tail = m.groups()
            out.append(f"{ind}{res} = call float @{sqrt_call}(float {a}){tail}\n")
            st.sqrt += 1
            continue
        out.append(line)
    return out, st


def rewrite_ir(text, modes, report):
    lines = text.splitlines(keepends=True)
    cls = addhw_constraint(text) if any(m.startswith("addhw") for m in modes) else None
    out = []
    i = 0
    used = set()
    while i < len(lines):
        line = lines[i]
        if line.startswith("define "):
            j = i + 1
            while not lines[j].startswith("}"):
                j += 1
            body, st = rewrite_function(lines[i + 1:j + 1], modes, cls is not None)
            out.append(line)
            out += body
            for key, n in (("add", st.add), ("div", st.div), ("sqrt", st.sqrt)):
                if n:
                    used.add(key)
            if report is not None and (st.div or st.sqrt or st.add):
                m = RE_DEFINE.match(line)
                report.append(f"{m.group(1).strip(chr(34)) if m else '?'} {st.div} {st.sqrt} {st.add}\n")
            i = j + 1
            continue
        out.append(line)
        i += 1
    for key in sorted(used):
        if key == "add" and cls is not None:
            out.append(addhw_ir(cls, addhw_debug_ids(text), "addhwchk" in modes, addhw_sign_test(cls, modes), addhw_symbol_prefix(text)))
            continue
        if key in NEAR and NEAR[key][0] in modes:
            out.append(near_ir(key, text))
            continue
        for decl in DECLS[key].splitlines(keepends=True):
            name = re.search(r"@(\w+)\(", decl).group(1)
            if not re.search(rf"^declare .*@{name}\(", text, re.M):      # the unit's own C may declare it (eefloat.h), clang already emitted that
                out.append(decl)
    return "".join(out)


# the source: C, or (tools/port64/unit64.py) the rewritten unit as preprocessed C
SRC_EXT = (".c", ".i")


def split_command(cmd):
    """-> (compiler, args, source, output)"""
    src = out = None
    args = []
    i = 1
    while i < len(cmd):
        a = cmd[i]
        if a == "-c":
            i += 1
            continue
        if a == "-o":
            out = cmd[i + 1]
            i += 2
            continue
        if not a.startswith("-") and a.endswith(SRC_EXT):
            src = a
            i += 1
            continue
        args.append(a)
        if a in DROP_WITH_ARG and i + 1 < len(cmd):
            args.append(cmd[i + 1])
            i += 1
        i += 1
    return cmd[0], args, src, out


def ir_flags(args):
    keep = []
    i = 0
    while i < len(args):
        a = args[i]
        if a in DROP_WITH_ARG:
            i += 2
            continue
        if a.startswith(DROP_PREFIX) or a.startswith('"-D'):
            i += 1
            continue
        keep.append(a)
        i += 1
    return keep


def prepare_printf(compiler, args, src, out, root, symbol_prefix):
    """Normalize EE GP varargs with the real compile flags and original depfile."""
    from port64 import printf_rewrite
    directory = os.path.dirname(os.path.abspath(out))
    with tempfile.TemporaryDirectory(prefix="p4printf-", dir=directory) as work:
        if build_cache.enabled():
            ipath = os.path.join(work, os.path.basename(src) + ".printf.i")
            printf_rewrite.gr.preprocess(src, args, ipath, compiler)
            def produce():
                _, rewritten = printf_rewrite.rewrite_preprocessed(ipath, args, root, compiler, symbol_prefix)
                return rewritten.encode("latin-1")
            text = build_cache.run_bytes("printf", {
                "source": os.path.abspath(src), "preprocessed": build_cache.file_digest(ipath),
                "flags": args, "root": os.path.abspath(root), "symbol_prefix": symbol_prefix,
                "compiler": build_cache.compiler_identity(compiler),
                "versions": build_cache.versions(__file__, printf_rewrite.__file__, printf_rewrite.gr.__file__)},
                produce).decode("latin-1")
        else:
            _, text = printf_rewrite.process(src, args, work, root, clang=compiler, symbol_prefix=symbol_prefix)
    normalized = os.path.abspath(out) + ".printf.i"
    with open(normalized, "w", encoding="latin-1", newline="") as output:
        output.write(text)
    # The preprocessor already emitted the original source/header dependency
    # file. Compiling the .i must not replace it with temporary-file dependencies.
    front_flags = ir_flags(args)
    # Unlike the IR backend, this remains a C frontend: retain its language
    # standard and explicit frontend options, in their original relative order.
    for i, argument in enumerate(args):
        if argument.startswith("-std="):
            front_flags.append(argument)
        elif argument == "-Xclang":
            front_flags.extend((argument, args[i + 1]))
    return normalized, front_flags


def profiled_call(command, phase, source):
    with build_cache.timed(phase, source=source) as trace:
        result = subprocess.call(command)
        trace["returncode"] = result
    return result


# ---- canonical paths (the same functions as tools/p3/local/lcc.py)
_CANON = []


def canon_load():
    """[(regex of a real path, canonical path, real path)] from P3W_CC_MAP, and the canonical build directory P3W_CC_CWD."""
    pairs = []
    for item in os.environ.get("P3W_CC_MAP", "").split("|"):
        if "=" not in item:
            continue
        real, canon = item.split("=", 1)
        parts = real.replace("\\", "/").rstrip("/").split("/")
        pairs.append((re.compile(r"[\\/]{1,2}".join(re.escape(p) for p in parts) + r"(?![\w.\-])", re.I), canon.replace("\\", "/").rstrip("/"), real.replace("\\", "/").rstrip("/")))
    return pairs, os.environ.get("P3W_CC_CWD", "")


def canon_text(text, pairs):
    for rx, canon, _ in pairs:
        text = rx.sub(lambda m, c=canon: c, text)
    return text


def real_text(text, pairs):
    for rx, canon, real in pairs:
        text = re.sub(r"[\\/]{1,2}".join(re.escape(p) for p in canon.split("/")) + r"(?![\w.\-])", lambda m, r=real: r, text, flags=re.I)
    return text


def unmap_depfile(path, pairs):
    """The dependency file with the real paths again (a new file moved over the old one: a cached copy of it may be a hard link)."""
    try:
        with open(path, "rb") as f:
            old = f.read().decode("latin-1")
    except OSError:
        return
    new = real_text(old, pairs)
    if new != old:
        with open(path + ".ee", "wb") as f:
            f.write(new.encode("latin-1"))
        os.replace(path + ".ee", path)


def canonical_preprocessed(cmd):
    """A unit that comes as preprocessed text (-x cpp-output, tools/port64/unit64.py): its line markers name the real tree. The canonical copy is what is compiled and hashed.
    -> (the command with the copy, the copy's path or None)"""
    src = next((a for a in cmd if a.endswith(".i") and not a.startswith("-")), None)
    if not _CANON or src is None or "cpp-output" not in cmd or not os.path.isfile(src):
        return cmd, None
    with open(src, "rb") as f:
        old = f.read().decode("latin-1")
    new = canon_text(old, _CANON)
    if new == old:
        return cmd, None
    dst = src[:-2] + ".canon.i"
    with open(dst, "wb") as f:
        f.write(new.encode("latin-1"))
    return [dst if a == src else a for a in cmd], dst


def ccache_whole_compile(cmd, options):
    """Runs the whole compile of this command under ccache (see the module doc); returns its exit code, or None when ccache is not to be used."""
    ccache = os.environ.get("P3W_CCACHE")
    if not ccache or os.environ.get("CCACHE_DISABLE") or not os.path.isfile(ccache):
        return None
    here = os.path.dirname(os.path.abspath(__file__))
    prefix = [sys.executable, os.path.abspath(__file__)]
    if any(c in w for w in prefix for c in " \t"):
        return None                                  # CCACHE_PREFIX is split at white space: a path with a blank cannot be named in it
    extra = [os.path.join(here, "build_cache.py"), os.path.join(here, "gen_port.py"), os.path.join(here, "port64", "gptr_rewrite.py"),
             os.path.join(here, "port64", "printf_rewrite.py"), os.path.abspath(__file__)]
    env = dict(os.environ)
    env.update({"P3W_EE_INNER": "1", "P3W_EE_OPTS": "\x1f".join(options), "CCACHE_PREFIX": " ".join(prefix),
                "CCACHE_NAMESPACE": "ee-float " + " ".join(options), "CCACHE_EXTRAFILES": os.pathsep.join(f for f in extra if os.path.isfile(f))})
    return subprocess.call([ccache] + cmd, env=env)


def main():
    global _CANON
    cmd = sys.argv[1:]
    if os.environ.get("P3W_EE_INNER") == "1":        # run by ccache on a miss: the arguments are the canonical ones already, the launcher options come in the environment
        compile_unit([o for o in os.environ.get("P3W_EE_OPTS", "").split("\x1f") if o] + cmd)
    pairs, cwd = canon_load()
    if pairs and cwd and os.path.isdir(cwd):
        _CANON = pairs
        cmd = [canon_text(a, pairs) for a in cmd]
        os.chdir(cwd)
    copies = []
    try:
        compile_unit(cmd, copies)
    except SystemExit as done:
        if not done.code and _CANON and "-MF" in cmd and cmd.index("-MF") + 1 < len(cmd):
            unmap_depfile(cmd[cmd.index("-MF") + 1], _CANON)
        raise
    finally:
        for copy in copies:
            try:
                os.unlink(copy)
            except OSError:
                pass


def compile_unit(cmd, copies=None):
    """The launcher proper; exits with the compile's status."""
    modes_arg = printf_root = None
    printf_prefix = ""
    while cmd and cmd[0].startswith(("--modes=", "--printf-root=", "--printf-symbol-prefix=")):
        option = cmd.pop(0)
        if option.startswith("--modes="):
            modes_arg = option[len("--modes="):]
        elif option.startswith("--printf-root="):
            printf_root = option[len("--printf-root="):]
        else:
            printf_prefix = option[len("--printf-symbol-prefix="):]
    if "-c" not in cmd or not any(a.endswith(SRC_EXT) for a in cmd):
        sys.exit(subprocess.call(cmd))
    if os.environ.get("P3W_EE_INNER") != "1":
        options = sys.argv[1:len(sys.argv) - len(cmd)] if not _CANON else [canon_text(a, _CANON) for a in sys.argv[1:len(sys.argv) - len(cmd)]]
        cmd, copy = canonical_preprocessed(cmd)
        if copy and copies is not None:
            copies.append(copy)
        rc = ccache_whole_compile(cmd, options)
        if rc is not None:
            sys.exit(rc)
    mode_string = modes_arg or os.environ.get("EE_FLOAT_MODE") or "div,sqrt,add"
    modes = set() if mode_string == "none" else set(mode_string.split(","))
    compiler, args, src, out = split_command(cmd)
    if src is None or out is None:
        sys.exit(subprocess.call(cmd))
    original_src = src
    normalized = ll = None
    try:
        if printf_root:
            with build_cache.timed("printf.rewrite", source=src):
                normalized, args = prepare_printf(compiler, args, src, out, printf_root, printf_prefix)
            src = normalized
        cache = ([shutil.which("ccache")] if shutil.which("ccache") and not os.environ.get("CCACHE_DISABLE") and not os.environ.get("P3W_CCACHE") else [])
        if not modes:
            sys.exit(profiled_call(cache + [compiler] + args + [src, "-c", "-o", out], "compile.direct", original_src))
        fd, ll = tempfile.mkstemp(suffix=".ll", dir=os.path.dirname(os.path.abspath(out)) or None)
        os.close(fd)
        # The front end is the expensive step: cache it when present. The stable
        # normalized filename retains cache hits across repeated object builds.
        front = cache + [compiler] + args + ["-S", "-emit-llvm", "-Xclang", "-disable-llvm-passes", src, "-o", ll]
        rc = profiled_call(front, "compile.frontend", original_src)
        if rc != 0:
            sys.exit(rc)
        with open(ll, "r", encoding="utf-8", errors="surrogateescape", newline="") as f:
            text = f.read()
        report = [] if os.environ.get("P4_EE_FLOAT_REPORT") else None
        with build_cache.timed("float.lower-ir", source=original_src):
            text = rewrite_ir(text, modes, report)
        if report:
            with open(os.environ["P4_EE_FLOAT_REPORT"], "a", encoding="utf-8") as f:
                f.writelines(f"{os.path.basename(original_src)} {r}" for r in report)
        with open(ll, "w", encoding="utf-8", errors="surrogateescape", newline="") as f:
            f.write(text)
        back = [compiler] + ir_flags(args) + ["-Wno-override-module", "-x", "ir", ll, "-c", "-o", out]
        sys.exit(profiled_call(back, "compile.backend", original_src))
    finally:
        for temporary in (ll, normalized):
            if temporary:
                try:
                    os.unlink(temporary)
                except OSError:
                    pass


if __name__ == "__main__":
    main()
