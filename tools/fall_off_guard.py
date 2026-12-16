#!/usr/bin/env python3
"""Find functions whose compiled body ends without a return: control falls off the end into the next function.

The mirrored PS2 sources are compiled at -O2. Matching-C filler (`if (!new_var2 && ...) {}`, `ret++; ret--;` on a local that was
never assigned) reads uninitialised locals; clang treats such a read as undefined, may delete every path that follows and then
emits no `ret`, so the function runs on into whatever symbol follows it (public issue 20: shdPersonaEnterCloseState, the Velvet
Room Compendium's L1 page switch). The fall-through is visible in the object code whatever the source looked like. A function is
a defect when

  * its last real instruction (alignment padding aside) can fall through: not a ret, jmp, ud2, hlt or call (x86), not a
    ret/retaa/retab, an unconditional `b`, br*, brk, udf, hlt, eret or bl/blr* (AArch64: `b.cond`, `cbz`, `tbz` fall through);
  * its whole body is one trap behind the prologue (`brk #1`, `ud2`): what Apple clang leaves for a deleted body on arm64, and a
    function that can never return anything useful;
  * it ends in a call (the body was deleted down to its last call and the call is the end of the function; DCT_AcInit was one): the
    callee is named by the call's relocation in an object and must be one of the known noreturn functions (NORETURN below,
    config/fall_off_noreturn.txt for the rest), whether or not other paths of the function return: one deleted path is enough
    (issue 105: 25 functions ended in a call of the stub K_Assert after a deleted `K_ASSERT(p != NULL); p->field`);
  * (ELF) its symbol has size 0 in a text section: the compiler emitted nothing at all, the next function starts at its address and
    `objdump -d` shows only that one (this is what the NDK clang leaves on arm64 Linux/Android).

The last two rules judge compiled C and run on object files (`.o`, `.obj`: the mirror's units); a linked executable also holds libc and
Zig runtime stubs, assembler aliases of size 0 and the port's own noreturn helpers, so it gets the first two only.

The same source is built by the NDK clang for Android arm64 and by Apple clang for macOS arm64, so every rule reads AArch64 text too, and by clang
for the Vita's 32-bit ARM: there a function also ends in a `pop`/`ldm` or `ldr` that loads pc, or a `bx` (`bx lr` returns, another register is a
tail jump), and `blx` calls; a conditional branch (`bne`, ...) is a mnemonic of its own and falls through. clang for 32-bit ARM also spells a
call as `mov lr, pc` then `b callee`: lr is the address after the `b`, so the callee returns behind it, and the pair is judged as one call
(issue 105: itfMesCmdWindowClose ended in `mov lr, pc; b K_Assert` and ran on into itfMesCmdWindowSetValue on the Vita).
Data words the compiler leaves in the text section (Mach-O jump tables: `.long`, `.word`) and ELF mapping symbols (`$x`, `$d`) are
neither instructions nor function boundaries.

usage: fall_off_guard.py --objdump llvm-objdump FILE...      executables or objects (any target); one line per defect; exit 1 on one
       fall_off_guard.py --objects-file LIST                 the same over the objects named in LIST, one path per line
       fall_off_guard.py --scan-text FILE                    the same over saved `objdump -dr --no-show-raw-insn` text
"""
import argparse
import os
import re
import subprocess
import sys

SYMBOL = re.compile(r"^([0-9a-fA-F]+) <(.+)>:\s*$")
MAPPING_SYMBOL = re.compile(r"^\$[xdtam](\..*)?$")
INSN = re.compile(r"^\s+([0-9a-fA-F]+):\s+(\S+)\s*(.*)$")
# `objdump -r` prints the relocation of the instruction above it: `   5: R_X86_64_PLT32  callee-0x4`, `ARM64_RELOC_BRANCH26 _callee`.
RELOC = re.compile(r"^\s+[0-9a-fA-F]+:\s+(R_[A-Z0-9_]+|IMAGE_REL_[A-Z0-9_]+|ARM64_RELOC_[A-Z0-9_]+|X86_64_RELOC_[A-Z0-9_]+)\s+(\S+)")
CALLEE = re.compile(r"<([^>+]+)(?:\+0x[0-9a-fA-F]+)?>")
# x86: ret*, jmp*, ud1/ud2, hlt, call*. AArch64: ret/retaa/retab, b (the unconditional one; conditional branches print as `b.eq`), br/braa/brab/blr*
# (call or tail jump), bl, brk, udf, hlt, eret*.
ENDS_FLOW = re.compile(r"^(ret[a-z]*|jmp[a-z]*|ud1|ud2|hlt|call[a-z]*|b|b\.w|bl|blx|bx|br[a-z]*|blr[a-z]*|brk|udf|eret[a-z]*)$")
CALLS = re.compile(r"^(call[a-z]*|bl|blx|blr[a-z]*)$")
JUMPS = re.compile(r"^(jmp[a-z]*|b|br[a-z]*|j[a-z]+)$")
# 32-bit ARM: an instruction that loads pc (`pop {r4, r11, pc}`, `ldm sp!, {..., pc}`, `ldr pc, [sp], #4`) returns
LOADS_PC = re.compile(r"^(pop|ldm[a-z]*|ldr)(\.w)?$")
# 32-bit ARM: a literal-pool word in the text section, which llvm-objdump prints with its bytes even under --no-show-raw-insn
ARM_DATA = re.compile(r"^\s+[0-9a-fA-F]+:\s+(?:[0-9a-fA-F]{2} )+\s*\.[a-z]+\b")
TRAPS = ("ud1", "ud2", "hlt", "brk", "udf")
# Words the compiler leaves between instructions: Mach-O arm64 jump tables are `.long` entries after the function's last instruction.
DATA = re.compile(r"^(\.[a-z0-9_]+|<unknown>|\(bad\))$")
PROLOGUE_MNEMONIC = re.compile(r"^(push[a-z]*|endbr64|bti|paciasp|pacibsp|stp|hint)$")
PROLOGUE_MOVE = re.compile(r"^(mov[a-z]*|sub[a-z]*|add[a-z]*)$")
PROLOGUE_REGISTER = re.compile(r"(%[re]?sp|%[re]?bp|\bsp\b|\bx29\b|\bfp\b)")
# Callees that never return (a function ending in a call to one of these is complete). The platform names come with their leading
# underscore on Mach-O (stripped before the test) and a `@plt`/`@PLT` or `__imp_` decoration.
NORETURN = re.compile(r"^(abort|exit|_exit|_Exit|quick_exit|longjmp|_longjmp|siglongjmp|__longjmp_chk|__assert_fail|__assert_rtn|_assert|"
                      r"__stack_chk_fail|__chk_fail|__fortify_fail|__cxa_throw|__cxa_rethrow|__cxa_bad_cast|__cxa_bad_typeid|"
                      r"__cxa_pure_virtual|__cxa_call_unexpected|_Unwind_Resume|terminate|ExitProcess|ExitThread|"
                      r"__chkstk_fail|__fastfail|__builtin_trap|pthread_exit|err|errx|verr|verrx|__stack_chk_fail_local|"
                      r"_Unwind_Resume_or_Rethrow|__cxa_end_cleanup|std::terminate\(\)|__imp_ExitProcess|__builtin_unreachable)$")
EXTRA_NORETURN = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "config", "fall_off_noreturn.txt")
ALLOWED = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "config", "fall_off_allow.txt")


def load_allowed(path=ALLOWED):
    """`function TAB reason` rows (`#` comments) of functions known to end this way: dead code the port never runs."""
    names = {}
    if os.path.exists(path):
        with open(path, encoding="utf-8") as listing:
            for row in listing:
                if row.strip() and not row.startswith("#"):
                    parts = row.rstrip(chr(10)).split(chr(9))
                    if len(parts) < 2 or not parts[1].strip():
                        raise SystemExit("%s: every row needs a reason: %r" % (path, row))
                    names[parts[0]] = parts[1]
    return names


def load_extra_noreturn(path=EXTRA_NORETURN):
    """Regexes (one per line, `#` comments) of further noreturn callees, for the native port helpers a build adds."""
    if not os.path.exists(path):
        return []
    with open(path, encoding="utf-8") as listing:
        return [re.compile(line.split("#")[0].strip()) for line in listing if line.split("#")[0].strip()]


def is_padding(mnemonic, operands):
    """Alignment padding between functions: nops of any width, int3, `xchgw %ax,%ax`, `data16`/`cs` prefixes, data words."""
    if mnemonic.startswith("nop") or mnemonic in ("int3", "data16") or mnemonic.startswith("cs") or DATA.match(mnemonic):
        return True
    return mnemonic.startswith("xchg") and re.fullmatch(r"%(ax|eax|rax),\s*%(ax|eax|rax)", operands.strip()) is not None


def is_prologue(mnemonic, operands):
    if PROLOGUE_MNEMONIC.match(mnemonic):
        return True
    return PROLOGUE_MOVE.match(mnemonic) is not None and PROLOGUE_REGISTER.search(operands) is not None


def noreturn_callee(name, extra):
    name = re.sub(r"(@PLT|@plt|@GOTPCREL.*|@PAGE.*|-0x[0-9a-fA-F]+|\+0x[0-9a-fA-F]+)$", "", name)
    name = name[len("__imp_"):] if name.startswith("__imp_") else name
    bare = name[1:] if name.startswith("_") and not name.startswith("__") else name
    return any(rx.match(candidate) for rx in [NORETURN] + list(extra) for candidate in (name, bare))


def verdict(name, insns, extra, check_calls):
    """None when the function is fine, else a description of how it ends. insns: [(mnemonic, operands, callee-or-None)]."""
    if not insns:
        return None
    mnemonic, operands, callee = insns[-1]
    if not ENDS_FLOW.match(mnemonic) and not loads_pc(mnemonic, operands):
        return mnemonic + " " + operands
    body = [i for i in insns if not is_prologue(i[0], i[1])]
    if len(body) == 1 and body[0][0] in TRAPS:
        return "only a trap (%s %s) behind the prologue" % (body[0][0], body[0][1])
    if check_calls and CALLS.match(mnemonic):
        target = callee
        if target is None:
            found = CALLEE.search(operands)
            target = found.group(1) if found else None
        # an unresolved target in an object points into the function itself (`<name+0x5>`): nothing to judge
        if target is not None and target != name and not noreturn_callee(target, extra):
            return "%s %s (the function ends in a call to %s, which is not a noreturn function: its return runs into the next function)" % (mnemonic, operands, target)
    return None


def loads_pc(mnemonic, operands):
    if not LOADS_PC.match(mnemonic):
        return False
    destination = operands.split("[")[0] if mnemonic.startswith("ldr") else operands
    return re.search(r"\bpc\b", destination) is not None


def scan(lines, check_calls=True, extra_noreturn=None):
    """Return [(function, how it ends)] for every function in the disassembly that can fall off its end."""
    extra = load_extra_noreturn() if extra_noreturn is None else extra_noreturn
    allowed = load_allowed()
    defects = []
    current = None
    insns = []

    def finish():
        if current is not None and current not in allowed:
            result = verdict(current, insns, extra, check_calls)
            if result is not None:
                defects.append((current, result))

    for line in lines:
        m = SYMBOL.match(line)
        if m and MAPPING_SYMBOL.match(m.group(2)):
            continue   # ARM mapping symbols mark code/data runs inside a function
        if m:
            finish()
            current, insns = m.group(2), []
            continue
        if current is None:
            continue
        m = RELOC.match(line)
        if m:
            if insns and (CALLS.match(insns[-1][0]) or JUMPS.match(insns[-1][0])) and insns[-1][2] is None:
                insns[-1] = (insns[-1][0], insns[-1][1], m.group(2))
            continue
        if ARM_DATA.match(line):
            continue
        m = INSN.match(line)
        if not m:
            continue
        mnemonic, operands = m.group(2), m.group(3).strip()
        if is_padding(mnemonic, operands):
            continue
        if mnemonic in ("b", "b.w") and insns and insns[-1][0] == "mov" and re.fullmatch(r"lr,\s*pc", insns[-1][1]):
            mnemonic = "bl"
        insns.append((mnemonic, operands, None))
    finish()
    return defects


# `llvm-objdump -t` of an ELF file: `0000000000000000 g     F .text\t0000000000000000 name`
ELF_SYMBOL = re.compile(r"^[0-9a-fA-F]+\s+[lgu! ][w ][C ][W ][Ii ][dD ]F\s+(\.text\S*)\s+([0-9a-fA-F]+)\s+(?:0x[0-9a-fA-F]+\s+)?(\S.*)$")


def empty_functions(symbol_lines):
    """Names of the ELF function symbols that own no bytes (size 0 in a text section)."""
    names = []
    for line in symbol_lines:
        m = ELF_SYMBOL.match(line.rstrip().replace("\t", " "))
        if m and int(m.group(2), 16) == 0:
            names.append(re.sub(r"^\.(hidden|protected|internal)\s+", "", m.group(3)))
    return names


def run(objdump, args, path):
    process = subprocess.run([objdump] + args + [path], stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, encoding="utf-8",
                             errors="replace")
    if process.returncode != 0:
        print("fall_off_guard: %s failed on %s: %s" % (objdump, path, process.stderr.strip()[:300]), file=sys.stderr)
        return None
    return process.stdout.splitlines()


def is_object(path):
    return path.lower().endswith((".o", ".obj"))


def scan_file(objdump, path, check_calls=True, objects_rules=None):
    """Every defect of one executable or object file ([(function, how it ends)]), or None when the objdump tool fails.

    The final-call and size-0-symbol rules judge compiled C: they apply to object files (objects_rules defaults to the file name
    ending in .o/.obj). A linked executable also holds glibc and Zig runtime stubs, assembler aliases of size 0 and the port's own
    noreturn helpers (`fail_why`, `kt_exit_current`, `panic.fail`, ...), which those rules would report."""
    if objects_rules is None:
        objects_rules = is_object(path)
    lines = run(objdump, ["-dr", "--no-show-raw-insn"], path)
    if lines is None:
        return None
    found = scan(lines, check_calls=check_calls and objects_rules)
    if objects_rules and any("file format elf" in line for line in lines[:4]):
        symbols = run(objdump, ["-t"], path)
        if symbols is None:
            return None
        allowed = load_allowed()
        found += [(name, "no code at all (symbol size 0)") for name in empty_functions(symbols) if name not in allowed]
    return found


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("files", nargs="*", help="executables or object files")
    parser.add_argument("--objdump", default="llvm-objdump")
    parser.add_argument("--scan-text")
    parser.add_argument("--objects-file", help="a file listing the objects to scan, one path per line (CMake's generated lists)")
    parser.add_argument("--no-calls", action="store_true", help="skip the final-call rule (a body deleted down to a call)")
    parser.add_argument("--warn-only", action="store_true", help="report and exit 0 (a toolchain no lane has verified: macOS)")
    args = parser.parse_args(argv)
    defects = []
    if args.scan_text:
        with open(args.scan_text, encoding="utf-8", errors="replace") as text:
            defects = scan(text, check_calls=not args.no_calls)
        subject = args.scan_text
    else:
        files = list(args.files)
        if args.objects_file:
            with open(args.objects_file, encoding="utf-8") as listing:
                files += [line.strip() for line in listing if line.strip()]
        if not files:
            parser.error("an executable, --objects-file or --scan-text is required")
        for path in files:
            found = scan_file(args.objdump, path, check_calls=not args.no_calls)
            if found is None:
                return 2
            for name, how in found:
                defects.append((name if len(files) == 1 else "%s (%s)" % (name, os.path.basename(path)), how))
        subject = files[0] if len(files) == 1 else "%d files" % len(files)
    for name, how in defects:
        print("fall_off_guard: %s ends in `%s` and runs into the next symbol" % (name, how))
    if defects:
        print("fall_off_guard: %d function(s) in %s fall off their end; a read of an uninitialised local usually let the compiler "
              "delete the body (initialise it with a config/mirror_fixes.txt row)" % (len(defects), subject))
        return 0 if args.warn_only else 1
    print("fall_off_guard: no function falls off its end in %s" % subject)
    return 0


if __name__ == "__main__":
    sys.exit(main())
