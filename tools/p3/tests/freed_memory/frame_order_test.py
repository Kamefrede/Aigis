#!/usr/bin/env python3
"""The game destroys a frame first and then the atomic that still hangs on it, in three units: RwFrameDestroy gives the page of the frame pool back when it was the
last frame in it, and RpAtomicDestroy then writes the frame's empty list into freed memory (found by the port's heap check).

Real code: eff_afpack.c (an effect's afterimages: the model goes, the effect has run out), k_draw.c (the status circle), bpe_main.c (the town's icon), with the "order1"
rows of config/mirror_fixes_late.txt. 32 bit, the game's headers are. Without its row every unit has to fail.
  frame_order_test.py      from the repository root; P4_DECOMP or ./decomp"""
from pathlib import Path
import os
import re
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[4]
here = Path(__file__).resolve().parent
dec = Path(os.environ.get('P4_DECOMP', root / 'decomp'))
read = lambda p: p.read_text(encoding='utf-8', errors='surrogateescape')
UNITS = ['src/Graphics/Effect/eff_afpack.c', 'src/Kosaka/k_draw.c', 'src/Main/Battle/Cmd/bpe_main.c']
late = [r for r in (l.rstrip('\r').split('\t') for l in read(root / 'config/mirror_fixes_late.txt').split('\n')) if len(r) > 3]
rows = {r[0]: r for r in late if r[3].startswith('order1:')}
assert sorted(rows) == sorted(UNITS), 'frame_order_test: the order1 rows are gone: %s' % sorted(rows)
un = lambda s: s.replace('\\n', '\n').replace('\\t', '\t')
FLAGS = [os.environ.get('CC', 'clang'), '-m32', '-std=gnu89', '-O1', '-g', '-w', '-fno-strict-aliasing', '-ferror-limit=0', '-Wno-error=incompatible-pointer-types', '-Wno-int-conversion', '-Wno-return-mismatch',
         '-Wno-implicit-function-declaration', '-ffunction-sections', '-fdata-sections', '-fms-extensions', '-fno-builtin'] + \
        ['-I' + str(p) for p in (root / 'include', dec / 'include', dec / 'src')]


def build(tmp, unit, fixed):
    row = rows[unit]
    text = read(dec / unit)
    n = int((row[4:] or ['1'])[0] or 1)
    assert text.count(un(row[1])) == n, 'frame_order_test: the row of %s fits %d places, not %d' % (unit, text.count(un(row[1])), n)
    if fixed:
        text = text.replace(un(row[1]), un(row[2]))
    name = Path(unit).stem + ('-after' if fixed else '-before')
    c = Path(tmp, name + '.c')
    c.write_text(text.replace('typedef int (*code)(...);', 'typedef int (*code)();') + '\n#include "%s"\n' % (here / 'frame_order_test.c').as_posix(), encoding='utf-8', errors='surrogateescape')
    exe = str(Path(tmp, name))
    subprocess.run(FLAGS[:1] + ['-I' + str(Path(tmp, 'inc'))] + FLAGS[1:] + ['-DORDER_UNIT=%d' % (UNITS.index(unit) + 1), '-I' + str((dec / unit).parent), str(c), '-no-pie', '-Wl,--gc-sections,--allow-multiple-definition', '-o', exe], check=True, cwd=root)
    return subprocess.run([exe], timeout=60, stdout=subprocess.PIPE, encoding='utf-8')


# nobody else in the game has that order: a call that destroys an atomic right behind the one that destroys its frame
bad = 0
for p in sorted((dec / 'src').rglob('*.c')):
    if '/rw/' in p.as_posix():
        continue
    unit, text = p.relative_to(dec).as_posix(), read(p)
    for r in late:
        if r[0] == unit:
            text = text.replace(un(r[1]), un(r[2]))
    for m in re.finditer(r'(?:FUN|func)_004caf80\([^;]*\);\s*(?:thunk_)?(?:FUN|func)_(?:00491a80|00474630)\(', text):
        print('frame_order_test: %s:%d destroys the frame first' % (unit, text.count('\n', 0, m.start()) + 1))
        bad = 1
with tempfile.TemporaryDirectory() as tmp:
    # three headers of the result screen hold vertices the console aligns to 16 bytes: their size lines can't hold here, and no function under test uses them
    for h in ('Main/OpEd/op_fade_mid.h', 'Main/Battle/Result/br_hero.h', 'Main/Battle/Result/br_root.h'):
        q = Path(tmp, 'inc', h)
        q.parent.mkdir(parents=True, exist_ok=True)
        q.write_text(re.sub(r'typedef char \w+_size_must_be_\w+\s*\[[^;]*;', '', read(dec / 'include' / h)), encoding='utf-8', errors='surrogateescape')
    for unit in UNITS:
        r = build(tmp, unit, False)
        print('%s without its row: rc %d %s' % (unit.split('/')[-1], r.returncode, r.stdout.strip().split('\n')[0]))
        if r.returncode != 1 or 'a freed block was written' not in r.stdout or 'written 0 times' in r.stdout.split('\n')[0]:
            sys.exit('frame_order_test: the test does not see the fault in ' + unit)
        r = build(tmp, unit, True)
        print(r.stdout.strip())
        bad |= r.returncode != 0
sys.exit(bad)
