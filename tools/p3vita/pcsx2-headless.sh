#!/usr/bin/env bash
# Boots a retail PS2 ISO in headless PCSX2 (v2.8.2 AppImage, extracted) on Xvfb with PINE enabled.
#
#   pcsx2-headless.sh start ISO     boot and leave running
#   pcsx2-headless.sh shot NAME     screenshot to $P3VITA_PCSX2_SHOTS/NAME.png (default $ROOT/shots)
#   pcsx2-headless.sh stop          quit PCSX2 and Xvfb
#
# Needs the user's own BIOS in $ROOT/portable/bios (never committed) and the AppImage extracted
# to $ROOT/app/squashfs-root. PINE socket: $XDG_RUNTIME_DIR/pcsx2.sock (slot 28011).
set -euo pipefail

root="${P3VITA_PCSX2_ROOT:-$HOME/.cache/p3vita/pcsx2}"
bin_dir="$root/app/squashfs-root/usr/bin"
data="$root/portable"
bios_file="${P3VITA_PCSX2_BIOS:-SCPH-70012_BIOS.BIN}"
shots="${P3VITA_PCSX2_SHOTS:-$root/shots}"
display=":92"

write_config() {
    mkdir -p "$data"/{inis,logs,memcards,snapshots,sstates,cache,bios}
    touch "$bin_dir/portable.txt"
    for d in inis logs memcards snapshots sstates cache bios; do
        ln -sfn "$data/$d" "$bin_dir/$d"
    done
    [[ -f "$data/inis/PCSX2.ini" ]] && return
    cat > "$data/inis/PCSX2.ini" <<EOF
[UI]
SettingsVersion = 1
SetupWizardIncomplete = false
ConfirmShutdown = false
[Folders]
Bios = $data/bios
[Filenames]
BIOS = $bios_file
[EmuCore]
EnablePINE = true
PINESlot = 28011
EnableFastBoot = true
HostFs = true
[SPU2/Output]
OutputModule = nullout
EOF
}

case "${1:-}" in
start)
    iso="${2:?usage: pcsx2-headless.sh start ISO}"
    [[ -f "$data/bios/$bios_file" ]] || { echo "missing BIOS $data/bios/$bios_file" >&2; exit 1; }
    write_config
    pgrep -x Xvfb >/dev/null || { setsid Xvfb "$display" -screen 0 1280x960x24 >/dev/null 2>&1 & sleep 2; }
    DISPLAY="$display" QT_QPA_PLATFORM=xcb setsid nohup "$root/app/squashfs-root/AppRun" \
        -batch -nogui -fastboot -- "$iso" > "$root/run.log" 2>&1 < /dev/null &
    ;;
shot)
    mkdir -p "$shots"
    DISPLAY="$display" import -window root "$shots/${2:?usage: pcsx2-headless.sh shot NAME}.png"
    ;;
stop)
    pkill -x AppRun || true
    pkill -x pcsx2-qt || true
    pkill -x Xvfb || true
    ;;
*)
    sed -n '2,8p' "$0" >&2
    exit 1
    ;;
esac
