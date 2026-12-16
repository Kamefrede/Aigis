#!/bin/bash
# Runs the linux-x64 package as a player would, in clean containers (docs/RELEASING.md section 3): for each distribution an image with ONLY the packages that docs/QUICKSTART.txt tells a player to
# install (plus Xvfb, which stands in for a desktop), the zip unzipped with its file modes kept, and the New Game smoke route run from it, headless, with the audio hashed. It needs podman (or docker:
# PODMAN=docker), network access for the image builds (the runs themselves have none), python3, and your own disc image of Persona 3 FES (USA).
#
#   tools/p3/release/test_linux64.sh ZIP ISO [DISTRO ...]        DISTRO: debian ubuntu fedora arch arch-system-sdl3 (default: all five)
#
# Each run must end `exit 0` at flip 53,529 with the audio PCM hash c45de8799f7ead4d... (the proof matrix's numbers for newgame-4-18-exit.route: 74 steps, 0 TRAP lines): the verdict line says OK or FAILED.
# `arch-system-sdl3` deletes libSDL3.so.0 from the folder first and runs against Arch's own SDL3 (QUICKSTART: "to use your distribution's SDL3 delete libSDL3.so.0").
# The work (images, one directory per distribution with the run's output) is under WORK (default ./linux64-test): nothing outside it is written; the previous run's own output there is replaced.
set -uo pipefail
here=$(cd "$(dirname "$0")" && pwd)
repo=$(cd "$here/../../.." && pwd)
zip=${1:?usage: test_linux64.sh ZIP ISO [DISTRO ...]}; iso=${2:?usage: test_linux64.sh ZIP ISO [DISTRO ...]}; shift 2
distros=${*:-debian ubuntu fedora arch arch-system-sdl3}
work=${WORK:-$PWD/linux64-test}
pm=${PODMAN:-podman}
[ -f "$zip" ] && [ -f "$iso" ] || { echo "test_linux64: ZIP and ISO must be files" >&2; exit 2; }
mkdir -p "$work"
zip=$(cd "$(dirname "$zip")" && pwd)/$(basename "$zip"); iso=$(cd "$(dirname "$iso")" && pwd)/$(basename "$iso"); work=$(cd "$work" && pwd)
python3 "$repo/tools/p3/routes/flatten.py" "$repo/tools/p3/routes/newgame-4-18-exit.route" > "$work/ng.flat" || exit 2

# the packages of QUICKSTART.txt, per distribution (+ xvfb for the X11 path)
image_for() {   # distro -> image name; builds it when it is not there
  local d=$1 img=orpheus-linux64-test-$1 base pkgs
  $pm image exists "$img" 2> /dev/null && { echo "$img"; return; }
  case $d in
    debian) base=docker.io/library/debian:trixie-slim ;;
    ubuntu) base=docker.io/library/ubuntu:24.04 ;;
    fedora) base=docker.io/library/fedora:latest ;;
    arch|arch-system-sdl3) base=docker.io/library/archlinux:latest ;;
  esac
  case $d in
    debian|ubuntu) cat > "$work/Containerfile.$d" << EOF
FROM $base
ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends libgl1 libegl1 libgles2 libgl1-mesa-dri libegl-mesa0 libx11-6 libxext6 libxcursor1 libxi6 libxfixes3 libxrandr2 libxss1 libxkbcommon0 libwayland-client0 libwayland-cursor0 libwayland-egl1 libdecor-0-0 libasound2t64 libpulse0 xvfb xauth && rm -rf /var/lib/apt/lists/*
EOF
      ;;
    fedora) cat > "$work/Containerfile.$d" << EOF
FROM $base
RUN dnf -y --setopt=install_weak_deps=False install mesa-libGL mesa-libEGL mesa-libGLES mesa-dri-drivers libX11 libXext libXcursor libXi libXfixes libXrandr libXScrnSaver libxkbcommon libwayland-client libwayland-cursor libwayland-egl libdecor alsa-lib pulseaudio-libs xorg-x11-server-Xvfb xauth && dnf clean all
EOF
      ;;
    arch) cat > "$work/Containerfile.$d" << EOF
FROM $base
RUN pacman -Syu --noconfirm --needed mesa libglvnd libx11 libxext libxcursor libxi libxfixes libxrandr libxss libxkbcommon wayland libdecor alsa-lib libpulse xorg-server-xvfb xorg-xauth && pacman -Scc --noconfirm
EOF
      ;;
    arch-system-sdl3) cat > "$work/Containerfile.$d" << EOF
FROM $base
RUN pacman -Syu --noconfirm --needed mesa libglvnd libx11 libxext libxcursor libxi libxfixes libxrandr libxss libxkbcommon wayland libdecor alsa-lib libpulse sdl3 xorg-server-xvfb xorg-xauth && pacman -Scc --noconfirm
EOF
      ;;
    *) echo "test_linux64: unknown distribution $d" >&2; return 1 ;;
  esac
  $pm build -q -t "$img" -f "$work/Containerfile.$d" "$work" > /dev/null 2> "$work/build-$d.log" || return 1      # (the package managers' output is in build-<distro>.log)
  echo "$img"
}

rc_all=0
for d in $distros; do
  img=$(image_for "$d") || { echo "test_linux64: $d: the image did not build"; rc_all=1; continue; }
  dir=$work/$d; mkdir -p "$dir/pkg" "$dir/home"
  python3 - "$zip" "$dir/pkg" << 'EOF'
import os, sys, zipfile
z = zipfile.ZipFile(sys.argv[1])
for i in z.infolist():                  # what `unzip` does: the modes of the archive are kept
    p = os.path.join(sys.argv[2], i.filename)
    if i.filename.endswith("/"):
        os.makedirs(p, exist_ok=True)
        continue
    os.makedirs(os.path.dirname(p), exist_ok=True)
    open(p, "wb").write(z.read(i))
    os.chmod(p, (i.external_attr >> 16) & 0o777)
EOF
  pkg=$(ls -d "$dir"/pkg/Orpheus-*)
  [ "$d" = arch-system-sdl3 ] && rm -f "$pkg/libSDL3.so.0"        # (only the copy under WORK)
  rm -f "$dir/home/rc" "$dir/home/run.out" "$dir/home/audio.hash"
  timeout -s KILL 1200 $pm run --rm --network=none --security-opt label=disable --memory 2g --cpus 2 \
    -v "$pkg":/pkg:ro -v "$iso":/iso/disc.iso:ro -v "$dir/home":/home/p -v "$work/ng.flat":/ng.flat:ro \
    -e HOME=/home/p -e P4PC_ISO=/iso/disc.iso -e P4PC_TRAP_CONTINUE=1 -e P4PC_TURBO=2 -e P4PC_INPUT_STATE_LOG=1 -e P4PC_INPUT_SCRIPT=/ng.flat \
    -e P4PC_AUDIO_DUMP=/home/p/a.wav -e P4PC_AUDIO_HASH=/home/p/audio.hash -e P4PC_AUDIO_DUMP_MAX_MB=0 -e P4PC_CAPTURE_PNG=/home/p/shot_%d.png \
    -e P4PC_SAVE_DIR=/home/p/save -e P4PC_LOG_FILE=/home/p/p4pc.log -e SDL_AUDIODRIVER=dummy -e LIBGL_ALWAYS_SOFTWARE=1 -e GALLIUM_DRIVER=llvmpipe -e P4PC_HIDDEN_WINDOW=1 \
    -w /home/p "$img" sh -c 'cd /pkg && xvfb-run -a -s "-screen 0 1280x800x24" ./p3pc > /home/p/run.out 2>&1; echo $? > /home/p/rc'
  rc=$(cat "$dir/home/rc" 2> /dev/null || echo "?")
  exitline=$(grep -E '^\[input_script\] exit 0 at flip=53529 ' "$dir/home/run.out" 2> /dev/null | head -n 1)
  traps=$(grep -c 'TRAP' "$dir/home/run.out" 2> /dev/null); traps=${traps:-0}
  audio=$(sed -n 's/^sha256=\([0-9a-f]*\) .*/\1/p' "$dir/home/audio.hash" 2> /dev/null)
  if [ "$rc" = 0 ] && [ -n "$exitline" ] && [ "${traps:-1}" = 0 ] && [ "${audio:0:16}" = c45de8799f7ead4d ]; then verdict=OK; else verdict=FAILED; rc_all=1; fi
  echo "test_linux64: $d: $verdict (exit code $rc, $([ -n "$exitline" ] && echo 'exit 0 at flip 53,529' || echo 'no end'), $traps TRAP lines, audio ${audio:0:16}...)"
done
exit $rc_all
