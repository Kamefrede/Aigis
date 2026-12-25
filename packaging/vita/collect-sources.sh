#!/usr/bin/env bash
# Gathers the source of the LGPL libraries in the Vita package, as built: collect-sources.sh OUTDIR
# Stops when the installed VitaSDK or our recipes no longer match the pins below.
set -euo pipefail
[[ $# -eq 1 ]] || { echo "usage: $0 OUTDIR" >&2; exit 2; }
repo="$(cd "$(dirname "$0")/../.." && pwd)"
sdk="${VITASDK:-/usr/local/vitasdk}"
ffmpeg=894da5ca7d742e4429ffb2af534fcda0103ef593 # n8.0.1
pte=11d2e5722d98c86f33c908fc47b2cf6e55205db5
shacccg=d3c83efceedeca3be863d0c1f19bb145daf1685f
grep -q '^tag=n8.0.1$' "$repo/tools/p3vita/build-ffmpeg.sh" || { echo "build-ffmpeg.sh builds another FFmpeg than $ffmpeg" >&2; exit 1; }
grep -Eq "^pthread-embedded +$pte\$" "$sdk/version_info.txt" || { echo "$sdk has another pthread-embedded than $pte" >&2; exit 1; }
grep -q "^commit=$shacccg\$" "$repo/tools/p3vita/build-shacccg-ext.sh" || { echo "build-shacccg-ext.sh builds another SceShaccCgExt than $shacccg" >&2; exit 1; }
mkdir -p "$1"
out="$(cd "$1" && pwd)"
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT
collect() { # NAME URL COMMIT: the commit's id is the checksum of its content, which git verifies on fetch
    git init -q --bare "$work/$1"
    git -C "$work/$1" fetch -q --depth 1 "$2" "$3"
    git -C "$work/$1" archive --prefix="$1-$3/" "$3" | gzip -n >"$out/$1-$3.tar.gz"
}
collect ffmpeg https://github.com/FFmpeg/FFmpeg "$ffmpeg" & a=$!
collect pthread-embedded https://github.com/vitasdk/pthread-embedded "$pte" & b=$!
wait $a; wait $b
# SceShaccCgExt as built, not upstream's tree, which holds a file of Sony's.
shacccg_src="$(dirname "$("$repo/tools/p3vita/build-shacccg-ext.sh")")/src"
tar -c --sort=name --owner=0 --group=0 --numeric-owner --mtime=@0 --mode=u=rwX,go=rX --transform "s|^\.|SceShaccCgExt-$shacccg-vita|" -C "$shacccg_src" . |
    gzip -n >"$out/SceShaccCgExt-$shacccg-vita.tar.gz"
cp "$repo"/tools/p3vita/{ffmpeg-vita.patch,build-ffmpeg.sh,shacccg-ext-vita.patch,build-shacccg-ext.sh} "$repo/packaging/vita/licenses/LGPL-2.1.txt" "$out/"
(cd "$out" && sha256sum "ffmpeg-$ffmpeg.tar.gz" "pthread-embedded-$pte.tar.gz" "SceShaccCgExt-$shacccg-vita.tar.gz" ffmpeg-vita.patch build-ffmpeg.sh \
    shacccg-ext-vita.patch build-shacccg-ext.sh LGPL-2.1.txt >SHA256SUMS)
