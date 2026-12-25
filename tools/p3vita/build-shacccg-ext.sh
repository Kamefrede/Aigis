#!/usr/bin/env bash
# Builds the pinned SceShaccCgExt for the Vita into a private prefix (lib/libSceShaccCgExt.a, include/shacccg_ext.h) and prints the prefix.
# It switches the Cg extensions of the Vita's shader compiler back on (__nativecolor, __regformat; src/render/gxm/gxm.c). VitaSDK's own
# package, 1.0.1, is GPL-3.0 and is not linked. cmake/vita-libraries.cmake runs this script, so every build of the game gets this library.
#
# The commit is upstream's switch to LGPL-2.1. Its author could not put all of the tree under it, so what is not theirs is left out here:
#   include/sce_intrinsics.h      Sony's text ("SCE CONFIDENTIAL"), which the library hands to the compiler before each program
#   src/shacccg_ext_oop.cpp       holds the red-black tree of github.com/Dynmi/RedBlackTree, which states no licence
#   the end of src/shacccg_ext.c  the Cg pragmas, which need that tree
# The game's programs use none of the three. shacccg-ext-vita.patch takes out the calls to them. $P3VITA_CACHE/shacccg-ext/src holds the
# source as built, the one to publish (packaging/vita/collect-sources.sh): upstream's own archive would carry Sony's file.
#
# Environment: P3VITA_CACHE (default ~/.cache/p3vita; the source and prefix live in its shacccg-ext/), VITASDK (default /usr/local/vitasdk).
set -euo pipefail

ext="${P3VITA_CACHE:-$HOME/.cache/p3vita}/shacccg-ext"
here="$(cd "$(dirname "$0")" && pwd)"
commit=d3c83efceedeca3be863d0c1f19bb145daf1685f
flags=(-std=gnu17 -O2 -Wall -Wextra -Werror -ffunction-sections -DNDEBUG)
stamp="$commit $(cat "$0" "$here/shacccg-ext-vita.patch" | sha1sum | cut -d' ' -f1)"
bin="${VITASDK:-/usr/local/vitasdk}/bin"

mkdir -p "$ext"
exec {lock}<"$ext"
flock "$lock"
if [ "$(cat "$ext/prefix/build-flags" 2>/dev/null)" != "$stamp" ]; then
  rm -rf "$ext/upstream" "$ext/src" "$ext/prefix"
  mkdir -p "$ext/src" "$ext/prefix/lib" "$ext/prefix/include"
  git init -q --bare "$ext/upstream"
  git -C "$ext/upstream" fetch -q --depth 1 https://github.com/bythos14/SceShaccCgExt "$commit"
  git -C "$ext/upstream" archive "$commit" LICENSE README.md include/shacccg_ext.h src/shacccg_ext.c | tar -x -C "$ext/src"
  rm -rf "$ext/upstream"
  sed -i '239,$d' "$ext/src/src/shacccg_ext.c" # from the "Pragma handling" heading on
  (cd "$ext/src" && git apply "$here/shacccg-ext-vita.patch")
  "$bin/arm-vita-eabi-gcc" "${flags[@]}" -I"$ext/src/include" -c "$ext/src/src/shacccg_ext.c" -o "$ext/shacccg_ext.o"
  "$bin/arm-vita-eabi-ar" rcsD "$ext/prefix/lib/libSceShaccCgExt.a" "$ext/shacccg_ext.o"
  cp "$ext/src/include/shacccg_ext.h" "$ext/prefix/include/"
  echo "$stamp" > "$ext/prefix/build-flags"
fi
echo "$ext/prefix"
