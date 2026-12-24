#!/usr/bin/env bash
# Makes a package that carries its compiled shaders, so that a player needs no libshacccg.suprx and the first start compiles nothing:
#
#   tools/p3vita/pack-shaders.sh VPK OUT.vpk
#
# The game compiles every program it has before its first picture. It is started once in Vita3K with an empty shader folder (vita3k-headless.sh's
# seed holds the compiler), the programs it kept there go into the package as shaders/, and the new package is started with no compiler at all:
# OUT.vpk is written only when that start asks for none. Run it on the VPK to be released, after its last build: a program is found by the hash
# of its source. The programs are the compiler's output and stay out of git, as the VPK does.
#
# Environment: P3VITA_ISO (required), P3VITA_VITA3K_SEED, P3VITA_CACHE (default ~/.cache/p3vita), P3VITA_DISPLAY (default :98).
set -euo pipefail
[[ $# -eq 2 && -f "$1" ]] || { sed -n '2,12p' "$0" >&2; exit 2; }
: "${P3VITA_ISO:?set P3VITA_ISO to the retail ISO}"
here="$(cd "$(dirname "$0")" && pwd)"
vpk="$(realpath "$1")" out="$(realpath -m "$2")"
work="$(mktemp -d "${P3VITA_CACHE:-$HOME/.cache/p3vita}/tmp/pack-shaders.XXXXXX")"
trap 'rm -rf "$work"' EXIT
export P3VITA_VITA3K="$work/v3k" P3VITA_DISPLAY="${P3VITA_DISPLAY:-:98}"
app=ux0:data/Orpheus/Persona3FES
data="$work/v3k/pref/ux0/data/Orpheus/Persona3FES"

start() { # VPK LOG: the game from VPK to its title and out; its log to LOG
    "$here/vita3k-headless.sh" install "$1" 2>>"$work/harness.log"
    mkdir -p "$data/save/mc0"
    ln -sf "$P3VITA_ISO" "$data/p3fes.iso"
    printf '[game]\niso = %s/p3fes.iso\n' "$app" >"$data/orpheus.ini"
    python3 "$here/../p3/routes/flatten.py" "$here/../p3/routes/first-start.route" "$data/route.flat"
    printf '%s\n' "P4PC_INPUT_SCRIPT=$app/route.flat" "P4PC_SAVE_DIR=$app/save" P4PC_TURBO=2 >"$data/env.txt"
    "$here/vita3k-headless.sh" exit -t 270 >"$work/tty.log" 2>>"$work/harness.log" || true
    cp "$data/orpheus.log" "$2"
    grep -aq 'first-start title' "$2" || { echo "the game did not reach its title:" >&2; tail -n 20 "$2" >&2; exit 1; }
}

start "$vpk" "$work/compiling.log"
compiled="$(find "$data/shaders" -name '*.gxp' | wc -l)"
[[ "$compiled" -gt 0 ]] || { echo "no program was kept in $data/shaders" >&2; exit 1; }
python3 -I - "$vpk" "$work/packed.vpk" "$data/shaders" <<'P'
import pathlib, shutil, sys, zipfile
vpk, out, shaders = sys.argv[1:]
shutil.copyfile(vpk, out)
with zipfile.ZipFile(out, "a", zipfile.ZIP_DEFLATED) as z:
    for f in sorted(pathlib.Path(shaders).glob("*.gxp")):
        z.write(f, "shaders/" + f.name)
P

rm -rf "$data/shaders" "$work"/v3k/pref/ur0/data/libshacccg.suprx
start "$work/packed.vpk" "$work/packed.log"
if grep -aqE 'shader compiler|compiled in' "$work/packed.log" || [[ -n "$(find "$data/shaders" -name '*.gxp' 2>/dev/null)" ]]; then
    echo "the package still asks for the compiler:" >&2
    grep -aE 'shader compiler|compiled in' "$work/packed.log" | head >&2
    exit 1
fi
cp "$work/packed.vpk" "$out"
echo "$out: $compiled programs packed, and a start with no compiler reaches the title"
