#!/usr/bin/env bash
# Turns this checkout's commit into the package players install on a PS Vita, in one command:
#
#   tools/p3vita/release.sh VERSION TITLE_ID OUTDIR [STAGE...]        such as 1.00 ABCD00001 ~/release
#
# OUTDIR gets the VPK, INSTALL.md, licenses/, sources/ (what the LGPL asks to come with it), BUILD.txt (the commit and the tools) and
# SHA256SUMS.txt. It must be empty or absent, and is filled only when everything else has passed.
#
# Without STAGE all of them run, in this order. A failed or stopped one can be run again alone, then the ones after it:
#   clone     a fresh clone of the commit, decomp included, of the RenderWare inputs at the commits BUILDING.md names, and of FFmpeg
#   build     the VPK, without the caches and the ready-made builds; run again after a stop, it goes on where it was
#   check     the VPK against check-vpk.py
#   shaders   pack-shaders.sh: adds the compiled shaders (starts Vita3K twice), then checks the result
#   collect   fills OUTDIR
# Each works in $P3VITA_CACHE/release/<version>-<title ID>-<commit>, which can be deleted once the release is out.
#
# $P3VITA_CACHE has the clones p4decomp and izanagi (BUILDING.md) and ffmpeg/src (build-ffmpeg.sh).
#
# Environment: P3VITA_ISO (the retail ISO) and P3VITA_VITA3K_SEED, P3VITA_DISPLAY for the shaders stage (pack-shaders.sh); P3VITA_CACHE
# (default ~/.cache/p3vita), VITASDK (default /usr/local/vitasdk).
set -euo pipefail

die() { echo "release.sh: $*" >&2; exit 1; }
say() { echo "== $*"; }

[[ $# -ge 3 ]] || { sed -n '2,20p' "$0" >&2; exit 2; }
version="$1" title_id="$2" out="$(realpath -m "$3")"
shift 3
stages=("$@")
[[ $# -gt 0 ]] || stages=(clone build check shaders collect)

repo="$(cd "$(dirname "$0")/../.." && pwd -P)"
export P3VITA_CACHE="${P3VITA_CACHE:-$HOME/.cache/p3vita}" VITASDK="${VITASDK:-/usr/local/vitasdk}"
export PATH="$VITASDK/bin:$PATH"
[[ "$version" =~ ^([0-9]{1,2})\.([0-9])([0-9])$ ]] || die "version '$version' is not like 1.00"
sfo_version="$(printf '%02d.%s%s' "$((10#${BASH_REMATCH[1]}))" "${BASH_REMATCH[2]}" "${BASH_REMATCH[3]}")"
build_version="v$((10#${BASH_REMATCH[1]})).${BASH_REMATCH[2]}.${BASH_REMATCH[3]}" # tools/build_id.py takes vX.Y.Z
[[ "$title_id" =~ ^[A-Z]{4}[0-9]{5}$ ]] || die "title ID '$title_id' is not four capital letters and five digits"
[[ "$title_id" != PCS* ]] || die "title ID '$title_id': PCS is Sony's prefix for retail games"
for stage in "${stages[@]}"; do
    [[ "$stage" =~ ^(clone|build|check|shaders|collect)$ ]] || die "no stage '$stage'"
done

dirty="$(git -C "$repo" status --porcelain --ignore-submodules=none)"
[[ -z "$dirty" ]] || die "the tree or a submodule has changes, commit or remove them:"$'\n'"$dirty"
submodules="$(git -C "$repo" submodule status --recursive)"
! grep -q '^[-+U]' <<<"$submodules" || die "a submodule is not at the commit's version:"$'\n'"$submodules"
commit="$(git -C "$repo" rev-parse HEAD)"

for file in sce_sys/{icon0.png,livearea/contents/{bg.png,startup.png,template.xml}} INSTALL.md licenses collect-sources.sh; do
    [[ -e "$repo/packaging/vita/$file" ]] || die "packaging/vita/$file is missing"
done
[[ -f "$repo/tools/p3vita/livearea/check-sce-sys.py" ]] || die "tools/p3vita/livearea/check-sce-sys.py is missing"
if [[ " ${stages[*]} " == *" shaders "* ]]; then
    [[ -f "${P3VITA_ISO:-}" ]] || die "set P3VITA_ISO to the retail ISO"
fi
if [[ " ${stages[*]} " == *" collect "* ]]; then
    case "$out/" in "$repo/"*) die "OUTDIR must be outside the checkout" ;; esac
    [[ ! -e "$out" || -d "$out" && -z "$(ls -A "$out")" ]] || die "$out is not an empty folder"
fi

work="$P3VITA_CACHE/release/$sfo_version-$title_id-$commit"
src="$work/src" build="$work/build" plain="$work/plain.vpk" packed="$work/packed.vpk"

need() { [[ -e "$1" ]] || die "no $1: run the $2 stage first"; }

check() { # VPK [--shaders]
    python3 "$src/tools/p3vita/check-vpk.py" "$1" --title-id "$title_id" --version "$sfo_version" --commit "$commit" \
        --sce-sys "$src/packaging/vita/sce_sys" "${@:2}" || die "$1 is not fit for release"
}

render_ware_input() { # FOLDER: its commit
    local commit
    commit="$(sed -n "s/^mkdir $1 .* archive \([0-9a-f]\{40\}\) .*/\1/p" "$src/BUILDING.md")"
    [[ -n "$commit" ]] || die "BUILDING.md names no commit for $1"
    echo "$commit"
}

clone_render_ware_input() { # CLONE FOLDER
    local commit
    commit="$(render_ware_input "$2")"
    mkdir "$work/$2"
    git -C "$P3VITA_CACHE/$1" archive "$commit" | tar -x -C "$work/$2"
}

stage_clone() {
    rm -rf "$work"
    mkdir -p "$work"
    git clone -q --no-hardlinks --no-checkout "$repo" "$work/src.part"
    git -C "$work/src.part" checkout -q --detach "$commit"
    # From this checkout's copy, which has the commit's version (checked above).
    git -C "$work/src.part" config submodule.decomp.url "$repo/decomp"
    git -C "$work/src.part" -c protocol.file.allow=always submodule update -q --init decomp
    mv "$work/src.part" "$src"
    clone_render_ware_input p4decomp p4pin
    clone_render_ware_input izanagi izroot
    mkdir "$work/ffmpeg"
    git clone -q --no-hardlinks "$P3VITA_CACHE/ffmpeg/src" "$work/ffmpeg/src"
}

tool_versions() {
    echo "Persona 3 FES for PS Vita $sfo_version, title ID $title_id"
    echo "commit $commit"
    git -C "$src" submodule status | awk '{ print "submodule " $2 " " $1 }'
    echo "p4pin $(render_ware_input p4pin)"
    echo "izroot $(render_ware_input izroot)"
    echo
    clang --version | head -n 1
    arm-vita-eabi-gcc --version | head -n 1
    cmake --version | head -n 1
    echo "ninja $(ninja --version)"
    python3 --version
    echo "VitaSDK:"
    sed 's/^/  /' "$VITASDK/version_info.txt"
    echo "libraries:"
    (cd "$VITASDK/arm-vita-eabi/lib" && sha256sum libSDL3.a libpthread.a libc.a | sed 's/^/  /')
    echo "FFmpeg (tools/p3vita/build-ffmpeg.sh: tag, options, SHA-1 of the patch):"
    sed 's/^/  /' "$ffmpeg/build-flags"
}

stage_build() {
    local ffmpeg options cache="$work"
    need "$src" clone
    rm -f "$plain" "$packed"
    ffmpeg="$(P3VITA_CACHE="$work" "$src/tools/p3vita/build-ffmpeg.sh")"
    source "$src/tools/p3vita/options.sh"
    vita_options "$ffmpeg"
    options+=(-DP4_VITA_RELEASE=ON -DP4_VITA_TITLE_ID="$title_id" -DP4_VITA_VERSION="$sfo_version")
    env -u P4PC_BUILD_ID -u P4PC_CHECK_SHA -u P4PC_BUILD_CACHE_DIR -u P3W_CCACHE \
        P4PC_BUILD_VERSION="$build_version" P3VITA_NOCACHE=1 P3VITA_BASE_ROOT="$work/no-ready-made-builds" \
        "$src/tools/p3vita/build.sh" "$build" "${options[@]}" >"$work/build.log" 2>&1 ||
        { tail -n 40 "$work/build.log" >&2; die "the build failed: $work/build.log"; }
    tool_versions >"$work/BUILD.txt"
    cp "$build/p3pc.vpk" "$plain"
}

stage_check() {
    need "$plain" build
    check "$plain"
}

stage_shaders() {
    need "$plain" build
    rm -f "$packed"
    check "$plain"
    mkdir -p "$P3VITA_CACHE/tmp"
    P3VITA_TITLE_ID="$title_id" "$src/tools/p3vita/pack-shaders.sh" "$plain" "$packed"
    check "$packed" --shaders
}

stage_collect() {
    local parts="$work/out" name="p3fes-vita-$version.vpk" leaks
    need "$packed" shaders
    check "$packed" --shaders
    rm -rf "$parts"
    mkdir -p "$parts/sources"
    cp "$packed" "$parts/$name"
    cp "$work/BUILD.txt" "$src/packaging/vita/INSTALL.md" "$parts/"
    cp -r "$src/packaging/vita/licenses" "$parts/"
    [[ -n "$(find "$parts/licenses" -type f)" ]] || die "packaging/vita/licenses holds no file"
    "$src/packaging/vita/collect-sources.sh" "$parts/sources" ||
        die "collect-sources.sh failed"
    [[ -n "$(find "$parts/sources" -type f)" ]] || die "collect-sources.sh gathered no file"
    [[ -z "$(find "$parts" -type f -empty)" ]] || die "empty files:"$'\n'"$(find "$parts" -type f -empty)"
    leaks="$(grep -rlF "$HOME" "$parts" || true; grep -rlIE "/home/|\b$(id -un)\b" "$parts" --exclude-dir=sources || true)"
    [[ -z "$leaks" ]] || die "these name this machine:"$'\n'"$leaks"
    (cd "$parts" && find . -type f ! -name SHA256SUMS.txt -printf '%P\0' | LC_ALL=C sort -z | xargs -0 sha256sum >"$work/SHA256SUMS.txt")
    mv "$work/SHA256SUMS.txt" "$parts/"
    mkdir -p "$out"
    cp -r "$parts/." "$out/"
    (cd "$out" && sha256sum -c --quiet SHA256SUMS.txt)
    say "$out"
    ls -l "$out"
}

for stage in "${stages[@]}"; do
    say "$stage"
    "stage_$stage"
done
