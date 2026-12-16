#!/usr/bin/env bash
# Configures and builds this worktree through the shared build cache (docs/platform/building.md):
#
#   tools/p3vita/build.sh <build dir> [cmake options...] [-- ninja arguments...]
#
# The build runs in a private mount namespace where this worktree is $P3VITA_CACHE/canon/src and the build directory is
# $P3VITA_CACHE/canon/build, whatever their real names. Every worktree and build directory then compiles and generates under the
# same paths, so the caches below hit across them and the outputs are the same bytes (debug info names the canonical paths):
#   cc/   ccache: every C compile (CMAKE_C_COMPILER_LAUNCHER; the mirror and port64 units through tools/ee_float_cc.py, P3W_CCACHE;
#         the Vita platform layer through cmake/vita-gcc.sh)
#   gen/  tools/build_cache.py: the generated outputs of the Python passes (the mirrors, the port64 layout / ABI / rewrite); not the
#         AST dumps, which a warm build never reads and which would be 99% of its bytes (P4PC_BUILD_CACHE_SKIP)
# Upstream gets the same paths from containers (docs/p3/REMOTE.md "Compiler cache"); a user namespace needs no root.
#
# cmake runs when the directory has no build.ninja or options are given; options naming this worktree or the build directory by
# their real paths are rewritten to the canonical ones. A directory configured outside this script is emptied once.
# The build directory only works through this script: plain `ninja -C <dir>` cannot see the canonical paths.
#
# When tools/p3vita/build-base.sh holds a ready-made build of these cmake options, $P3VITA_CACHE/canon/build is an overlay instead: the
# ready-made build below, this directory's overlay/ above, so ninja only rebuilds what differs from it. The top-level outputs (p3pc,
# libp3pc.a) are copied into this directory after the build. Before ninja, tracked files identical to the ready-made build's commit get
# one fixed old mtime (once per worktree, in its first build), and files that differ get a time after that build if theirs is older.
#
# Environment: P3VITA_CACHE (default ~/.cache/p3vita), P3VITA_BUILD_CACHE (default $P3VITA_CACHE/ccache),
# P3VITA_BASE_ROOT (the ready-made builds, default $P3VITA_CACHE/base),
# P3VITA_NOCACHE=1 (build with neither cache; the same paths, so the same bytes), P3VITA_CCACHE_GB (5), P3VITA_GEN_CACHE_GB (5).
set -euo pipefail

if [[ $# -lt 1 || "$1" == -* ]]; then
    echo "usage: $0 <build dir> [cmake options...] [-- ninja arguments...]" >&2
    exit 2
fi
repo="$(cd "$(dirname "$0")/../.." && pwd -P)"
mkdir -p "$1"
build="$(cd "$1" && pwd -P)"
shift
cmake_args=()
while [[ $# -gt 0 && "$1" != -- ]]; do
    cmake_args+=("$1")
    shift
done
[[ "${1:-}" == -- ]] && shift
ninja_args=("$@")

cache="${P3VITA_CACHE:-$HOME/.cache/p3vita}"
canon="$cache/canon"
store="${P3VITA_BUILD_CACHE:-$cache/ccache}"
case "$build/" in "$repo/"*) echo "build.sh: the build directory must be outside the worktree ($repo)" >&2; exit 2 ;; esac
mkdir -p "$canon/src" "$canon/build" "$store/cc" "$store/gen"

for i in "${!cmake_args[@]}"; do
    a="${cmake_args[$i]//"$build"/"$canon/build"}"
    cmake_args[$i]="${a//"$repo"/"$canon/src"}"
done

# Every source file of $repo, NUL-separated and sorted: tracked ones (submodules included) with "tracked", or the ones that differ from
# <commit> (changed, deleted, untracked; a submodule whose commit this checkout lacks counts whole).
sources() {
    if [[ "$1" == tracked ]]; then
        git -C "$repo" ls-files -z --recurse-submodules
    else
        git -C "$repo" diff -z --name-only --no-renames --ignore-submodules=all "$1" --
        git -C "$repo" ls-files -z -o --exclude-standard
        git -C "$repo" ls-files -z -s | sed -z -n 's/^160000 [0-9a-f]* [0-9]*\t//p' | while IFS= read -r -d '' sub; do
            [[ -e "$repo/$sub/.git" ]] || continue
            pin="$(git -C "$repo" rev-parse "$1:$sub")"
            if git -C "$repo/$sub" cat-file -e "$pin^{commit}" 2>/dev/null; then
                git -C "$repo/$sub" diff -z --name-only --no-renames "$pin" --
                git -C "$repo/$sub" ls-files -z -o --exclude-standard
            else
                git -C "$repo/$sub" ls-files -z
            fi | sed -z "s|^|$sub/|"
        done
    fi | LC_ALL=C sort -zu
}

# The mtime of a source identical to a ready-made build's commit, in that build's checkout and in every worktree: ninja then takes the
# ready-made outputs as up to date. Only the first build of a worktree sets it: a later one could move back the mtime of a file that an
# earlier build compiled with other content.
old_mtime=946684800

if [[ "${P3VITA_INNER:-}" != 1 ]]; then
    # One build of a directory at a time: a second one would empty its trace directory and overlay, and run the same ninja edges, under
    # the first. The lock is on the directory itself (find -delete below cannot remove it), and ninja and its children inherit it.
    exec {lock}<"$build"
    if ! flock -n "$lock"; then
        echo "build.sh: another build.sh is building $build: waiting for it"
        flock "$lock"
    fi
    base_root="${P3VITA_BASE_ROOT:-$cache/base}"
    [[ ! -d "$base_root" ]] || base_root="$(cd "$base_root" && pwd -P)"
    lower=
    fresh=
    case "$build/" in
    "$base_root/"*)
        sources tracked | (cd "$repo" && xargs -0 -r touch -c -h -m -d "@$old_mtime" --)
        ;;
    *)
        key=
        if [[ ${#cmake_args[@]} -gt 0 ]]; then
            key="$(printf '%s\n' "${cmake_args[@]}" | sha256sum | cut -c1-16)"
        elif [[ -f "$build/overlay/state" ]]; then
            key="$(sed -n 1p "$build/overlay/state")"
        fi
        base=
        if [[ -n "$key" && -f "$base_root/$key/current/done" ]]; then
            base="$(cd "$base_root/$key/current" && pwd -P)"
            git -C "$repo" cat-file -e "$(basename "$base")^{commit}" 2>/dev/null || base=
        fi
        if [[ -n "$base" && ! -d "$build/overlay" || -z "$base" && -d "$build/overlay" ]] && [[ -n "$(ls -A "$build")" ]]; then
            echo "build.sh: $build changes between a plain build and one over a ready-made build: emptying it"
            chmod -R u+rwx "$build"
            find "$build" -mindepth 1 -delete
        fi
        if [[ -n "$base" ]]; then
            state="$(printf '%s\n' "$key" "$base" "$repo")"
            if [[ "$(cat "$build/overlay/state" 2>/dev/null)" != "$state" ]]; then
                [[ ${#cmake_args[@]} -gt 0 ]] || mapfile -d '' cmake_args <"$build/overlay/options"
                chmod -R u+rwx "$build/overlay" 2>/dev/null || true
                rm -rf "$build/overlay"
                mkdir -p "$build/overlay/upper" "$build/overlay/work"
                printf '%s\0' "${cmake_args[@]}" >"$build/overlay/options"
                echo "$state" >"$build/overlay/state"
                fresh=1
            fi
            commit="$(basename "$base")"
            if [[ ! -e "$repo/.p3vita-mtimes" ]]; then
                LC_ALL=C comm -z -23 <(sources tracked) <(sources "$commit") | (cd "$repo" && xargs -0 -r touch -c -h -m -d "@$old_mtime" --)
            fi
            sources "$commit" | while IFS= read -r -d '' f; do
                if [[ -e "$repo/$f" && ! "$repo/$f" -nt "$base/done" ]]; then printf '%s\0' "$f"; fi
            done | (cd "$repo" && xargs -0 -r touch -c -h -m --)
            lower="$base/build"
        fi
        ;;
    esac
    [[ -e "$repo/.p3vita-mtimes" ]] || : >"$repo/.p3vita-mtimes"
    P3VITA_INNER=1 P3VITA_REPO="$repo" P3VITA_BUILD="$build" P3VITA_LOWER="$lower" P3VITA_FRESH="$fresh" exec unshare --user --map-current-user --keep-caps --mount -- \
        bash -c 'mount --bind "$P3VITA_REPO" "$0" &&
                 if [[ -n "$P3VITA_LOWER" ]]; then
                     mount -t overlay overlay -o "userxattr,lowerdir=$P3VITA_LOWER,upperdir=$P3VITA_BUILD/overlay/upper,workdir=$P3VITA_BUILD/overlay/work" "$1"
                 else
                     mount --bind "$P3VITA_BUILD" "$1"
                 fi && shift &&
                 exec setpriv --inh-caps=-all --ambient-caps=-all -- "$@"' \
        "$canon/src" "$canon/build" "$0" "$build" "${cmake_args[@]}" -- "${ninja_args[@]}"
fi

# Inside the namespace from here on.
lower="$P3VITA_LOWER"
fresh="$P3VITA_FRESH"
unset P3VITA_INNER P3VITA_REPO P3VITA_BUILD P3VITA_LOWER P3VITA_FRESH
cd "$canon/build"
# A cache variable keeps the value the ready-made build's commit gave it (set(... CACHE) does not overwrite one): configure afresh.
[[ -z "$fresh" ]] || rm -f CMakeCache.txt
# The RenderWare headers print __DATE__ (docs/p3/LOCAL-RUN.md): a fixed date makes a build the same bytes on any day.
export SOURCE_DATE_EPOCH=0
launcher=
if [[ "${P3VITA_NOCACHE:-0}" == 1 ]]; then
    export CCACHE_DISABLE=1
else
    ccache="$(command -v ccache || true)"
    if [[ -z "$ccache" ]]; then
        echo "build.sh: ccache is not installed (sudo apt-get install ccache); building without the cache" >&2
        export CCACHE_DISABLE=1
    else
        launcher=ccache
        export CCACHE_DIR="$store/cc" CCACHE_MAXSIZE="${P3VITA_CCACHE_GB:-5}G" P3W_CCACHE="$ccache"
        export CCACHE_STATSLOG="$canon/build/ccache-stats.log"
        rm -f "$CCACHE_STATSLOG"
        clang="$(readlink -f "$(command -v clang)")"
        # build_cache.py keys every entry on the toolchain's identity; locally that is the clang binary (as ccache's default check).
        export P4PC_BUILD_CACHE_DIR="$store/gen" P4PC_BUILD_CACHE_SKIP=ast
        export P4PC_BUILD_TOOLCHAIN_ID="sha256:$(stat -c '%n %s %Y' "$clang" | sha256sum | cut -c1-64)"
        export P4PC_BUILD_TRACE_DIR="$canon/build/build-trace"
        rm -rf "$P4PC_BUILD_TRACE_DIR"
    fi
fi

configured="$(sed -n 's/^CMAKE_CACHEFILE_DIR:INTERNAL=//p' CMakeCache.txt 2>/dev/null || true)"
if [[ -n "$configured" && "$configured" != "$canon/build" ]]; then
    echo "build.sh: $build was configured as $configured outside this script: emptying it once"
    find . -mindepth 1 -delete
fi
have="$(sed -n 's/^CMAKE_C_COMPILER_LAUNCHER:[A-Z]*=//p' CMakeCache.txt 2>/dev/null || true)"
if [[ ! -f build.ninja || ${#cmake_args[@]} -gt 0 || "$have" != "$launcher" ]]; then
    cmake -S "$canon/src" -B "$canon/build" -G Ninja "-DCMAKE_C_COMPILER_LAUNCHER=$launcher" "${cmake_args[@]}"
fi
rc=0
ninja -C "$canon/build" "${ninja_args[@]}" || rc=$?
if [[ -n "$lower" ]]; then
    ninja -C "$canon/build" -t targets all | sed -n 's|^\([^/:]*\): .*|\1|p' | while IFS= read -r out; do
        [[ -f "$out" && "$out" != build.ninja && "$out" != CMakeCache.txt ]] || continue
        [[ "$(stat -c '%s %y' "$out")" != "$(stat -c '%s %y' "$build/$out" 2>/dev/null)" ]] || continue
        cp -p "$out" "$build/.$out.part"
        mv "$build/.$out.part" "$build/$out"
    done
fi

if [[ -n "$launcher" ]]; then
    "$ccache" --show-log-stats 2>/dev/null | awk '/^ *(Hits|Misses|Uncacheable|Errors):/ && !seen[$1]++ { $1 = $1; print "build.sh: ccache " $0 }' || true
    python3 "$canon/src/tools/p3vita/build_cache_trim.py" "$P4PC_BUILD_CACHE_DIR" "${P3VITA_GEN_CACHE_GB:-5}" "$P4PC_BUILD_TRACE_DIR" || true
fi
exit $rc
