#!/usr/bin/env python3
"""One unit of the P4 RenderWare library for the 64-bit build: Izanagi's rewrite, then Persona 3's addresses, then the compile.

In the 32-bit build the library's references to Persona 4's retail data are linker symbols (`D_00884ACC`) that tools/p3/p4rw_bind.py binds to Persona 3's address
of the same object (or to private library storage). The 64-bit rewrite has no such symbols: it emits the address itself, `p4_g2h(0x00884ACCu)`, which in the library's
text is a Persona 4 address. This step runs Izanagi's tools/port64/unit64.py (--generate-only: the rewritten C beside the object), maps every such address through the
identical-twin data map (tools/p3/retarget.py, the same resolver as p4rw_bind: Persona 3's address of the object, 0x200-byte neighbours that moved together) and gives an
address with no Persona 3 object a private 4 KiB storage array of its own (the 32-bit build's `lib_storage`), then compiles the text the way unit64.py does.

    p4rw_unit64.py --izanagi IZ --p4 P4DECOMP --gen GEN --unit REL --abi abi.json --out OBJ --clang CLANG [--opt O2] [--launcher a|b|c] [--p3-addresses]

--p3-addresses: the unit is Persona 3's own text (Izanagi's RenderWare clean layer compiled with config/rwclean/bind/p3.h, docs/p3/RWCLEAN.md): its retail addresses are
already Persona 3's and are not mapped through the Persona 4 twin map.
"""
import argparse
import os
import re
import shlex
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
sys.path.insert(0, str(ROOT / "tools" / "p3"))
import p4rw_bind  # noqa: E402

G2H = re.compile(r"p4_g2h\(0x([0-9A-Fa-f]{8})u\)")
_resolver = []


def resolver(p4, iz):
    if not _resolver:
        _resolver.append(p4rw_bind.Resolver(p4, iz))
    return _resolver[0]


def retarget(text, p4, iz):
    res = resolver(p4, iz)
    private, mapped = {}, {}

    def one(m):
        a4 = int(m[1], 16)
        a3 = res.p3data(a4)
        if a3 is not None:
            mapped[a4] = a3
            return "p4_g2h(0x%08Xu)" % a3
        private[a4] = True
        return "((void *)p4rw_priv_%08X)" % a4
    out = G2H.sub(one, text)
    decls = "".join("char p4rw_priv_%08X[0x1000] __attribute__((weak, aligned(16)));\n" % a for a in sorted(private))
    return decls + out, len(mapped), len(private)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--izanagi", required=True)
    ap.add_argument("--p4", required=True)
    ap.add_argument("--gen", required=True)
    ap.add_argument("--unit", required=True)
    ap.add_argument("--abi", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--clang", required=True)
    ap.add_argument("--opt", default="O2")
    ap.add_argument("--launcher", default="")
    ap.add_argument("--auto-init", choices=("pattern", "zero"), help="dev (cmake -DP4_AUTO_INIT): -ftrivial-auto-var-init for the library's locals too")
    ap.add_argument("--p3-addresses", action="store_true", help="the unit's retail addresses are Persona 3's already (the clean layer): no twin-map translation")
    ap.add_argument("--arm-calls", metavar="FILE", help="write the unit's calls and definitions as 32-bit ARM passes them (arm_calls.py)")
    a = ap.parse_args()
    iz = Path(a.izanagi)
    unit64 = str(iz / "tools" / "port64" / "unit64.py")
    p = subprocess.run([sys.executable, "-W", "ignore", unit64, "build", "--gen", a.gen, "--root", str(iz), "--decomp", a.p4, "--unit", a.unit,
                        "--abi", a.abi, "--out", a.out, "--clang", a.clang, "--check", "--opt", a.opt, "--generate-only"], capture_output=True, text=True)
    if p.returncode:
        sys.stderr.write(p.stdout + p.stderr)
        sys.exit(p.returncode)
    out_i = a.out + ".i"
    text = Path(out_i).read_bytes().decode("latin-1")
    if a.p3_addresses:
        nmapped = npriv = 0
    else:
        text, nmapped, npriv = retarget(text, a.p4, str(iz))
    Path(out_i).write_bytes(text.encode("latin-1"))
    Path(a.out + ".retarget").write_text(f"mapped {nmapped} private {npriv}\n")

    # the compile of unit64.py cmd_build, on the retargeted text
    sys.path.insert(0, str(iz / "tools" / "port64"))
    sys.path.insert(0, str(iz / "tools"))
    import unit64  # Izanagi's: T64 is read from P4_PORT64_TARGET at import
    path, uf = unit64.unit_flags(a.gen, a.unit)
    base = unit64.base_flags(str(iz), uf)
    cc = [w for w in a.launcher.split("|") if w] + [a.clang] + unit64.T64 + ["-fPIC" if os.environ.get("P4_PORT64_PIC") else "-fno-pic", "-ffp-contract=off", "-mno-implicit-float"] + unit64.PTRINT_ERRORS + \
        [f"-{a.opt}", "-fno-strict-aliasing", "-fwrapv", "-" + os.environ.get("P4_PORT64_DEBUG", "g1"), "-fno-omit-frame-pointer"] + \
        unit64.gr.stage2_flags(base + ["-DP4_GUEST_CHECK=1"]) + ["-x", "cpp-output", "-c", out_i, "-o", a.out] + \
        ["-Wno-everything", "-Wpointer-to-int-cast", "-Wint-to-pointer-cast", "-Wint-conversion", "-Wvoid-pointer-to-int-cast", "-Wint-to-void-pointer-cast"] + \
        list(unit64.UNINIT_WARNINGS) + ([f"-ftrivial-auto-var-init={a.auto_init}"] if a.auto_init else [])
    q = subprocess.run(cc, capture_output=True, text=True, errors="replace")
    if q.returncode:
        sys.stderr.write("$ " + " ".join(shlex.quote(c) for c in cc) + "\n" + q.stderr)
        sys.exit(q.returncode)
    if a.arm_calls:
        sys.path.insert(0, str(Path(__file__).resolve().parent))
        import arm_calls
        arm_calls.scan_unit([a.clang] + unit64.T64 + unit64.gr.stage2_flags(base) + ["-x", "cpp-output", "-c", out_i], a.arm_calls)
    os.remove(out_i)


if __name__ == "__main__":
    main()
