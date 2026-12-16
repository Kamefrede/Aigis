#!/usr/bin/env python3
"""No fused multiply-add in the port's own machine code.

    python tools/check_no_fma.py [--scope game|all] [--policy config/no_fma.json] [--objdump PATH] [--jobs N]
                                 [--min-fp N] [--summary FILE] [--objects-file FILE] [PATH...]

Why: the EE's float multiply and add are separate, individually rounded operations (include/p4pc/eefloat.h, docs/platform/numeric_determinism.md).
A fused multiply-add rounds once, so a compiler that contracts `a * b + c` gives other bits than the EE (and than the x64 build). The build passes
`-ffp-contract=off` for every target (cmake/sources/050-platform-flags.cmake, 080-port64-profile.cmake, zigbuild/core.zig, luau-zig/build.zig, the
mod tools), but a flag is a promise, not a proof: a new target, a Zig or LTO step, a vendored object or a changed flag list can drop it silently. This
tool disassembles the objects (and linked binaries) with llvm-objdump and fails when it finds a fused instruction:

  AArch64  fmadd fmsub fnmadd fnmsub (scalar) fmla fmls (vector and SVE) fmlal fmlsl fmad fmsb fnmad fnmsb fnmla fnmls
  x86      vfmadd* vfmsub* vfnmadd* vfnmsub* vfmaddsub* vfmsubadd* (FMA3, and the FMA4 forms)

PATH is a file (object, archive, shared object, executable) or a directory searched for them; --objects-file names the files one per line
instead (the build's own guard, cmake/sources/020-crt.cmake, passes the rewritten decomp units and the port objects of a profile). `--scope game` (default) checks what the port compiles
itself: the rewritten decomp units, the port and EE sources, Luau, the mod tools and the final executables of the build, selected by the globs in the
policy file; `--scope all` checks every object found. The policy's `allow` list names objects that may contain a fused instruction, each with its
reason (none is needed today: vendored libraries such as SDL and FFmpeg are not in the `game` scope).

A scan that finds no float arithmetic at all is not a pass: `--min-fp N` (default 1000 across the scan) fails with exit 2 when fewer scalar/packed
add/sub/mul/div/sqrt instructions were seen, which is what an empty directory, a stripped file or a wrong objdump looks like.

Exit: 0 no fused instruction; 1 at least one; 2 the check could not run (no objdump for the architecture, nothing to scan, too few float instructions).
The summary (JSON) lists files, instructions, float-instruction counts per architecture and every hit (file, function, instruction).
"""
import argparse
import concurrent.futures
import fnmatch
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parent.parent
DEFAULT_POLICY = ROOT / 'config' / 'no_fma.json'
NO_WINDOW = getattr(subprocess, 'CREATE_NO_WINDOW', 0)

FUSED = re.compile(
    r'^(?:fmadd|fmsub|fnmadd|fnmsub|fmla|fmls|fmlal2?|fmlsl2?|fmad|fmsb|fnmad|fnmsb|fnmla|fnmls'
    r'|vfmadd\w*|vfmsub\w*|vfnmadd\w*|vfnmsub\w*|vfmaddsub\w*|vfmsubadd\w*'
    r'|vfma\.f\d+|vfms\.f\d+|vfnma\.f\d+|vfnms\.f\d+)$')   # (32-bit ARM VFPv4/NEON; the Vita's VFPv3 has none: vmla/vmls are not fused)
FLOAT = re.compile(r'^(?:f(?:add|sub|mul|div|sqrt)|v?(?:add|sub|mul|div|sqrt)(?:ss|sd|ps|pd)|v(?:add|sub|mul|div|sqrt)\.f(?:32|64))$')
INSN = re.compile(r'^\s*[0-9a-f]+:\s*\t([^\s]+)(?:\s+(.*))?$')
SYMBOL = re.compile(r'^[0-9a-f]+ <(.+)>:$')
FILE_FORMAT = re.compile(r'file format (\S+)')
SUFFIXES = ('.o', '.obj', '.a', '.so', '.dll', '.exe', '.dylib')
SKIP_DIRS = {'CMakeFiles/3.', '.git', 'zig-cache', 'zig-global-cache', '.zig-cache'}


class ToolError(Exception):
    pass


def find_objdump(explicit=None):
    candidates = [explicit, os.environ.get('P4PC_OBJDUMP')]
    for name in ('llvm-objdump', 'llvm-objdump-19', 'llvm-objdump-18', 'llvm-objdump-20', 'llvm-objdump-17'):
        candidates.append(shutil.which(name))
    for var in ('ANDROID_NDK_HOME', 'ANDROID_NDK_ROOT', 'ANDROID_NDK'):
        base = os.environ.get(var)
        if base:
            candidates += [str(p) for p in Path(base).glob('toolchains/llvm/prebuilt/*/bin/llvm-objdump*') if p.suffix in ('', '.exe')]
    for c in candidates:
        if c and Path(c).exists():
            return str(c)
    raise ToolError('no llvm-objdump found (set --objdump or P4PC_OBJDUMP)')


def parse(text):
    """One objdump listing -> (instruction count, float count, fused hits [(function, instruction)], formats seen)."""
    count = floats = 0
    hits = []
    formats = set()
    function = '?'
    for line in text.splitlines():
        m = INSN.match(line)
        if m:
            count += 1
            op = m.group(1)
            if op in ('rex', 'rex.W', 'data16', 'lock', 'repz', 'repnz', 'notrack', 'bnd') and m.group(2):
                op = m.group(2).split(None, 1)[0]
            if FUSED.match(op):
                hits.append((function, line.strip().replace('\t', ' ')))
            elif FLOAT.match(op):
                floats += 1
            continue
        m = SYMBOL.match(line)
        if m:
            function = m.group(1)
            continue
        m = FILE_FORMAT.search(line)
        if m:
            formats.add(m.group(1))
    return count, floats, hits, formats


def disassemble(objdump, path):
    proc = subprocess.run([objdump, '-d', '--no-show-raw-insn', str(path)], stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                          creationflags=NO_WINDOW)
    text = proc.stdout.decode('utf-8', 'replace')
    if proc.returncode != 0 and not text.strip():
        raise ToolError('%s: llvm-objdump failed: %s' % (path, proc.stderr.decode('utf-8', 'replace').strip()[:200]))
    return text


def scan_file(args):
    objdump, path = args
    return str(path), parse(disassemble(objdump, path))


def load_policy(path):
    if path is None or not Path(path).is_file():
        return {'scopes': {'game': ['**'], 'all': ['**']}, 'allow': []}
    return json.loads(Path(path).read_text(encoding='utf-8'))


def matches(rel, globs):
    return any(fnmatch.fnmatchcase(rel, g) or fnmatch.fnmatchcase('/' + rel, g) for g in globs)


def collect(paths, globs):
    files = []
    for top in paths:
        top = Path(top)
        if top.is_file():
            files.append((top, top.as_posix()))
            continue
        for dirpath, dirnames, filenames in os.walk(top):
            dirnames[:] = [d for d in dirnames if d not in ('.git', 'zig-cache', 'zig-global-cache', '.zig-cache')]
            for name in filenames:
                p = Path(dirpath) / name
                rel = p.relative_to(top).as_posix()
                executable = '.' not in name and os.access(p, os.X_OK) and not p.is_symlink()
                if p.suffix in SUFFIXES or (executable and p.stat().st_size > 4096 and _is_elf_or_macho(p)):
                    if matches(rel, globs):
                        files.append((p, rel))
    return files


def _is_elf_or_macho(path):
    try:
        with open(path, 'rb') as f:
            magic = f.read(4)
    except OSError:
        return False
    return magic == b'\x7fELF' or magic in (b'\xcf\xfa\xed\xfe', b'\xca\xfe\xba\xbe', b'MZ\x90\x00')


def run(paths, scope='game', policy_path=DEFAULT_POLICY, objdump=None, jobs=None, min_fp=1000, objects_file=None):
    policy = load_policy(policy_path)
    globs = policy.get('scopes', {}).get(scope)
    if globs is None:
        raise ToolError('policy has no scope %r' % scope)
    tool = find_objdump(objdump)
    files = collect(paths, globs)
    if objects_file:
        for line in Path(objects_file).read_text(encoding='utf-8').splitlines():
            line = line.strip()
            if line:
                if not Path(line).is_file():
                    raise ToolError('%s names %s, which is not a file' % (objects_file, line))
                files.append((Path(line), Path(line).as_posix()))
    if not files:
        raise ToolError('no object files match scope %r under %s' % (scope, ' '.join(map(str, paths))))
    jobs = jobs or int(os.environ.get('P4PC_JOBS') or 0) or min(4, os.cpu_count() or 1)
    allow = policy.get('allow', [])
    result = {'scope': scope, 'objdump': tool, 'files': 0, 'instructions': 0, 'float_instructions': 0, 'formats': {}, 'hits': [], 'allowed': []}
    rels = {str(p): rel for p, rel in files}
    with concurrent.futures.ThreadPoolExecutor(max_workers=jobs) as pool:
        for name, (count, floats, hits, formats) in pool.map(scan_file, [(tool, p) for p, _ in files]):
            rel = rels[name]
            result['files'] += 1
            result['instructions'] += count
            result['float_instructions'] += floats
            for fmt in formats:
                result['formats'][fmt] = result['formats'].get(fmt, 0) + 1
            reasons = [a for a in allow if matches(rel, [a['glob']])]
            for function, insn in hits:
                record = {'file': rel, 'function': function, 'instruction': insn}
                if reasons:
                    record['reason'] = reasons[0].get('reason', '')
                    result['allowed'].append(record)
                else:
                    result['hits'].append(record)
    result['min_fp'] = min_fp
    return result


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    parser.add_argument('paths', nargs='*')
    parser.add_argument('--objects-file')
    parser.add_argument('--scope', default='game')
    parser.add_argument('--policy', default=str(DEFAULT_POLICY))
    parser.add_argument('--objdump')
    parser.add_argument('--jobs', type=int)
    parser.add_argument('--min-fp', type=int, default=1000)
    parser.add_argument('--summary')
    args = parser.parse_args(argv)
    if not args.paths and not args.objects_file:
        parser.error('give PATH... or --objects-file')
    try:
        result = run(args.paths, args.scope, args.policy, args.objdump, args.jobs, args.min_fp, args.objects_file)
    except ToolError as err:
        print('check_no_fma: %s' % err, file=sys.stderr)
        return 2

    if args.summary:
        Path(args.summary).write_text(json.dumps(result, indent=1) + '\n', encoding='utf-8')
    for hit in result['hits'][:40]:
        print('check_no_fma: FUSED %s in %s: %s' % (hit['instruction'], hit['function'], hit['file']))
    if len(result['hits']) > 40:
        print('check_no_fma: ... %d more' % (len(result['hits']) - 40))
    print('check_no_fma: scope=%s files=%d instructions=%d float_instructions=%d formats=%s fused=%d allowed=%d' % (
        result['scope'], result['files'], result['instructions'], result['float_instructions'],
        ','.join(sorted(result['formats'])) or '-', len(result['hits']), len(result['allowed'])))
    if result['hits']:
        return 1
    if result['float_instructions'] < args.min_fp:
        print('check_no_fma: only %d float instructions seen (--min-fp %d): the scan did not see the code it should' % (
            result['float_instructions'], args.min_fp), file=sys.stderr)
        return 2
    return 0


if __name__ == '__main__':
    sys.exit(main())
