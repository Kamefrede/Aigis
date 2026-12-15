#!/bin/bash
# Makes one release package of Orpheus: Orpheus-<version>-<target>.zip, from the build's executable (and, for Windows, the SDL3 and FFmpeg DLLs it loads).
# docs/RELEASING.md says where this fits. Run it where the build products are (the build container: it needs python3, and llvm-strip / llvm-objdump
# for Windows, strip / readelf for Linux); it writes nothing into the repository.
#
#   tools/p3/release/package.sh --target windows-x64|windows-i386|linux-i386|linux-x64 --version v0.1.0 --exe BUILD/p3pc[.exe] --out DIR
#                               [--dlls /opt/p4win64/bin] [--libs PREFIX/lib] [--tools DIR] [--llvm-mingw /opt/llvm-mingw] [--symbols DIR] [--commit SHA]
#
# The zip holds one folder, Orpheus-<version>-<target>/:
#   p3pc[.exe]  (+ SDL3.dll avcodec-61.dll avutil-59.dll swscale-8.dll)    the port and the libraries it loads; the executable has its debug info stripped
#   pcsx2-orpheus.exe  (Windows)                                            the launcher Aemulus Package Manager is pointed at instead of p3pc.exe: its picker wants a name
#               containing "pcsx2", and any name but "pcsx2.exe" gets the command line that names the disc image (docs/MODS.md step 4). It starts the
#               p3pc.exe beside it with the arguments, folder and environment it was given and exits with the game's exit code
#               (src/platform/win32/pcsx2_orpheus.c); a dependency of p3pc, stripped of debug info like it
#               (linux-x64: + libSDL3.so.0 libavcodec.so.61 libavutil.so.59 libswscale.so.8 beside p3pc, found first through its RUNPATH $ORIGIN: --libs is the lib/ of
#               `sh ci/win32/build_deps.sh <prefix> /usr x86_64-linux-gnu`; linux-i386 uses the system's 32-bit libraries and ships none)
#   orpheus-mods[.exe]  (windows-x64, linux-x64, with --tools DIR)          the mod tool (docs/FIRST-MOD.md): one file made by tools/p3/orpheus_mods/freeze.py
#   QUICKSTART.txt LICENSE NOTICE THIRD_PARTY.md VERSION.txt
#   recomplauncher.json                                                     RecompLauncher's setup file, next to the program (https://recomplauncher.com)
#   LICENSES/ third_party/licenses/ third_party/miniz/LICENSE               the licence texts that THIRD_PARTY.md and NOTICE point at
#   source/  (Windows, linux-x64)                                           the recipe and patch of the FFmpeg and SDL3 libraries (LGPL: how to rebuild and replace them)
# No game data. --symbols DIR also keeps the unstripped executable there, named for the build id, so that a crash log's addresses can be resolved later.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
repo=$(cd "$here/../../.." && pwd)
target= version= exe= out= dlls= libs= tools= llvm=${P4PC_LLVM_MINGW:-/opt/llvm-mingw} symbols= commit=
while [ $# -gt 0 ]; do
  case $1 in
    --target) target=$2; shift 2 ;; --version) version=$2; shift 2 ;; --exe) exe=$2; shift 2 ;; --out) out=$2; shift 2 ;;
    --dlls) dlls=$2; shift 2 ;; --libs) libs=$2; shift 2 ;; --tools) tools=$2; shift 2 ;; --llvm-mingw) llvm=$2; shift 2 ;; --symbols) symbols=$2; shift 2 ;; --commit) commit=$2; shift 2 ;;
    *) echo "package.sh: unknown argument $1" >&2; exit 2 ;;
  esac
done
case $target in windows-x64|windows-i386|linux-i386|linux-x64) ;; *) echo "package.sh: --target windows-x64|windows-i386|linux-i386|linux-x64" >&2; exit 2 ;; esac
case $version in v[0-9]*.[0-9]*.[0-9]*) ;; *) echo "package.sh: --version vX.Y.Z" >&2; exit 2 ;; esac
[ -f "$exe" ] || { echo "package.sh: no executable $exe" >&2; exit 2; }
[ -n "$out" ] || { echo "package.sh: --out DIR" >&2; exit 2; }
[ -n "$commit" ] || commit=$(git -C "$repo" rev-parse HEAD 2> /dev/null || echo unknown)
name=Orpheus-$version-$target
stage=$out/stage/$name
mkdir -p "$out"
rm -rf "$stage"; mkdir -p "$stage/LICENSES" "$stage/third_party/licenses" "$stage/third_party/miniz"
win=0; case $target in windows-*) win=1 ;; esac
glibc=      # (set below for linux-x64 only; the Windows targets and linux-i386 keep recomplauncher.json as it is)

# --- the executable, stripped of debug info (the unstripped one is kept under --symbols)
if [ $win = 1 ]; then
  exe_name=p3pc.exe
  [ -d "$dlls" ] || { echo "package.sh: --dlls DIR (SDL3.dll avcodec-61.dll avutil-59.dll swscale-8.dll)" >&2; exit 2; }
  "$llvm/bin/llvm-strip" --strip-debug -o "$stage/$exe_name" "$exe"
  # The launcher a mod manager can be pointed at (docs/MODS.md "One-time setup"): built beside p3pc.exe as a dependency of that target
  # (cmake/p3/900-link.cmake), stripped of debug info like the game; the packages of both architectures hold it.
  launcher=$(dirname "$exe")/pcsx2-orpheus.exe
  [ -f "$launcher" ] || { echo "package.sh: no $launcher (pcsx2-orpheus.exe is a dependency of the p3pc target: cmake/p3/900-link.cmake)" >&2; exit 2; }
  "$llvm/bin/llvm-strip" --strip-debug -o "$stage/pcsx2-orpheus.exe" "$launcher"
  for d in SDL3.dll avcodec-61.dll avutil-59.dll swscale-8.dll; do cp "$dlls/$d" "$stage/$d"; done
  # only the shipped DLLs and the system ones may be imported (no MinGW runtime DLL)
  bad=
  for e in $exe_name pcsx2-orpheus.exe; do
    for d in $("$llvm/bin/llvm-objdump" -p "$stage/$e" | sed -n 's/^ *DLL Name: *//p' | sed 's/[[:space:]]*$//'); do
      case $(echo "$d" | tr 'A-Z' 'a-z') in
        sdl3.dll|avcodec-61.dll|avutil-59.dll|swscale-8.dll|kernel32.dll|user32.dll|api-ms-win-crt-*.dll) ;;
        *) bad="$bad $e:$d" ;;
      esac
    done
  done
  [ -z "$bad" ] || { echo "package.sh: imports$bad" >&2; exit 1; }
  mkdir -p "$stage/source"
  cp "$repo/ci/win32/build_deps.sh" "$repo/ci/ffmpeg-7.1-hca-window-alignment.patch" "$stage/source/"
  cat > "$stage/source/README.txt" << 'EOF'
The FFmpeg libraries in this package (avcodec-61.dll, avutil-59.dll, swscale-8.dll) are FFmpeg 7.1.6, licensed LGPL-2.1-or-later (the text is
third_party/licenses/FFmpeg-LGPL-2.1.txt), configured with --disable-everything and only the decoders the game's movies and music use, with the one
patch next to this file. Source: https://ffmpeg.org/releases/ffmpeg-7.1.6.tar.xz (sha256 d1406dea139dba8b99409d78222272fe25fe30cc5dad7e11c70874f45e4ed17f).
build_deps.sh is the recipe (sh build_deps.sh <prefix> <llvm-mingw dir> [x86_64-w64-mingw32]): it downloads that source and SDL 3.4.22 (zlib licence),
applies the patch and builds the DLLs. They are shared libraries: build your own with the same recipe or a modified FFmpeg of the same version
and put the DLLs beside p3pc.exe to replace these. The project's own source is at https://github.com/Raikaru/Orpheus (MIT, see LICENSE and NOTICE).
EOF
else
  exe_name=p3pc
  strip --strip-debug -o "$stage/$exe_name" "$exe"
  chmod 755 "$stage/$exe_name"
  glibc=
  if [ "$target" = linux-x64 ]; then
    # SDL3 and the LGPL FFmpeg subset beside the program (its RUNPATH is $ORIGIN): the file the soname link points at, as a regular file named by its soname, so that the zip holds no symlink.
    # A player who prefers the distribution's SDL3 (3.2 or newer) deletes libSDL3.so.0 from the folder; the program finds the system's then.
    solibs="libSDL3.so.0 libavcodec.so.61 libavutil.so.59 libswscale.so.8"
    [ -d "$libs" ] || { echo "package.sh: --libs DIR (the lib/ of: sh ci/win32/build_deps.sh <prefix> /usr x86_64-linux-gnu: $solibs)" >&2; exit 2; }
    for l in $solibs; do
      [ -e "$libs/$l" ] || { echo "package.sh: no $libs/$l" >&2; exit 2; }
      cp -L "$libs/$l" "$stage/$l"
      strip --strip-unneeded "$stage/$l"
      chmod 755 "$stage/$l"
    done
    # a position independent executable (a non-PIE image sits below 64 MiB: docs/platform/linux.md), no 32-bit anything, and only the shipped libraries and glibc's own may be needed
    [ -n "$(readelf -h "$stage/$exe_name" | grep 'Type: *DYN')" ] || { echo "package.sh: $exe is not a position independent executable (docs/platform/linux.md)" >&2; exit 1; }
    [ -n "$(readelf -h "$stage/$exe_name" | grep 'Machine: *Advanced Micro Devices X86-64')" ] || { echo "package.sh: $exe is not an x86-64 executable" >&2; exit 1; }
    bad=
    for f in $exe_name $solibs; do
      for n in $(readelf -d "$stage/$f" | sed -n 's/.*Shared library: \[\(.*\)\]/\1/p'); do
        case " libc.so.6 libm.so.6 libdl.so.2 libpthread.so.0 librt.so.1 libgcc_s.so.1 ld-linux-x86-64.so.2 $solibs " in *" $n "*) ;; *) bad="$bad $f:$n" ;; esac
      done
    done
    [ -z "$bad" ] || { echo "package.sh: needs libraries that are neither shipped nor glibc's:$bad" >&2; exit 1; }
    # the oldest glibc the package runs with: the newest symbol version any of its files asks for (RecompLauncher tells a player whose glibc is older: recomplauncher.json system.linux.glibc)
    glibc=$(for f in $exe_name $solibs; do objdump -T "$stage/$f"; done | grep -o 'GLIBC_[0-9][0-9.]*' | sed 's/^GLIBC_//' | sort -uV | tail -1)
    [ -n "$glibc" ] || { echo "package.sh: no glibc version found" >&2; exit 1; }
    mkdir -p "$stage/source"
    cp "$repo/ci/win32/build_deps.sh" "$repo/ci/ffmpeg-7.1-hca-window-alignment.patch" "$stage/source/"
    cat > "$stage/source/README.txt" << 'EOF'
The libraries beside p3pc (libSDL3.so.0, libavcodec.so.61, libavutil.so.59, libswscale.so.8) were built by build_deps.sh in this folder
(sh build_deps.sh <prefix> /usr x86_64-linux-gnu, Debian 13 "trixie", clang 19):
* FFmpeg 7.1.6 (libavcodec, libavutil, libswscale), licensed LGPL-2.1-or-later (the text is third_party/licenses/FFmpeg-LGPL-2.1.txt), configured with
  --disable-everything and only the decoders the game's movies and music use, with the one patch next to this file. Source:
  https://ffmpeg.org/releases/ffmpeg-7.1.6.tar.xz (sha256 d1406dea139dba8b99409d78222272fe25fe30cc5dad7e11c70874f45e4ed17f).
* SDL 3.4.22 (libSDL3), zlib licence (third_party/licenses/SDL3-zlib.txt). Source: https://github.com/libsdl-org/SDL/releases/download/release-3.4.22/SDL3-3.4.22.tar.gz
  (sha256 60311d7eb782ba4db8dcf29c01c25e04071973a464a31dd96016dcdbe3ec9427).
They are shared libraries: p3pc finds them next to itself first (its RUNPATH is $ORIGIN). To replace the FFmpeg libraries, build your own with the same recipe or a
modified FFmpeg of the same version and put the files beside p3pc; to use your distribution's SDL3 (3.2 or newer) delete libSDL3.so.0 from this folder.
The project's own source is at https://github.com/Raikaru/Orpheus (MIT, see LICENSE and NOTICE).
EOF
  fi
fi
# --- the mod tool (docs/FIRST-MOD.md): the frozen orpheus-mods of tools/p3/orpheus_mods/freeze.py, x86-64 only (windows-x64, linux-x64)
if [ -n "$tools" ]; then
  case $target in windows-x64) tool=orpheus-mods.exe ;; linux-x64) tool=orpheus-mods ;; *) echo "package.sh: --tools is for windows-x64 and linux-x64 (the tool is an x86-64 program)" >&2; exit 2 ;; esac
  [ -f "$tools/$tool" ] || { echo "package.sh: no $tools/$tool (python3 tools/p3/orpheus_mods/freeze.py DIR --check)" >&2; exit 2; }
  cp "$tools/$tool" "$stage/$tool"
fi
if [ -n "$symbols" ]; then
  mkdir -p "$symbols"
  bid=$(printf '%s' "$commit" | cut -c1-12)
  cp "$exe" "$symbols/$name-$bid-$exe_name"
fi

# --- the texts
cp "$repo/docs/QUICKSTART.txt" "$stage/QUICKSTART.txt"
cp "$repo/LICENSE" "$repo/NOTICE" "$repo/THIRD_PARTY.md" "$stage/"
if [ -n "$glibc" ]; then
  # one file in the repository, one glibc per Linux package: the i386 package's (the Debian 13 i386 libraries) stays as the file says, the x86-64 package says what it measured
  python3 - "$repo/recomplauncher.json" "$stage/recomplauncher.json" "$glibc" << 'EOF'
import json, sys
src, dst, glibc = sys.argv[1:4]
doc = json.load(open(src, encoding="utf-8"))
doc["system"]["linux"]["glibc"] = glibc
open(dst, "w", encoding="utf-8", newline="\n").write(json.dumps(doc, indent=2, ensure_ascii=False) + "\n")
EOF
else
  cp "$repo/recomplauncher.json" "$stage/recomplauncher.json"
fi
cp "$repo"/LICENSES/* "$stage/LICENSES/"
cp "$repo"/third_party/licenses/* "$stage/third_party/licenses/"
cp "$repo/third_party/miniz/LICENSE" "$stage/third_party/miniz/LICENSE"
{
  printf 'Orpheus %s (%s)\n' "$version" "$target"
  printf 'built from https://github.com/Raikaru/Orpheus commit %s\n' "$commit"
  case $target in
    windows-x64) echo 'compiler: llvm-mingw x86_64-w64-mingw32 (UCRT), clang 23.1.3' ;;
    windows-i386) echo 'compiler: llvm-mingw i686-w64-mingw32 (UCRT), clang 23.1.3' ;;
    linux-i386) echo 'compiler: clang 19.1.7 (Debian 13 trixie), i386' ;;
    linux-x64) echo "compiler: clang 19.1.7 (Debian 13 trixie), x86-64, position independent; SDL3 3.4.22 and FFmpeg 7.1.6 (LGPL) shipped beside p3pc; needs glibc $glibc or newer" ;;
  esac
  printf 'early and incomplete: no game data is included; you need your own disc image of Persona 3 FES (USA), see QUICKSTART.txt\n'
} > "$stage/VERSION.txt"

# --- the zip: one folder, fixed order and times (so the same files make the same zip), Unix modes kept
python3 - "$stage" "$out/$name.zip" << 'EOF'
import os, sys, zipfile
root, dest = sys.argv[1], sys.argv[2]
epoch = (2026, 1, 1, 0, 0, 0)
top = os.path.basename(root)
files = []
for d, dirs, names in os.walk(root):
    dirs.sort()
    for n in sorted(names):
        files.append(os.path.join(d, n))
with zipfile.ZipFile(dest, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
    for f in sorted(files):
        rel = top + "/" + os.path.relpath(f, root).replace(os.sep, "/")
        info = zipfile.ZipInfo(rel, epoch)
        info.compress_type = zipfile.ZIP_DEFLATED
        name = os.path.basename(f)
        exe = name in ("p3pc", "orpheus-mods") or (name.startswith("lib") and ".so" in name)
        info.external_attr = ((0o755 if exe else 0o644) | 0o100000) << 16
        with open(f, "rb") as fh:
            z.writestr(info, fh.read(), compresslevel=9)
EOF
ls -l "$out/$name.zip"
sha256sum "$out/$name.zip"
