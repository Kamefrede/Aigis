#!/usr/bin/env python3
"""Bind the P4 RenderWare library to Persona 3 (docs/p3/M2-REPORT.md "the P4 RenderWare library").

The library is the Persona 4 decomp's RenderWare units (SDK-style source and retail-matched C), mirrored and compiled by Izanagi's own passes
(cmake/p3/065-p4rw.cmake) with their own headers; nothing of it is spliced into a Persona 3 unit. Its symbols carry Persona 4 names and addresses
(`func_003e8110`, `D_008872E0`, `iGpffffb994`, `RwEngineInit`), which collide with Persona 3 names that mean something else (both executables
use 0x100000..0x9acc80). So every library symbol that is not a host or port symbol is renamed `p4rw_<name>` in the objects and is bound to
Persona 3 through the twin map (tools/p3/data/): this tool writes the renamed objects and `p4rw_bindings.tsv`.

    E <p3addr> <p4rw_name>   export: the library function is the identical twin of the P3 function at <p3addr>
    F <p4rw_name> <p3addr>   import of a function: alias of whatever the P3 build has at <p3addr> (native or trap)
    D <p4rw_name> <p3addr>   import of data: the P3 address of the same object
    U <p4rw_name> <kind> <p4addr|-> <p4name>   no identical P3 twin: a function becomes a trap, data zeroed library storage
    O <p3addr>                                 the address is owned by Izanagi's RenderWare clean layer (--rwclean-*): its E row is the only function there

With --rwclean-objects the objects of Izanagi's RenderWare clean layer (compiled with its Persona 3 binding header, docs/p3/RWCLEAN.md) are bound in the same run: the layer's
`// FUN_xxxxxxxx` markers give the functions it owns (--rwclean-fns: Persona 4 id -> Persona 3 address), the library's definitions of the same functions or names become weak symbols
(the layer's strong definition wins at link time, library-internal callers included) and the library's exports at the owned addresses are dropped; the layer's data names are
Persona 3 addresses (`D_<addr>` of bind/p3.h) and are bound as such, never through the Persona 4 maps.

Only addresses and names are read from the twin map and the P4 symbol files; the P4 decomp's source stays a build input.
"""
import argparse
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
sys.path.insert(0, str(Path(__file__).resolve().parent))
import retarget  # noqa: E402

PORT_PREFIXES = ("p4pc_", "p4_", "p4gl_", "P4_")
FUNC_NAME = re.compile(r"^(?:func|FUN)_([0-9a-fA-F]{8})(?:_\w+)?$")
DATA_NAME = re.compile(r"^(?:D|DAT|jtbl|PTR_DAT)_([0-9a-fA-F]{8})(?:_abs)?$")
GP_NAME = re.compile(r"^(?:iGp|fGp)([0-9a-f]{8})$")
# Two variables of the library that may share a word: both only count the open instances of a module, and nothing reads the count.
SHARED_WORDS = {("binWorldModule", "vectorModule")}
SYMBOL_RE = re.compile(r"^\s*(\w+)\s*=\s*0x([0-9a-fA-F]+)\s*;\s*//\s*type:(\w+)")
PLACEMENT_RE = re.compile(r"^\s*(\w+)\s+0x([0-9a-fA-F]+)\s+(func|data)\b")


def read_p4_symbols(p4, iz):
    syms = {}
    for name in ("config/symbol_addrs.txt", "config/symbol_data_addrs.txt", "config/symbols_recovered.txt"):
        f = Path(p4) / name
        if f.is_file():
            for line in f.read_text(errors="replace").splitlines():
                m = SYMBOL_RE.match(line)
                if m:
                    syms.setdefault(m[1], (int(m[2], 16), m[3]))
    for name in ("config/port_symbols.txt", "config/port_symbols_manual.txt"):
        f = Path(iz) / name
        if f.is_file():
            for line in f.read_text(errors="replace").splitlines():
                m = PLACEMENT_RE.match(line.split("#", 1)[0])
                if m:
                    syms.setdefault(m[1], (int(m[2], 16), m[3]))
    return syms


def read_markers(objs, syms):
    """{function name: P4 address} from the `// FUN_<addr>` markers of the mirrored units the objects were built from: the SDK-style source
    defines `_rwPluginRegistryAddPlugin` and the marker above it gives its retail address (Izanagi's tables step reads them the same way)."""
    sys.path.insert(0, str(ROOT / "tools"))
    import gen_port  # noqa: E402
    out = {}
    for o in objs:
        m = re.search(r"^(.*/decomp/.+?)\.o(?:bj)?$", re.sub(r"/obj64[wal]?/units2?/", "/decomp/", o.as_posix().replace("/CMakeFiles/p4rw_raw.dir", "")).replace(".64.o", ".o"))
        src = Path(m.group(1)) if m else None
        if src is None or not src.is_file():
            continue
        text = src.read_text(encoding="utf-8", errors="surrogateescape")
        for mk in gen_port.MARKER_RE.finditer(text):
            name = gen_port.marker_body_name(text, mk.end(), int(mk[1], 16), syms)
            if name:
                out.setdefault(name, int(mk[1], 16))
    return out


def read_func_aliases(objs):
    """`#define RwEngineOpen func_003e8b10` in the mirrored P4 decomp: the SDK function of that name is the retail function at that address (Izanagi's tables step
    binds it the same way: native_by_alias)."""
    roots = set()
    for o in objs:
        # (the 64-bit library's objects sit in obj64[wal]?/units[2]/<unit>.64.o beside the mirror, not under it: the same mapping as read_markers)
        m = re.search(r"^(.*/decomp)/", re.sub(r"/obj64[wal]?/units2?/", "/decomp/", o.as_posix().replace("/CMakeFiles/p4rw_raw.dir", "")))
        if m:
            roots.add(Path(m.group(1)))
    pat = re.compile(r"^\s*#\s*define\s+(\w+)\s+func_([0-9a-fA-F]{8})\s*(?://.*|/\*.*)?$")
    out = {}
    for root in roots:
        for sub in ("src", "include"):
            for f in sorted((root / sub).rglob("*")):
                if f.suffix in (".c", ".h"):
                    for line in f.read_text(encoding="utf-8", errors="surrogateescape").splitlines():
                        m = pat.match(line)
                        if m:
                            out.setdefault(m[1], int(m[2], 16))
    return out


# The Windows build (--coff): the objects are i686 COFF, whose cdecl symbols carry a leading underscore (`_func_003e8110`), and the Win32 imports
# (`__imp__name`, stdcall `_name@N`) are the host's. Names are handled bare, as in ELF; `raw` maps a bare name back to the symbol the object holds.
COFF = False
US = "_"       # the symbol prefix of C names in the COFF objects: i686 has one, x86_64 does not (--coff64)
NM = "nm"
raw = {}      # bare name -> the object symbols that spell it: `_func_x` (a C name) and `func_x` (an __asm__("func_x") label: no prefix; lld's MinGW driver resolves it)
refptrs = set()   # `.refptr.<symbol>` COMDAT stubs clang emits for external references: they carry the name of what they point at, so they are renamed with it


def target_name(sym):
    if not COFF:
        return sym
    if sym.startswith("__imp_") or "@" in sym or sym.startswith("."):
        return None
    return sym[len(US):] if US and sym.startswith(US) else sym


def nm(obj, extra=()):
    if COFF:
        out = subprocess.run([NM, "-P", "-g", *extra, str(obj)], capture_output=True, text=True, check=True).stdout.splitlines()
        defs, undefs = {}, set()
        for line in out:
            f = line.split()
            if len(f) < 2 or line.endswith(":"):
                continue
            if f[0].startswith(".refptr."):
                refptrs.add(f[0][len(".refptr."):])
                continue
            name = target_name(f[0])
            if name is None:
                continue
            raw.setdefault(name, set()).add(f[0])
            if f[1] in ("U", "w"):
                undefs.add(name)
            else:
                defs[name] = f[1]
        return defs, undefs
    out = subprocess.run(["nm", "-g", *extra, str(obj)], capture_output=True, text=True, check=True).stdout.splitlines()
    defs, undefs = {}, set()
    for line in out:
        f = line.split()
        if len(f) == 3 and f[1] != "U":
            defs[f[2]] = f[1]
        elif len(f) == 2 and f[0] == "U":
            undefs.add(f[1])
    return defs, undefs


def host_names(libc, host_libs=()):
    # A build that names its host libraries (Windows, Android, the Vita) binds to their names: the Linux libc's lack the target's runtime helpers
    # (ARM EABI's __aeabi_memclr4, __aeabi_uidiv), which then became traps.
    if COFF or host_libs:
        sys.path.insert(0, str(ROOT / "tools"))
        import gen_port  # noqa: E402
        gen_port.Tools.coff, gen_port.Tools.nm, gen_port.Tools.us = COFF, NM, US if COFF else ""
        return gen_port.host_names(host_libs)
    out = subprocess.run(["nm", "-D", "--defined-only", libc], capture_output=True, text=True).stdout.splitlines()
    return {l.split()[-1].split("@")[0] for l in out if l.split()}


class Resolver:
    def __init__(self, p4, iz):
        self.syms = read_p4_symbols(p4, iz)
        self.bound = {}
        self.code, data = retarget.load_map()
        self.data = data
        # every P4 function start (with or without a P3 twin): a P4 symbol typed `data` at one of them is code (`_rwerror`, `RwFexist`)
        self.p4_funcs = set()
        names = {}
        for line in (ROOT / "tools" / "p3" / "data" / "twinmap.tsv").read_text().splitlines()[1:]:
            f = line.split("	")
            if f and re.fullmatch(r"[0-9a-f]{8}", f[0]):
                self.p4_funcs.add(int(f[0], 16))
                if len(f) > 3 and f[3]:
                    names.setdefault(f[3], set()).add(int(f[0], 16))
        # the twin map's P4 names (the decomp's curated canonical names at its HEAD): a name that is unique in the map, for a function start
        for name, addrs in names.items():
            if len(addrs) == 1 and name not in self.syms:
                self.syms[name] = (next(iter(addrs)), "func")
        # tools/p3/datamap.py: identical twin functions aligned instruction by instruction (gp-relative variables included)
        dm = ROOT / "tools" / "p3" / "data" / "datamap2.tsv"
        if dm.is_file():
            for line in dm.read_text().splitlines():
                if line and not line.startswith("#"):
                    a4, a3, votes, conflicts = line.split("	")
                    if int(conflicts) == 0:
                        self.data.setdefault(int(a4, 16), int(a3, 16))
        # tools/p3/data/p4rw_manual.tsv: reviewed pairs the identical-twin map cannot give (a stub that is identical to many, a port native)
        man = ROOT / "tools" / "p3" / "data" / "p4rw_manual.tsv"
        if man.is_file():
            for line in man.read_text().splitlines():
                f = line.split("#", 1)[0].split()
                if len(f) == 3 and f[0] in ("code", "data"):
                    (self.code if f[0] == "code" else self.data).setdefault(int(f[1], 16), int(f[2], 16))
                elif len(f) == 3 and f[0] == "name":
                    self.syms.setdefault(f[1], (int(f[2], 16), "func"))
                elif len(f) == 3 and f[0] == "bind":
                    # `bind <library name> <p3 addr>`: the library calls this name, P4 has no address for it (the decomp calls it, its retail body is not a symbol)
                    self.bound[f[1]] = int(f[2], 16)
        self.sorted_data = sorted(self.data)

    markers = {}

    def p4addr(self, name):
        """(address, kind) of a P4 retail name, or None."""
        if name in self.markers:
            return self.markers[name], "func"
        m = FUNC_NAME.match(name)
        if m:
            return int(m[1], 16), "func"
        m = DATA_NAME.match(name)
        if m:
            return int(m[1], 16), "data"
        m = GP_NAME.match(name)
        if m:
            v = int(m[1], 16)
            disp = v - (1 << 32) if v & 0x80000000 else v
            return (retarget.P4_GP + disp) & 0xFFFFFFFF, "data"
        s = self.syms.get(name)
        if s:
            return s[0], ("func" if s[1] == "func" or s[0] in self.p4_funcs else "data")
        return None

    def p3code(self, a4):
        return self.code.get(a4)

    def p3data(self, a4):
        a3 = self.data.get(a4)
        if a3 is None and retarget.ENGINE_BLOCK[0] <= a4 < retarget.ENGINE_BLOCK[1]:
            a3 = a4 + retarget.ENGINE_DELTA
        if a3 is None and a4 == retarget.P4_GP:
            a3 = retarget.P3_GP
        if a3 is None:
            # inside an object whose neighbours (within 0x200 bytes, below and above) move by the same distance
            import bisect
            i = bisect.bisect_left(self.sorted_data, a4)
            if 0 < i < len(self.sorted_data):
                lo, hi = self.sorted_data[i - 1], self.sorted_data[i]
                if a4 - lo <= 0x200 and hi - a4 <= 0x200 and self.data[lo] - lo == self.data[hi] - hi:
                    a3 = a4 + (self.data[lo] - lo)
        return a3


class RwClean:
    """Izanagi's RenderWare clean layer in the p4rw_bind run (docs/p3/RWCLEAN.md)."""
    P3DATA = "P3ADDR_"

    @staticmethod
    def stem(name):
        """the unit of a raw object's file name: rwc_matrix.c.o (ELF), rwc_matrix.c.obj (i686 COFF), rwc_matrix.c.64.o (the rewritten x86_64 unit)"""
        return re.sub(r"(\.c)?(\.64)?\.o(bj)?$", "", name)

    def __init__(self, a, out_dir):
        import rwclean_bind  # noqa: E402
        self.args = a
        self.out_dir = out_dir
        self.fns = rwclean_bind.read_fns(a.rwclean_fns)
        self.raw = [Path(l) for l in Path(a.rwclean_objects).read_text().splitlines() if l.strip()]
        # p4 id -> function name, of the sources the build compiles (the pinned tree has the sources of subsystems that are not selected too)
        self.markers = rwclean_bind.source_markers(a.rwclean_src, {RwClean.stem(o.name) for o in self.raw})
        self.objs = []          # the raw objects after the data-name pass
        self.defs = {}          # symbols the layer defines
        self.owned_p3 = set()
        self.same_name = []     # library names at an owned address that the layer defines itself for another address (not aliased)
        self.shadow = {}        # a library name defined at an owned Persona 4 address under another name than the layer's -> the layer's name
        self.weak_new = set()   # renamed names both the library and the layer define: the library's copy goes weak
        self.stats = {}
        self.replaced = {}
        self.mismatch = []
        bad = sorted(i for i in self.markers if i not in self.fns or self.fns[i][1] != "bound" or not self.fns[i][0].strip("0"))
        if bad:
            raise SystemExit("p4rw_bind: clean-layer functions with no bound Persona 3 address: " + " ".join(bad))
        self.p3_of = {i: int(self.fns[i][0], 16) for i in self.markers}

    def scan(self):
        """The data-name pass: `D_<addr>` of bind/p3.h are Persona 3 addresses, not names the Persona 4 maps may translate (the library has its own D_ names with other meanings)."""
        pre = self.out_dir / "rwclean_pre"
        pre.mkdir(parents=True, exist_ok=True)
        for o in self.raw:
            _, undef = nm(o)
            lines = ""
            for n in sorted(undef):
                if re.fullmatch(r"D_[0-9a-fA-F]{8}", n):
                    # COFF: the object's symbol carries the C prefix (`_D_00960070` on i686) and the new name keeps it
                    for sym in (sorted(raw.get(n, ())) if COFF else [n]):
                        new = f"{US if COFF and sym.startswith(US) else ''}{self.P3DATA}{n[2:]}"
                        lines += f"{sym} {new}\n"
                        if COFF and sym in refptrs:
                            lines += f".refptr.{sym} .refptr.{new}\n"   # the COMDAT stub clang emits for an external data reference carries the name
            m = pre / (o.name + ".syms")
            m.write_text(lines)
            dst = pre / o.name
            subprocess.run([self.args.objcopy, f"--redefine-syms={m}", str(o), str(dst)], check=True)
            self.objs.append(dst)

    def owned_p4_names(self, res, lib_defs):
        """Library definitions at an owned Persona 4 address under another name than the layer's (`func_003e0e20` for RwMatrixTransform): objcopy cannot make two old names one new
        name, so the layer's object gets a second symbol under the library's name (objcopy --add-symbol, write_objects) and the library's definition goes weak: a library caller by
        that name reaches the layer's function too."""
        by_p4 = {int(i, 16): n for i, n in self.markers.items() if not i.startswith("p3_")}   # (a `p3_<addr>` id is a function Persona 4 has no twin of)
        for name in sorted(lib_defs):
            r = res.p4addr(name)
            if r and r[1] == "func" and r[0] in by_p4 and by_p4[r[0]] != name:
                if name in self.defs:
                    # the layer defines this name itself, for another address (RwStreamReadReal/Int32 are one machine function under three ids: the layer's names for 003df2a0/003df300
                    # are the library's crossed): a second symbol of that name would be a duplicate; the layer's definition serves the library's callers (the library's copy goes weak)
                    self.same_name.append(f"{name}: the library has it at 0x{r[0]:08x} ({by_p4[r[0]]} in the layer), the layer defines the name itself")
                    continue
                self.shadow[name] = by_p4[r[0]]
        self.lib_defs = lib_defs

    def apply_renames(self, rename, per, lib_objs):
        # one definition per name: a library definition of a name the layer defines is weak (the layer's strong definition wins at link time, for every caller)
        mine = {rename[n] for n in self.defs}
        self.weak_new = {rename[n] for n in self.lib_defs if rename[n] in mine} | {rename[n] for n in self.shadow}
        self.callers = {n: sorted(o.name for o in lib_objs if n in per[o][1]) for n in self.shadow}

    def handled(self, name):
        return name in self.defs

    def owned_exports(self, res, exports):
        """E rows: the layer's functions at the addresses of config/rwclean/p3_fns.tsv and no other function there; the other functions the layer defines (the vector module's open
        and close, which no marker names) are exported where the Persona 4 symbols and the twin map put them, as the library's were."""
        names = set(self.markers.values())
        for name, typ in self.defs.items():
            if typ not in "Tt" or name in names:
                continue
            r = res.p4addr(name)
            if r is None or r[1] != "func":
                continue
            a3 = res.p3code(r[0])
            if a3 is not None:
                exports.setdefault(a3, []).append(name)
        for i, name in sorted(self.markers.items()):
            a3 = self.p3_of[i]
            twin = None if i.startswith("p3_") else res.p3code(int(i, 16))
            if twin is not None and twin != a3:
                self.mismatch.append(f"{i} {name}: p3_fns.tsv 0x{a3:08x}, twin map 0x{twin:08x}")
            self.owned_p3.add(a3)
            old = exports.get(a3)
            if old:
                self.replaced[a3] = list(old)
            exports[a3] = [name]
        # a layer function bound at another address by name (a name the map gives to a different twin) would be a second provider of the name
        for a3 in list(exports):
            if a3 not in self.owned_p3:
                exports[a3] = [n for n in exports[a3] if n not in names]
                if not exports[a3]:
                    del exports[a3]

    def library_map(self, o, defs, rename, lines, out_dir):
        """COFF (llvm-objcopy has no --weaken-symbol or --add-symbol for it): the library object that defines a name the layer also defines keeps its copy under another name,
        `p4rw_lib_<name>`, for the definition and the references inside this object only; every other object's references stay `p4rw_<name>` and reach the layer's. Returns the
        object's own rename map, or None when the object defines no such name."""
        hits = sorted(n for n in defs if rename[n] in self.weak_new)
        if not hits:
            return None
        over = {}
        for n in hits:
            for sym in sorted(raw.get(n, ())):
                over[sym] = (US if US and sym.startswith(US) else "") + "p4rw_lib_" + n
        out = []
        for line in lines:
            k = line.split()[0]
            out.append(f"{k} {over[k]}\n" if k in over else line)
        path = out_dir / ("rename." + o.name + ".map")
        path.write_text("".join(out))
        self.stats["weakened"] = self.stats.get("weakened", 0) + len(hits)
        return path

    def write_aliases(self, out_dir):
        """COFF: the library's names for owned functions are jump thunks to the layer's functions (an object assembled here: no objcopy --add-symbol)."""
        text = [".text"]
        for lib_name, target in sorted(self.shadow.items()):
            text += [f".globl {US}p4rw_{lib_name}", f"{US}p4rw_{lib_name}:", f"\tjmp {US}p4rw_{target}"]
        asm = out_dir / "rwclean_aliases.s"
        asm.write_text("\n".join(text) + "\n")
        subprocess.run([self.args.cc, "-c", "-x", "assembler", str(asm), "-o", str(out_dir / "rwclean__aliases.o")], check=True)

    def weaken(self, objcopy, dst, defs, rename):
        names = sorted({rename[n] for n, t in defs.items() if t in "TtDdBbRr" and rename[n] in self.weak_new})
        if names:
            subprocess.run([objcopy, *[f"--weaken-symbol={n}" for n in names], str(dst)], check=True)
            self.stats["weakened"] = self.stats.get("weakened", 0) + len(names)

    def write_objects(self, objcopy, mapfile, out_dir, rename):
        """The layer's objects with the renames, and a second global function symbol (the library's name) at each function a library name shadows."""
        if COFF:
            for o, pre in zip(self.raw, self.objs):
                stem = RwClean.stem(o.name)
                subprocess.run([objcopy, f"--redefine-syms={mapfile}", str(pre), str(out_dir / f"rwclean__{stem}.o")], check=True)
            self.write_aliases(out_dir)
            return
        where = {}   # the layer's function name -> (object index, section, offset)
        for k, pre in enumerate(self.objs):
            out = subprocess.run(["nm", "-f", "sysv", "--defined-only", str(pre)], capture_output=True, text=True, check=True).stdout
            for line in out.splitlines():
                f = [x.strip() for x in line.split("|")]
                if len(f) >= 7 and f[2] in ("T", "t") and f[0] in self.shadow.values():
                    where[f[0]] = (k, f[6], int(f[1], 16))
        extra = {}
        for lib_name, target in self.shadow.items():
            if target not in where:
                raise SystemExit(f"p4rw_bind: clean layer: no definition of {target} to alias as {lib_name}")
            k, section, offset = where[target]
            extra.setdefault(k, []).append(f"--add-symbol=p4rw_{lib_name}={section}:0x{offset:x},global,function")
        for k, (o, pre) in enumerate(zip(self.raw, self.objs)):
            stem = RwClean.stem(o.name)
            subprocess.run([objcopy, f"--redefine-syms={mapfile}", *extra.get(k, []), str(pre), str(out_dir / f"rwclean__{stem}.o")], check=True)

    def report(self):
        print(f"p4rw_bind: clean layer: {len(self.raw)} objects, {len(self.owned_p3)} owned addresses, "
              f"{self.stats.get('weakened', 0)} library definitions of the layer's names weakened, {sum(len(v) for v in self.replaced.values())} library exports at owned addresses dropped, "
              f"{len(self.shadow)} library names for owned functions now symbols of the layer's", file=sys.stderr)
        for name, callers in sorted(self.callers.items()):
            print(f"p4rw_bind: clean layer: the library's {name} is the layer's {self.shadow[name]} (called by {', '.join(callers) or 'no library object'})", file=sys.stderr)
        for a3, v in sorted(self.replaced.items()):
            print(f"p4rw_bind: clean layer: 0x{a3:08x} replaces the library's {'/'.join(v)}", file=sys.stderr)
        for line in self.same_name:
            print("p4rw_bind: clean layer: " + line, file=sys.stderr)
        for line in self.mismatch:
            print("p4rw_bind: clean layer: the twin map disagrees: " + line, file=sys.stderr)


def check_shared_words(named):
    """A wrong address in the Persona 4 symbol files puts two variables on one word, and each then reads what the other wrote."""
    shared = {tuple(sorted(names)): a3 for a3, names in named.items() if len(names) > 1}
    wrong = {names: a3 for names, a3 in shared.items() if names not in SHARED_WORDS}
    if wrong:
        sys.exit("\n".join(f"p4rw_bind: {' and '.join(names)} are different variables bound to one word, 0x{a3:08x}: read the original's instructions for each and "
                           "correct the name in config/p4rw_fixes.txt" for names, a3 in wrong.items()))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--objects", required=True, help="file listing the raw library objects, one per line")
    ap.add_argument("--p4", required=True)
    ap.add_argument("--izanagi", required=True)
    ap.add_argument("--out-dir", required=True)
    ap.add_argument("--bindings", required=True)
    ap.add_argument("--objcopy", default="objcopy")
    ap.add_argument("--libc", default="/usr/lib32/libc.so.6")
    ap.add_argument("--coff", action="store_true", help="the objects are i686 COFF (Windows build): C symbols carry a leading underscore")
    ap.add_argument("--host-name", action="append", default=[], help="a host name no --host-lib exports (__ImageBase)")
    ap.add_argument("--rwclean-objects", help="file listing the raw objects of Izanagi's RenderWare clean layer, one per line (compiled with RWC_BIND_HEADER=bind/p3.h)")
    ap.add_argument("--rwclean-fns", help="config/rwclean/p3_fns.tsv: the clean layer's Persona 4 function ids and their Persona 3 addresses")
    ap.add_argument("--rwclean-src", help="the layer's src/rwclean: its `// FUN_` markers name the functions it owns")
    ap.add_argument("--cc", default="cc", help="the target's C compiler (COFF: assembles the jump thunks of rwclean__aliases.o)")
    ap.add_argument("--coff64", action="store_true", help="the objects are x86_64 COFF (the Windows x64 build): no symbol prefix")
    ap.add_argument("--nm", default="nm", help="nm for the COFF objects and host libraries (llvm-nm)")
    ap.add_argument("--host-lib", action="append", default=[], help="a host library whose exports are the host's names (COFF build; as gen_port tables)")
    a = ap.parse_args()
    global COFF, NM, US
    COFF, NM = a.coff or a.coff64, a.nm
    US = "" if a.coff64 else "_"
    objs = [Path(l) for l in Path(a.objects).read_text().splitlines() if l.strip()]
    res = Resolver(a.p4, a.izanagi)
    res.markers = read_markers(objs, res.syms)
    for name, a4 in read_func_aliases(objs).items():
        res.markers.setdefault(name, a4)
    host = host_names(a.libc, a.host_lib) | set(a.host_name)
    out_dir = Path(a.out_dir)
    out_dir.mkdir(parents=True, exist_ok=True)
    rwc = RwClean(a, out_dir) if a.rwclean_objects else None
    defs_all, undef_all = {}, set()
    per = {}
    for o in objs:
        d, u = nm(o)
        per[o] = (d, u)
        defs_all.update(d)
        undef_all |= u
    lib_defs = set(defs_all)
    if rwc:
        rwc.scan()
        for o in rwc.objs:
            d, u = nm(o)
            per[o] = (d, u)
            rwc.defs.update(d)
            defs_all.update(d)
            undef_all |= u
        rwc.owned_p4_names(res, lib_defs)
    undef_all -= set(defs_all)

    rename = {}
    for name in defs_all:
        rename[name] = "p4rw_" + name   # everything the library defines, port-looking helper names (p4_003bb5b0_eventorder) included
    if rwc:
        rwc.apply_renames(rename, per, objs)
    rows = []
    named = {}
    stats = {"E": 0, "F": 0, "D": 0, "U": 0, "host": 0, "port": 0}
    for name in sorted(undef_all):
        if name.startswith(PORT_PREFIXES):
            stats["port"] += 1
            continue
        if name.startswith(RwClean.P3DATA):
            # a data word of the clean layer's Persona 3 binding header: the name is already the Persona 3 address
            final = "p4rwc_D_" + name[len(RwClean.P3DATA):]
            rename[name] = final
            rows.append(("D", final, name[len(RwClean.P3DATA):].lower()))
            stats["D"] += 1
            continue
        r = res.p4addr(name)
        if r is None and name in host and name not in res.bound:
            stats["host"] += 1
            continue
        final = "p4rw_" + name
        rename[name] = final
        if name in res.bound:
            rows.append(("F", final, "%08x" % res.bound[name]))
            stats["F"] += 1
            continue
        if r is None:
            rows.append(("U", final, "?", "-", name))
            stats["U"] += 1
            continue
        a4, kind = r
        if kind == "func":
            a3 = res.p3code(a4)
            if a3 is None:
                rows.append(("U", final, "func", "%08x" % a4, name))
                stats["U"] += 1
            else:
                rows.append(("F", final, "%08x" % a3))
                stats["F"] += 1
        else:
            a3 = res.p3data(a4)
            if a3 is None:
                rows.append(("U", final, "data", "%08x" % a4, name))
                stats["U"] += 1
            else:
                rows.append(("D", final, "%08x" % a3))
                stats["D"] += 1
                if not DATA_NAME.match(name) and not GP_NAME.match(name):
                    named.setdefault(a3, []).append(name)
    check_shared_words(named)
    exports = {}
    for name, typ in defs_all.items():
        if typ not in "Tt":
            continue
        if rwc and rwc.handled(name):
            continue
        r = res.p4addr(name)
        if r is None or r[1] != "func":
            continue
        a3 = res.p3code(r[0])
        if a3 is not None:
            exports.setdefault(a3, []).append(name)
    if rwc:
        rwc.owned_exports(res, exports)
    for a3, names in sorted(exports.items()):
        # prefer the API name over the address-named one
        names.sort(key=lambda n: (bool(FUNC_NAME.match(n)), n))
        rows.append(("E", "%08x" % a3, "p4rw_" + names[0]))
        stats["E"] += 1
    if rwc:
        rows += [("O", "%08x" % a3) for a3 in sorted(rwc.owned_p3)]
    mapfile = out_dir / "rename.map"
    lines = []
    for k, v in sorted(rename.items()):
        if not COFF:
            lines.append(f"{k} {v}\n")
            continue
        for sym in sorted(raw.get(k, ())):
            new = (US if US and sym.startswith(US) else "") + v
            lines.append(f"{sym} {new}\n")
            if sym in refptrs:
                lines.append(f".refptr.{sym} .refptr.{new}\n")
    mapfile.write_text("".join(lines))
    for o in objs:
        m = re.search(r"(?:/decomp/|/obj64[wal]?/units2?/)(.+?)(?:\.64)?\.o(?:bj)?$", o.as_posix())
        rel = (m.group(1) if m else o.stem).replace("/", "__")
        dst = out_dir / (rel + ".o")
        own = rwc.library_map(o, per[o][0], rename, lines, out_dir) if rwc and COFF else None
        subprocess.run([a.objcopy, f"--redefine-syms={own or mapfile}", str(o), str(dst)], check=True)
        if rwc and not COFF:
            rwc.weaken(a.objcopy, dst, per[o][0], rename)
    if rwc:
        rwc.write_objects(a.objcopy, mapfile, out_dir, rename)
    Path(a.bindings).write_text("".join("\t".join(r) + "\n" for r in rows))
    print("p4rw_bind: " + ", ".join(f"{k} {v}" for k, v in stats.items()) + f"; {len(objs)} objects renamed into {out_dir}", file=sys.stderr)
    if rwc:
        rwc.report()


if __name__ == "__main__":
    main()
