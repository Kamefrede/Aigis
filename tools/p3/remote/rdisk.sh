#!/bin/bash
# rdisk.sh [HOST...] [--top N]
# Read-only: how full is ~/orpheus on the run / build hosts (default: <shared-host> <build-host> <picture-host>), against Izanagi's rule (12/6: ~/orpheus under 30 GB on every host) and the guard
# of rrun-remote.sh / rbuild-remote.sh (nothing starts above ORPHEUS_DISK_LIMIT_GB, 25). Per host: `du -sx ~/orpheus` (one filesystem: the container overlay mounts are not counted twice), the
# filesystem's free space, the largest directories two levels down (run directories by tag, the container store, the discs, build homes), the run directories and wine prefixes with their age and
# owner mark, and the sibling build homes `~/orpheus-*` that <build-host> keeps outside ~/orpheus (not part of the rule). Nothing is removed; clean your own: `ssh HOST rm -rf orpheus/run/<tag>`.
# Exit code: 0 all hosts under the limit, 1 a host over it (or not answering).
HERE=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
TOP=12; HOSTS=()
while [ $# -gt 0 ]; do
  case $1 in
    --top) TOP=$2; shift ;;
    -h|--help) sed -n 2,9p "$0"; exit 0 ;;
    -*) echo "rdisk.sh: unknown argument $1" >&2; exit 2 ;;
    *) HOSTS+=("$1") ;;
  esac
  shift
done
[ ${#HOSTS[@]} -gt 0 ] || read -ra HOSTS <<< "${ORPHEUS_BUILD_HOSTS:-${ORPHEUS_BUILD_HOST:-}} ${ORPHEUS_RUN_HOSTS:-} ${ORPHEUS_PICTURE_HOST:-}"
[ ${#HOSTS[@]} -gt 0 ] || { echo "rdisk.sh: name hosts, or set ORPHEUS_BUILD_HOSTS / ORPHEUS_RUN_HOSTS / ORPHEUS_PICTURE_HOST" >&2; exit 2; }
RC=0
for h in "${HOSTS[@]}"; do
  out=$(ssh -o BatchMode=yes -o ConnectTimeout=8 "$h" "TOP=$TOP bash -s" 2> /dev/null <<'EOS'
O=$HOME/orpheus
mb=$(du -sxm --exclude='*/overlay/*/merged' "$O" 2> /dev/null | awk '{ n = $1 } END { print n + 0 }')
lim=${ORPHEUS_DISK_LIMIT_GB:-25}
st="under the limit"; [ "$mb" -gt $((lim * 1024)) ] && st="OVER the $lim GB limit (nothing starts there)"; [ "$mb" -gt 30720 ] && st="OVER 30 GB"
echo "$(hostname): ~/orpheus $(awk -v m="$mb" 'BEGIN { printf "%.1f", m / 1024 }') GB (du -sx) - $st; filesystem free: $(df -h --output=avail "$O" | tail -1 | tr -d ' ')"
echo "  largest (du -x, MB):"; du -xm --exclude='*/overlay/*/merged' --max-depth=2 "$O" 2> /dev/null | sort -rn | sed -n "2,$((TOP + 1))p" | sed 's/^/    /'
echo "  run directories / wine prefixes (MB, age, owner):"
for d in "$O"/run/*/ "$O"/wine/*/; do
  [ -d "$d" ] || continue
  t=$(basename "$d"); age=$(( ($(date +%s) - $(stat -c %Y "$d")) / 60 ))
  echo "    $(du -sxm "$d" | cut -f1) MB  $(basename "$(dirname "$d")")/$t  ${age} min  $(cat "$O/run-owner/$t" 2> /dev/null)"
done | sort -rn | head -n "$TOP"
sib=$(ls -d "$HOME"/orpheus-*/ 2> /dev/null | wc -l)
[ "$sib" -gt 0 ] && echo "  build homes outside ~/orpheus (~/orpheus-*, $sib of them, not part of the rule): $(du -sxm "$HOME"/orpheus-*/ 2> /dev/null | awk '{ s += $1 } END { printf "%.1f GB", s / 1024 }')"
[ "$mb" -le $((lim * 1024)) ]
EOS
  ); rc=$?
  if [ -z "$out" ]; then echo "$h: no answer"; RC=1; continue; fi
  echo "$out"
  [ $rc = 0 ] || RC=1
done
exit $RC
