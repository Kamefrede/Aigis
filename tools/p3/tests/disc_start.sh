#!/bin/bash
# The desktop start with a disc image that is not the disc (docs/platform/disc_check.md): runs a built Linux p3pc (i386 or x86-64) on THIS build host, in the p4pc-ci container, with P4PC_ISO naming
# images that are wrong in each way, and checks that it says why, in the sentence of the check, and ends with exit code 1 before the game's image loader (image.c: "open image") is reached.
#
#   tools/p3/tests/disc_start.sh BINARY [--iso HOSTPATH] [--work DIR] [--no-land-gate]
#
# BINARY  the p3pc of a build on this host (e.g. ~/orpheus/orpheus-<home>/build/p3pc). --iso: the real disc image of the host (read-only); the cut copies of it are made as sparse files in the work
#         directory ($HOME/orpheus/disc-start-test, reused by every run, never emptied). Without --iso only the synthetic images are used.
# The host's rules are rbuild.sh's: ~/orpheus/.build.lock held (rc 3 when taken), no start beside an Izanagi land check (rc 3), niced, idle I/O class, 2 CPUs, 2 GB, no network; only ~/orpheus is written.
# Exit 0 = every case behaved. With --iso the real disc is also started (a good one): the check passes and the loader goes on past it (the run is ended after 20 s; exit 124 / 137 is the normal end).
set -u
BIN=${1:-}
[ -n "$BIN" ] && shift
ISO=
GATE=1
O=$HOME/orpheus
W=$O/disc-start-test
ROOT=$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)
while [ $# -gt 0 ]; do
  case $1 in
    --iso) ISO=$2; shift 2 ;;
    --work) W=$2; shift 2 ;;
    --no-land-gate) GATE=0; shift ;;
    *) echo "unknown option $1" >&2; exit 2 ;;
  esac
done
[ -x "$BIN" ] || { echo "usage: disc_start.sh BINARY [--iso HOSTPATH] [--work DIR] [--no-land-gate]"; exit 2; }
case $BIN in "$O"/*) ;; *) echo "disc_start.sh: the binary has to be under ~/orpheus (it is mounted into the container): $BIN" >&2; exit 2 ;; esac
case $W in "$O"/*) ;; *) echo "disc_start.sh: the work directory has to be under ~/orpheus: $W" >&2; exit 2 ;; esac
[ -f "$O/storage.conf" ] && export CONTAINERS_STORAGE_CONF=$O/storage.conf
mkdir -p "$W" || exit 2
exec 9>> "$O/.build.lock"
flock -n 9 || { echo "disc_start.sh: another Orpheus build holds ~/orpheus/.build.lock: nothing was run"; exit 3; }
if [ $GATE = 1 ]; then
  gate=$(LAND_GATE=1 GATE_ONLY=1 bash "$ROOT/tools/p3/remote/rbuild-probe.sh" 2> /dev/null | tail -1)
  case $gate in BUSY*) echo "disc_start.sh: ${gate#BUSY }: nothing was run"; exit 3 ;; esac
fi
# the images: synthetic (python3 on the host) and, with --iso, cuts of the real disc
python3 - "$W" <<'PY'
import sys
w = sys.argv[1]

def put32(b, o, v):
    b[o:o + 4] = v.to_bytes(4, "little"); b[o + 4:o + 8] = v.to_bytes(4, "big")

def rec(name, extent, length, is_dir=False, dot=None):
    nm = bytes([dot]) if name is None else name.encode()
    n = 33 + len(nm); n += n & 1
    r = bytearray(n); r[0] = n; put32(r, 2, extent); put32(r, 10, length); r[25] = 2 if is_dir else 0; r[32] = len(nm); r[33:33 + len(nm)] = nm
    return bytes(r)

def iso(exe):
    size = 600 * 1024; sectors = 20 + (size + 2047) // 2048
    img = bytearray(sectors * 2048); p = 16 * 2048
    img[p] = 1; img[p + 1:p + 6] = b"CD001"; img[p + 6] = 1; put32(img, p + 80, sectors); img[p + 128:p + 130] = (2048).to_bytes(2, "little")
    root = rec(None, 18, 2048, True, 0); img[p + 156:p + 156 + len(root)] = root
    d = rec(None, 18, 2048, True, 0) + rec(None, 18, 2048, True, 1) + rec(exe, 20, size); img[18 * 2048:18 * 2048 + len(d)] = d
    img[20 * 2048:20 * 2048 + 7] = b"\x7fELF\1\1\1"
    return bytes(img)

open(w + "/wrong-disc.iso", "wb").write(iso("SLUS_217.82;1"))
open(w + "/random.iso", "wb").write(b"\x55" * 100000)
open(w + "/cso.iso", "wb").write(b"CISO" + b"\x55" * 100000)
open(w + "/empty.iso", "wb").write(b"")
good = iso("SLUS_216.21;1")
open(w + "/small-ok.iso", "wb").write(good)
PY
if [ -n "$ISO" ]; then
  # the real disc's first 64 MB, made the reporter's length (a sparse file: the rest is a hole)
  head -c 67108864 "$ISO" > "$W/real-cut-odd.iso" && truncate -s 3142743584 "$W/real-cut-odd.iso" || exit 2
  head -c 67108864 "$ISO" > "$W/real-cut-sector.iso" && truncate -s 3142742016 "$W/real-cut-sector.iso" || exit 2
fi
rc=0
start_game() {   # start_game CONTAINER_PATH_OF_THE_DISC [extra podman args]: the output (stderr and stdout) is in $out, the exit code in $r
  local disc=$1; shift
  out=$(nice -n 19 ionice -c3 timeout -s KILL 60 podman run --rm --network=none --memory 2g --memory-swap 2g --cpus 2 --security-opt label=disable -v "$O":/orpheus "$@" \
        -e P4PC_ISO="$disc" -e P4PC_CONFIG=none -e SDL_VIDEODRIVER=dummy -e SDL_AUDIODRIVER=dummy -e P4PC_TRAP_CONTINUE=1 \
        localhost/p4pc-ci timeout 20 "/orpheus/${BIN#"$O"/}" 9>&- 2>&1); r=$?
}
case_run() {   # case_run NAME FILE WANT_RC SENTENCE...: the game on FILE (below the work directory): the exit code, and every SENTENCE in the output; a refused disc never reaches image.c ("open image")
  local name=$1 file=$2 want=$3 ok=1 s out r; shift 3
  start_game "/orpheus/${W#"$O"/}/$file"
  [ "$r" = "$want" ] || ok=0
  [ "$want" = 1 ] && case $out in *"open image"*) ok=0 ;; esac
  for s in "$@"; do case $out in *"$s"*) ;; *) ok=0 ;; esac; done
  if [ $ok = 1 ]; then echo "disc_start[$name]: ok (rc $r)"; [ "${DISC_START_SHOW:-0}" = 1 ] && echo "$out" | head -4 | sed 's/^/        | /'; else echo "disc_start[$name]: FAIL (rc $r, wanted $want)"; echo "$out" | head -12 | sed 's/^/    /'; rc=1; fi
}
case_run wrong-disc wrong-disc.iso 1 "This isn't the US Persona 3 FES disc (SLUS_216.21 not found)."
case_run random random.iso 1 "This file isn't a disc image Orpheus can read."
case_run cso cso.iso 1 "This is a compressed CSO file, not a plain .iso."
case_run empty empty.iso 1 "This file is empty. Copy it again."
case_run missing no-such-file.iso 1 "Orpheus can't read this file."
# a small image that passes the check (with the note about its size) but whose "executable" is not a MIPS ELF: it gets past the check and ends later, in the loader (exit 2), not in the check
case_run small-ok small-ok.iso 2 "This disc image is 655 KB; the US disc is 4.6 GB." "is not a little-endian MIPS32 ELF"
if [ -n "$ISO" ]; then
  case_run real-cut-odd real-cut-odd.iso 1 "This file is incomplete: 3.1 GB of 4.6 GB. Copy it again."
  # cut at a sector: the directory is whole but SLUS_216.21, the last file of the disc, is cut: the same sentence
  case_run real-cut-sector real-cut-sector.iso 1 "This file is incomplete: 3.1 GB of 4.6 GB. Copy it again."
  # the real disc: no complaint at all, the executable is read from it (the run is ended after 20 s: rc 124 / 137 / 1 are all "it went on")
  start_game /disc.iso -v "$ISO":/disc.iso:ro
  case $out in *"This file"*|*"This isn't"*|*"This is a "*|*"This disc"*|*"The game file"*|*"Orpheus can't"*) echo "disc_start[real disc]: FAIL (a complaint) rc $r"; echo "$out" | head -10 | sed 's/^/    /'; rc=1 ;;
    *"read SLUS_216.21 from the disc (9096860 bytes"*) echo "disc_start[real disc]: ok (no complaint, SLUS_216.21 read: 9096860 bytes; rc $r)" ;;
    *) echo "disc_start[real disc]: FAIL (the executable was not read) rc $r"; echo "$out" | head -10 | sed 's/^/    /'; rc=1 ;; esac
fi
exit $rc
