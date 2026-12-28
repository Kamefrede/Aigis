#!/usr/bin/env python3
"""A movie waits for the end of a fade that plays a cut-in, and closes Rt2d in the same flip: the cut-in's task is still in the list of ending tasks and destroys its
animation a flip later, when Rt2d's free lists are gone (a NULL list: a crash on the port, a harmless read on the PS2).

Real code: the task lists (kwlnTask.c), the fades (h_fade.c), the cut-in task (h_cutin.c, in uttmx.c) and the movie player (h_sfdply.c), with the "cutin1" rows of
config/mirror_fixes_late.txt. Each fade type with a cut-in and one without, out and in, with the movie's task starting at every tick around it. 32 bit, the
game's headers are. Without the rows, and with the call taken out, the test has to fail.
  cutin_movie_test.py      from the repository root; P4_DECOMP or ./decomp"""
from pathlib import Path
import os
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[4]
here = Path(__file__).resolve().parent
dec = Path(os.environ.get('P4_DECOMP', root / 'decomp'))
read = lambda p: p.read_text(encoding='utf-8', errors='surrogateescape')
un = lambda s: s.replace('\\n', '\n').replace('\\t', '\t')
UNITS = ['src/Kernel/Kwln/kwlnTask.c', 'src/h_fade.c', 'src/uttmx.c', 'src/h_sfdply.c']
PART = '#include "../src/h_cutin.c"'
late = [r for r in (l.rstrip('\r').split('\t') for l in read(root / 'config/mirror_fixes_late.txt').split('\n')) if len(r) > 3]
rows = [r for r in late if r[3].startswith('cutin1:')]
lists = [r for r in late if 'KwlnTask* p3_task_first(s32 list)   /*' in r[2]]      # the way into the task lists, a fades1 row
assert sorted(r[0] for r in rows) == ['src/h_sfdply.c', 'src/uttmx.c'] and len(lists) == 1, 'cutin_movie_test: the rows are gone'
FLAGS = [os.environ.get('CC', 'clang'), '-m32', '-std=gnu89', '-O1', '-g', '-w', '-fno-strict-aliasing', '-ferror-limit=0', '-Wno-error=incompatible-pointer-types', '-Wno-int-conversion', '-Wno-return-mismatch',
         '-Wno-implicit-function-declaration', '-ffunction-sections', '-fdata-sections', '-fms-extensions', '-fno-builtin', '-I' + str(root / 'include'), '-I' + str(dec / 'include'), '-I' + str(dec / 'src')]


def build(tmp, name, use):
    objs = []
    for unit in UNITS:
        text = read(dec / unit)
        if unit == 'src/uttmx.c':
            assert text.count(PART) == 1
            text = text.replace(PART, read(dec / 'src/h_cutin.c'))
        for r in use + lists:
            if r[0] == unit:
                assert text.count(un(r[1])) == 1, 'cutin_movie_test: a row does not fit: ' + r[1][:80]
                text = text.replace(un(r[1]), un(r[2]))
        c = Path(tmp, name + '-' + Path(unit).name)
        c.write_text(text.replace('typedef int (*code)(...);', 'typedef int (*code)();'), encoding='utf-8', errors='surrogateescape')
        objs.append(str(c)[:-2] + '.o')
        subprocess.run(FLAGS + ['-I' + str((dec / unit).parent), '-c', str(c), '-o', objs[-1]], check=True, cwd=root)
    # what the test never looks at does nothing: the drawing, the pads, the sound
    exe = str(Path(tmp, name))
    link = FLAGS + [str(here / 'cutin_movie_test.c')] + objs + ['-no-pie', '-Wl,--gc-sections,--allow-multiple-definition', '-o', exe]
    missing = sorted(set(l.split("undefined reference to `")[1].split("'")[0] for l in subprocess.run(link, stderr=subprocess.PIPE, encoding='utf-8', errors='replace', cwd=root).stderr.split('\n')
                         if 'undefined reference to `' in l))
    if missing:
        quiet = Path(tmp, name + '-quiet.c')
        quiet.write_text(''.join('int %s() { return 0; }\n' % m for m in missing if m not in ('strcmp', 'strcpy', 'memcpy', 'memset', 'printf')))
        subprocess.run(link[:-2] + [str(quiet), '-o', exe], check=True, cwd=root)
    if '--stubs' in sys.argv:
        print(' '.join(missing))
    return subprocess.run([exe], timeout=60, stdout=subprocess.PIPE, encoding='utf-8')


last = lambda r: ([l for l in r.stdout.split('\n') if l.startswith(('FAIL', 'a movie', 'assert'))] or ['nothing said'])[-1]
with tempfile.TemporaryDirectory() as tmp:
    for name, use in (('without the rows', []), ('without the call', [r for r in rows if r[0] == 'src/uttmx.c'])):
        r = build(tmp, name.replace(' ', '-'), use)
        print('%s: rc %d %s' % (name, r.returncode, last(r)))
        if r.returncode != 1 or 'cut-in' not in last(r):
            sys.exit('cutin_movie_test: the test does not see the fault')
    r = build(tmp, 'after', rows)
    print('rc %d %s' % (r.returncode, last(r)))
    sys.exit(r.returncode != 0)
