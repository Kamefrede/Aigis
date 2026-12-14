#!/bin/sh
# Run the profile harness and write its transcripts: sh run.sh EXE OUTDIR PAIRS ["RUNNER ..."]
# (used by build.sh; for android on the build host: sh run.sh p3script_test OUTDIR PAIRS "qemu-aarch64-static")
set -eu
exe=${1:?exe}
out=${2:?out dir}
pairs=${3:-1000000}
runner=${4:-}
src=$(CDPATH= cd -- "$(dirname "$0")/../../.." && pwd)
mkdir -p "$out"
: > "$out/stderr.txt" # wine/xvfb noise goes to stderr.txt / runner.txt, never into a transcript:
: > "$out/runner.txt" # the program writes each transcript itself (-o FILE), so a runner's stdout lines can't land in it
rc=0
# runner intentionally word-splits (a fixed command such as "xvfb-run -a wine")
$runner "$exe" -o "$out/units.txt" units >> "$out/runner.txt" 2>> "$out/stderr.txt" || rc=1
$runner "$exe" -o "$out/scripts.txt" scripts "$src/tools/p3/tests/p3script" >> "$out/runner.txt" 2>> "$out/stderr.txt" || rc=1
$runner "$exe" -o "$out/corpus.txt" corpus "$pairs" 20261213 >> "$out/runner.txt" 2>> "$out/stderr.txt" || rc=1
$runner "$exe" -o "$out/vmcorpus.txt" vmcorpus "$src/tools/p3/tests/p3script/corpus.luau" >> "$out/runner.txt" 2>> "$out/stderr.txt" || rc=1
$runner "$exe" -o "$out/fpdirty.txt" fpdirty "$src/tools/p3/tests/p3script/corpus.luau" 100000 20261213 >> "$out/runner.txt" 2>> "$out/stderr.txt" || rc=1
$runner "$exe" bench > "$out/bench.txt" 2>> "$out/stderr.txt" || true
echo "run.sh: $exe rc=$rc"
exit $rc
