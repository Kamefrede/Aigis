#!/bin/bash
# The launcher a mod manager is pointed at (src/platform/win32/pcsx2_orpheus.c; docs/MODS.md "One-time setup"): pcsx2-orpheus.exe must start
# the p3pc.exe beside it with exactly the arguments it was given, in the folder it was started in, with the environment it was given, pass
# the standard output on, and exit with that program's exit code. A player's mod manager never waits for it and never shows its output, so
# these are the only things it has to get right.
#
#   tools/p3/tests/launcher.sh CC BUILD_DIR [WINE]
#
# CC is the Windows compiler that builds the p3pc.exe stand-in (tools/p3/tests/launcher_stub.c), BUILD_DIR holds the pcsx2-orpheus.exe under
# test, WINE is how a Windows program is started here (default `wine`). Run by .github/actions/build/test.sh for the windows-x64 target;
# the real p3pc.exe of the build is checked too (its --version through the launcher must be its own).
set -u
case ${1:-} in ''|--help|-h) sed -n '2,12p' "$0"; exit 0 ;; esac
cc=$1 build=$2 wine=${3:-wine}
read -r -a winecmd <<< "$wine"    # `wine`, or a wrapper: the test runs the same on a Windows host with a "just start it" shim
here=$(cd "$(dirname "$0")" && pwd)
build=$(cd "$build" && pwd)
[ -f "$build/pcsx2-orpheus.exe" ] || { echo "launcher: no $build/pcsx2-orpheus.exe (a dependency of p3pc: cmake/p3/900-link.cmake)" >&2; exit 1; }
d=$build/launcher-test
rm -rf "$d"          # this test's own build output (the build directory, never a source file)
mkdir -p "$d/stub" "$d/nowhere" "$d/work"
cp "$build/pcsx2-orpheus.exe" "$d/stub/pcsx2-orpheus.exe"
cp "$build/pcsx2-orpheus.exe" "$d/nowhere/pcsx2-orpheus.exe"    # no p3pc.exe beside it
"$cc" -O1 -o "$d/stub/p3pc.exe" "$here/launcher_stub.c" || { echo "launcher: the p3pc.exe stand-in did not build" >&2; exit 1; }
: > "$d/work/launcher-stub-cwd"   # the stand-in reports whether its own folder is the launcher's

fail=0
ok() { echo "launcher: ok: $*"; }
bad() { echo "launcher: FAIL: $*" >&2; fail=1; }
line() { # description file line-number expected (CR stripped: a Windows program ends its lines with CRLF)
  local got
  got=$(sed -n "${3}p" "$2" | tr -d '\r')
  if [ "$got" = "$4" ]; then ok "$1"; else bad "$1 (expected '$4', got '$got' in $2)"; fi
}

# 1. the arguments (one with a space, the -- separator Aemulus passes), the folder, the environment, the output, the exit code.
( cd "$d/work" && LAUNCHER_STUB_MARK="a mark with spaces" "${winecmd[@]}" "$d/stub/pcsx2-orpheus.exe" "first arg" -- "second arg" > "$d/out.txt" 2> "$d/err.txt" )
rc=$?
if [ $rc = 7 ]; then ok "the program's exit code comes back ($rc)"; else bad "exit code is $rc, wanted 7"; fi
line "the argument count" "$d/out.txt" 1 "argc 4"
arg0=$(sed -n '2p' "$d/out.txt" | tr -d '\r')
case ${arg0,,} in "arg 0 <"*p3pc.exe">") ok "the program is started as the p3pc.exe beside the launcher" ;; *) bad "argument 0 is '$arg0'" ;; esac
line "an argument with a space" "$d/out.txt" 3 "arg 1 <first arg>"
line "the -- separator" "$d/out.txt" 4 "arg 2 <-->"
line "the argument after --" "$d/out.txt" 5 "arg 3 <second arg>"
line "the launcher's own folder is the program's folder" "$d/out.txt" 6 "cwd-marker found"
line "the environment is passed on" "$d/out.txt" 7 "mark <a mark with spaces>"
[ -s "$d/out.txt" ] || bad "the program's standard output did not reach the caller"

# 2. no p3pc.exe beside it: a start that cannot work says why and exits 2 (it must not wait for a click, and must not start anything).
( cd "$d/nowhere" && "${winecmd[@]}" "$d/nowhere/pcsx2-orpheus.exe" > "$d/none.out" 2> "$d/none.err" )
rc=$?
if [ $rc = 2 ]; then ok "a missing p3pc.exe exits 2"; else bad "a missing p3pc.exe exited $rc, wanted 2"; fi
case $(tr -d '\r' < "$d/none.err") in *p3pc.exe*) ok "a missing p3pc.exe says so on stderr" ;; *) bad "a missing p3pc.exe said '$(tr -d '\r' < "$d/none.err")'" ;; esac

# 3. the real game program of this build: --version through the launcher is its own (arguments, output and exit code with the game now).
if [ -f "$build/p3pc.exe" ]; then
    direct=$("${winecmd[@]}" "$build/p3pc.exe" --version 2>&1)
    through=$("${winecmd[@]}" "$build/pcsx2-orpheus.exe" --version 2>&1)
    if [ -n "$direct" ] && [ "$through" = "$direct" ]; then ok "p3pc.exe --version through the launcher: $through"; else bad "--version through the launcher ('$through') is not p3pc.exe's ('$direct')"; fi
fi

if [ $fail != 0 ]; then echo "launcher: FAILED" >&2; exit 1; fi
echo "launcher: OK"
