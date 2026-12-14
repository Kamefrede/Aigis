#!/bin/bash
# Stage 0b host tests (docs/p3/MODPROOF.md): the canonical codecs, capability manifests, the three contract stubs and their linked
# test client, on the four desktop targets (x64 = l64, lx = i386, w64 and w32 under Wine), plus the Python side of the harness.
# Run in the p4pc-ci image from the repository root:
#   podman run --rm -v "$PWD":/s -w /s localhost/p4pc-ci bash tools/p3/tests/modproof_host.sh [x64 lx w64 w32]
#   MODPROOF_BLESS=1 ...   rewrite tools/p3/tests/modproof/golden/*.txt from the first target (review the diff before committing)
# Exit 0 = every check ok and every transcript byte-identical to its golden file on every target.
set -u
TARGETS=${*:-x64 lx w64 w32}
out=${TMPDIR:-/tmp}/modproof_host.$$
mkdir -p "$out"
rc=0
G=tools/p3/tests/modproof/golden
GOLDEN="plan-refusal child-interrupt-terminal save-load-cancel generation-retire retry-stale-token capabilities stub-bounds joint-handshake"
RC=tools/p3/tests/modproof/receipts
SRC="tools/p3/tests/modstub_client.c src/platform/mod/modwire.c src/platform/mod/modcaps.c src/platform/mod/modcodec.c
     src/platform/mod/modbroker.c src/platform/mod/modpub.c src/platform/mod/modstate.c src/platform/content_digest.c"
python3 tools/p3/modcaps_gen.py --check || rc=1
python3 tools/p3/modschema_gen.py --check || rc=1; python3 tools/p3/modschema_gen.py --selftest || rc=1   # the data schema (A1): table vs schema.txt; with decomp/ checked out, schema.txt vs the pin
first=""
for tg in $TARGETS; do
  case $tg in
    x64) CC="clang"; RUN=""; EXE=bin ;;
    lx)  CC="clang --target=i386-linux-gnu -m32"; RUN=""; EXE=bin ;;
    w64) CC=/opt/llvm-mingw/bin/x86_64-w64-mingw32-clang; RUN=wine; EXE=exe ;;
    w32) CC=/opt/llvm-mingw/bin/i686-w64-mingw32-clang; RUN=wine; EXE=exe ;;
    *) echo "unknown target $tg"; rc=2; continue ;;
  esac
  if [ "$RUN" = wine ]; then
    export WINEPREFIX=/tmp/wp-modproof-$tg WINEDEBUG=-all WINEDLLOVERRIDES="winedbg.exe=d;mscoree,mshtml=" LANG=C.UTF-8
    [ -d "$WINEPREFIX" ] || timeout -s KILL 300 wineboot --init < /dev/null > /dev/null 2>&1
  fi
  bin="$out/modstub_client.$tg.$EXE"
  if ! $CC -std=gnu11 -O1 -g1 -Wall -Wextra -Werror -Iinclude -Isrc/platform/mod -o "$bin" $SRC 2> "$out/cc.$tg.log"; then
    echo "modstub_client[$tg]: compile failed"; tail -30 "$out/cc.$tg.log"; rc=1; continue
  fi
  d="$out/$tg"; mkdir -p "$d"
  r=$($RUN "$bin" units 2>&1); x=$?; r=$(echo "$r" | tr -d '\r')
  echo "modstub_client[$tg] units: rc=$x: $(echo "$r" | tail -1)"; [ $x = 0 ] || { echo "$r" | grep FAIL | head -20; rc=1; }
  for g in $GOLDEN; do
    $RUN "$bin" golden $g 2>&1 | tr -d '\r' > "$d/$g.txt"
    if [ -n "${MODPROOF_BLESS:-}" ] && [ -z "$first" ]; then mkdir -p $G; cp "$d/$g.txt" "$G/$g.txt"; fi
    if cmp -s "$d/$g.txt" "$G/$g.txt"; then echo "  [$tg] golden $g: identical ($(wc -l < "$d/$g.txt") lines)"
    else echo "  [$tg] golden $g: DIFFERS"; diff "$G/$g.txt" "$d/$g.txt" | head -20; rc=1; fi
  done
  $RUN "$bin" vectors 2>&1 | tr -d '\r' > "$d/vectors.tsv"
  if [ -n "${MODPROOF_BLESS:-}" ] && [ -z "$first" ]; then cp "$d/vectors.tsv" tools/p3/tests/modproof/vectors.tsv; fi
  cmp -s "$d/vectors.tsv" tools/p3/tests/modproof/vectors.tsv && echo "  [$tg] vectors: identical" || { echo "  [$tg] vectors: DIFFER"; rc=1; }
  # the Python codec writes receipts and need documents; this target's C decoder must accept the good ones and refuse the bad
  if [ -z "$first" ]; then python3 tools/p3/modwire.py --write-fixtures "$out/fx" || rc=1; fi
  for f in "$out"/fx/ok-*.p3mw; do
    v=$($RUN "$bin" validate "$f" 2>&1); x=$?; v=$(echo "$v" | tr -d '\r'); [ $x = 0 ] || { echo "  [$tg] python fixture refused: $v"; rc=1; }
  done
  for f in "$out"/fx/bad-*.p3mw; do
    v=$($RUN "$bin" validate "$f" 2>&1); x=$?; v=$(echo "$v" | tr -d '\r'); [ $x != 0 ] || { echo "  [$tg] bad python fixture accepted: $f"; rc=1; }
    want=$(cat "${f%.p3mw}.want"); echo "$v" | grep -q "REFUSED $want " || { echo "  [$tg] $f: want $want, got: $v"; rc=1; }
  done
  # REAL receipts: the archived 0b run's 108 receipts (byte-identical to the evidence: sha256 list) decode in this target's C codec
  if [ -z "$first" ]; then (cd $RC && sha256sum -c --quiet 0b-e9784f7.sha256 >/dev/null 2>&1) || { echo "  archived receipts changed"; rc=1; }; fi
  nr=0; for f in $RC/*/*/*.p3mw; do
    v=$($RUN "$bin" validate "$f" 2>&1); x=$?; [ $x = 0 ] || { echo "  [$tg] real receipt refused: $v" | tr -d '\r'; rc=1; }; nr=$((nr+1))
  done
  echo "  [$tg] real receipts: $nr decoded by C"
  # the P3MW strictness corpus: C gives the same code at the same offset as Python for every document
  if [ -z "$first" ]; then python3 tools/p3/modwire.py --write-corpus "$out/corpus.tsv" > /dev/null || rc=1; fi
  v=$($RUN "$bin" corpus "$out/corpus.tsv" 2>&1 | tr -d '\r'); x=$?
  echo "  [$tg] $(echo "$v" | tail -1)"; [ $x = 0 ] && echo "$v" | grep -q ", 0 differ" || { echo "$v" | head -20; rc=1; }
  if [ -z "$first" ]; then python3 tools/p3/modproof.py needs-fixtures "$out/nd" > /dev/null || rc=1; fi
  while IFS=$'\t' read -r name t p want; do
    got=$($RUN "$bin" need "$t" "$p" "$out/nd/$name.need" 2>&1 | tr -d '\r')
    [ "$got" = "$want" ] || { echo "  [$tg] need $name ($t/$p): C says '$got', Python '$want'"; rc=1; }
  done < "$out/nd/expect.tsv"
  echo "  [$tg] capability checks: C = Python on $(wc -l < "$out/nd/expect.tsv") need documents"
  echo "  [$tg] python fixtures: $(ls "$out"/fx/ok-*.p3mw | wc -l) accepted, $(ls "$out"/fx/bad-*.p3mw | wc -l) refused as expected"
  [ -n "$first" ] || first=$tg
  unset WINEPREFIX
done
python3 tools/p3/modwire.py --check-vectors tools/p3/tests/modproof/vectors.tsv || rc=1
python3 tools/p3/modwire.py --check-corpus "$out/corpus.tsv" || rc=1
python3 - "$RC" <<'PY' || rc=1
import sys, glob
sys.path.insert(0, "tools/p3")
import modwire
n = bad = 0
for f in sorted(glob.glob(sys.argv[1] + "/*/*/*.p3mw")):
    b = open(f, "rb").read()
    d, v, fmt, root = modwire.decode(b)
    n += 1
    if modwire.encode(d, v, root, fmt) != b:
        print("python: real receipt %s does not re-encode to its bytes" % f); bad += 1
print("python: %d real receipts decoded and re-encoded byte for byte, %d failed" % (n, bad))
sys.exit(1 if bad or not n else 0)
PY
python3 tools/p3/modproof_schema.py selftest || rc=1
python3 tools/p3/modproof.py selftest || rc=1
ORPHEUS_MODS_FUZZ=${ORPHEUS_MODS_FUZZ:-300} bash tools/p3/tests/orpheus_mods.sh $TARGETS || rc=1   # orpheus-mods (o1-tool): golden tests + parity with modplan.c per target
echo "modproof_host: $([ $rc = 0 ] && echo PASS || echo FAIL) (targets: $TARGETS)"
exit $rc
