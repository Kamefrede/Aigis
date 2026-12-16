#!/usr/bin/env bash
# Builds a commit (default main) in the configurations of tools/p3vita/options.sh as the ready-made builds that tools/p3vita/build.sh
# starts a fresh build directory from (docs/platform/building.md):
#
#   tools/p3vita/build-base.sh [commit]
#
# Run it outside an agent's sandbox after each push to main. A configuration's build goes to $P3VITA_BASE_ROOT/<key>/<commit>/build,
# <key> being a hash of its cmake options as build.sh writes them; <key>/current names the newest. The one before it stays, for builds
# still reading it; older ones are deleted. The checkout they build from is the worktree $P3VITA_BASE_ROOT/src.
#
# Environment: P3VITA_CACHE (default ~/.cache/p3vita), P3VITA_BASE_ROOT (default $P3VITA_CACHE/base), VITASDK (default /usr/local/vitasdk).
set -euo pipefail

repo="$(cd "$(dirname "$0")/../.." && pwd -P)"
cache="${P3VITA_CACHE:-$HOME/.cache/p3vita}"
root="${P3VITA_BASE_ROOT:-$cache/base}"
commit="$(git -C "$repo" rev-parse --verify "${1:-main}^{commit}")"
export VITASDK="${VITASDK:-/usr/local/vitasdk}"
export PATH="$VITASDK/bin:$PATH"

mkdir -p "$root"
root="$(cd "$root" && pwd -P)"
src="$root/src"
[[ -e "$src/.git" ]] || git -C "$repo" worktree add --detach "$src" "$commit"
git -C "$src" checkout -q --detach --force "$commit"
git -C "$src" clean -q -ffdx
git -C "$src" submodule update -q --init --force decomp
git -C "$src/decomp" clean -q -ffdx

build_base() {
    local key dir
    # As build.sh names the configuration: the options with this checkout written as $P3VITA_CACHE/canon/src.
    key="$(for a in "${options[@]}"; do printf '%s\n' "${a//"$src"/"$cache/canon/src"}"; done | sha256sum | cut -c1-16)"
    dir="$root/$key/$commit"
    if [[ ! -f "$dir/done" ]]; then
        rm -rf "$dir"
        "$src/tools/p3vita/build.sh" "$dir/build" "${options[@]}"
        : >"$dir/done"
    fi
    ln -sfn "$commit" "$root/$key/current.part"
    mv -T "$root/$key/current.part" "$root/$key/current"
    find "$root/$key" -mindepth 2 -maxdepth 2 -name done -printf '%T@ %h\n' | sort -rn | tail -n +3 | cut -d' ' -f2- |
        while IFS= read -r old; do rm -rf "$old"; done
    echo "build-base.sh: $(du -sh "$dir" | cut -f1) $dir"
}

source "$src/tools/p3vita/options.sh"
linux_options
build_base
linux_options 0x98000000
build_base
vita_options "$(P3VITA_CACHE="$cache" "$src/tools/p3vita/build-ffmpeg.sh")"
build_base
