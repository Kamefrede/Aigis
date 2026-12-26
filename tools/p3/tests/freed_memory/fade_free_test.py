#!/usr/bin/env python3
"""A fight starts while a wall between the camera and the hero is fading: BATTLE_TEARDOWN ends the wall's task, its fades end two frames later, and the floor's
nodes are freed in the same frame. The fade's end wrote NULL into the freed node (found by the port's heap check).

Real code: the game's task lists (kwlnTask.c), the two fades (k_dungeon.c), K_Clump_FreeState (k_clump.c) and MT_Scene_DestroyRes (mt_scene.c), with the
"fades1" rows of config/mirror_fixes_late.txt. A fade of each of the nine lists and of a whole model, at every age from its first frame to after its end, with
the wall's task ending before the floor, after it and not at all; a second wall that stays has to fade to its end. 32 bit, the game's headers are.
Without the rows the test has to fail, and with any one of them taken out too.
  fade_free_test.py [--before]      from the repository root; P4_DECOMP or ./decomp"""
from pathlib import Path
import os
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[4]
here = Path(__file__).resolve().parent
dec = Path(os.environ.get('P4_DECOMP', root / 'decomp'))
read = lambda p: p.read_text(encoding='utf-8', errors='surrogateescape')
UNITS = ['src/Kernel/Kwln/kwlnTask.c', 'src/Kosaka/Field/k_dungeon.c', 'src/Kosaka/k_clump.c', 'src/Scene/mt_scene.c']
rows = [r for r in (l.rstrip('\r').split('\t') for l in read(root / 'config/mirror_fixes_late.txt').split('\n')) if len(r) > 3 and r[3].startswith('fades1:')]
assert len(rows) == 7 and {r[0] for r in rows} == set(UNITS), 'fade_free_test: the fades1 rows are gone: %d' % len(rows)
un = lambda s: s.replace('\\n', '\n').replace('\\t', '\t')


def build(tmp, name, use):
    objs = []
    for unit in UNITS:
        text = read(dec / unit)
        for r in rows:
            assert r[0] != unit or text.count(un(r[1])) == int((r[4:] or ['1'])[0] or 1), 'fade_free_test: a row does not fit: ' + r[1][:80]
        for r in use:
            if r[0] == unit:
                text = text.replace(un(r[1]), un(r[2]))
        c = Path(tmp, name + '-' + Path(unit).name)
        c.write_text(text.replace('typedef int (*code)(...);', 'typedef int (*code)();'), encoding='utf-8', errors='surrogateescape')
        objs.append(str(c)[:-2] + '.o')
        subprocess.run(FLAGS + ['-I' + str((dec / unit).parent), '-c', str(c), '-o', objs[-1]], check=True, cwd=root)
    exe = str(Path(tmp, name))
    subprocess.run(FLAGS + [str(here / 'fade_free_test.c')] + objs + ['-no-pie', '-Wl,--gc-sections,--allow-multiple-definition', '-o', exe], check=True, cwd=root)
    r = subprocess.run([exe], timeout=60, stdout=subprocess.PIPE, encoding='utf-8')
    r.stdout = '\n'.join(l for l in r.stdout.split('\n') if not l.startswith('delete field model data'))   # the game's own line
    return r


FLAGS = [os.environ.get('CC', 'clang'), '-m32', '-std=gnu89', '-O1', '-g', '-w', '-fno-strict-aliasing', '-ferror-limit=0', '-Wno-error=incompatible-pointer-types', '-Wno-int-conversion', '-Wno-return-mismatch',
         '-Wno-implicit-function-declaration', '-ffunction-sections', '-fdata-sections', '-fms-extensions', '-fno-builtin', '-I' + str(root / 'include'), '-I' + str(dec / 'include'), '-I' + str(dec / 'src')]
with tempfile.TemporaryDirectory() as tmp:
    r = build(tmp, 'before', [])
    print('without the rows: rc %d %s' % (r.returncode, r.stdout.strip()))
    if '--before' in sys.argv:
        sys.exit(r.returncode != 0)
    if r.returncode != 1 or 'a freed block was written' not in r.stdout:
        sys.exit('fade_free_test: the test does not see the fault')
    for i, row in enumerate(rows):
        if 'p3_task_first(s32 list)   /*' in row[2]:
            continue   # the way into the task lists: nothing links without it
        less = [x for x in rows if x is not row]
        if 'void p3_fades_leave_nodes(const void* clumpState)   /*' in row[2]:   # this row brings the functions too: only its own change is taken out
            less.append(row[:2] + [row[2].replace('if (work->modelFld != NULL) work->modelFld->fadeTask', 'work->modelFld->fadeTask')] + row[3:])
        r = build(tmp, 'without%d' % i, less)
        print('without row %d (%s): rc %d %s' % (i + 1, row[0].split('/')[-1], r.returncode, r.stdout.strip()))
        if r.returncode == 0:
            sys.exit('fade_free_test: nothing misses this row')
    r = build(tmp, 'after', rows)
    print(r.stdout.strip())
    sys.exit(r.returncode != 0)
