#!/bin/bash
# Zip p3pc.exe, the launcher a mod manager is pointed at (pcsx2-orpheus.exe, docs/MODS.md "One-time setup") and the DLLs they load into
# <dist>/p3pc-win32-<version>.zip (never into the repo; the default is <repo>/../orpheus-dist).
# The package holds no game data: the player starts p3pc.exe and picks their own Persona 3 FES (USA) disc image.
#
#   tools/p3/win/package.sh [--x64] [--build DIR] [--out DIR]     --x64: the 64-bit build (<repo>/../orpheus-win64-build, SDL3 and FFmpeg of x86_64-w64-mingw32)
set -eu
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && { pwd -W 2>/dev/null || pwd; })
tools=${P3W_TOOLS:-$HOME/p3win-tools}
llvm=${P4PC_LLVM_MINGW:-$tools/llvm-mingw}
prefix=${P4_WIN32_PREFIX:-$tools/p4win32}
build=${P3W_BUILD:-$root/../orpheus-win-build}
out=${P3W_DIST:-$root/../orpheus-dist}
arch=win32
x64=0
while [ $# -gt 0 ]; do
  case $1 in
    --x64) x64=1; arch=win64; prefix=${P4_WIN64_PREFIX:-$tools/p4win64}; build=${P3W_BUILD:-$root/../orpheus-win64-build}; shift ;;
    --build) build=$2; shift 2 ;; --out) out=$2; shift 2 ;;
    *) echo "package.sh: unknown argument $1" >&2; exit 2 ;;
  esac
done
[ -f "$build/p3pc.exe" ] || { echo "package.sh: no $build/p3pc.exe (tools/p3/win/build.sh first)" >&2; exit 2; }
# The short commit, "-dirty" when tracked files differ (not `git describe`: a tag on an ancestor would leak into the name).
version=$(git -C "$root" rev-parse --short HEAD 2>/dev/null || echo unknown)
[ "$version" = unknown ] || [ -z "$(git -C "$root" status --porcelain --untracked-files=no 2>/dev/null)" ] || version=$version-dirty
name=p3pc-$arch-$version
stage=$out/$name
rm -rf "$stage"; mkdir -p "$stage/licenses" "$stage/source"
# Stripped: the build directory keeps the exe with its line tables for the crash log's addr2line.
"$llvm/bin/llvm-strip.exe" -o "$stage/p3pc.exe" "$build/p3pc.exe" 2>/dev/null || cp "$build/p3pc.exe" "$stage/p3pc.exe"
# The launcher Aemulus accepts (its picker wants a name containing "pcsx2", and any name but "pcsx2.exe" gets the command line with the
# disc image): a dependency of p3pc, so beside it in the build directory (cmake/p3/900-link.cmake).
[ -f "$build/pcsx2-orpheus.exe" ] || { echo "package.sh: no $build/pcsx2-orpheus.exe (it is a dependency of the p3pc target)" >&2; exit 2; }
"$llvm/bin/llvm-strip.exe" -o "$stage/pcsx2-orpheus.exe" "$build/pcsx2-orpheus.exe" 2>/dev/null || cp "$build/pcsx2-orpheus.exe" "$stage/pcsx2-orpheus.exe"
for dll in SDL3.dll avcodec-61.dll avutil-59.dll swscale-8.dll; do cp "$prefix/bin/$dll" "$stage/$dll"; done
# Only the shipped DLLs and the system ones may be imported (no MinGW runtime DLL).
bad=
for exe in p3pc.exe pcsx2-orpheus.exe; do
  for dll in $("$llvm/bin/llvm-objdump.exe" -p "$stage/$exe" | sed -n 's/^ *DLL Name: *//p' | sed 's/[[:space:]]*$//'); do
    case $(echo "$dll" | tr 'A-Z' 'a-z') in
      sdl3.dll|avcodec-61.dll|avutil-59.dll|swscale-8.dll|kernel32.dll|user32.dll|api-ms-win-crt-*-l1-1-0.dll) ;;
      *) bad="$bad $exe:$dll" ;;
    esac
  done
done
[ -z "$bad" ] || { echo "package.sh: p3pc.exe imports$bad" >&2; exit 1; }
cp "$root/docs/p3/WINDOWS.md" "$stage/README-windows.md"
if [ $x64 = 1 ]; then
  sed 's/(64-bit; p3pc.exe is a 32-bit program)/(64-bit; p3pc.exe is a 64-bit program)/; s/^Orpheus (p3pc) for Windows:/Orpheus (p3pc) for Windows (x64):/' "$here/package_README.txt" > "$stage/README.txt"
else
  cp "$here/package_README.txt" "$stage/README.txt"
fi
cp "$root/LICENSE" "$stage/licenses/Orpheus-LICENSE.txt"
cp "$root/NOTICE" "$stage/licenses/NOTICE.txt"
cp "$prefix/share/licenses/SDL3/LICENSE.txt" "$stage/licenses/SDL3-zlib.txt"
cp "$root/ci/win32/build_deps.sh" "$root/ci/ffmpeg-7.1-hca-window-alignment.patch" "$stage/source/"
if [ $x64 = 1 ]; then
  printf 'Orpheus (p3pc) %s, Windows x64 (llvm-mingw x86_64-w64-mingw32 UCRT)\n' "$version" > "$stage/VERSION.txt"
else
  printf 'Orpheus (p3pc) %s, Windows i386 (llvm-mingw i686-w64-mingw32 UCRT)\n' "$version" > "$stage/VERSION.txt"
fi
rm -f "$out/$name.zip"
python -c "
import sys, zipfile, pathlib
root = pathlib.Path(sys.argv[1]); zf = zipfile.ZipFile(sys.argv[2], 'w', zipfile.ZIP_DEFLATED, compresslevel=9)
for f in sorted(root.rglob('*')):
    if f.is_file(): zf.write(f, f.relative_to(root.parent).as_posix())
zf.close()" "$stage" "$out/$name.zip"
ls -la "$out/$name.zip"
