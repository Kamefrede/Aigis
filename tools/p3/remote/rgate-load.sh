#!/bin/bash
# rgate-load.sh: the "pause new Orpheus jobs" rule of a lent host as a queue gate (`rqueue.sh run --gate 'bash .../rgate-load.sh'`): exit 0 = go ahead; exit 1 with the reason on stdout = not now.
# A lent host whose owner's own jobs have priority: load average over 12, or free disk under 12 GB on the home filesystem. Overrides: ORPHEUS_GATE_LOAD, ORPHEUS_GATE_DISK_GB, ORPHEUS_GATE_PATH.
l=$(awk '{ print $1 }' /proc/loadavg)
f=$(df -BG --output=avail "${ORPHEUS_GATE_PATH:-$HOME}" | tail -n 1 | tr -dc 0-9)
if awk -v l="$l" -v m="${ORPHEUS_GATE_LOAD:-12}" 'BEGIN { exit !(l > m) }'; then echo "load average $l > ${ORPHEUS_GATE_LOAD:-12}"; exit 1; fi
if [ "${f:-0}" -lt "${ORPHEUS_GATE_DISK_GB:-12}" ]; then echo "free disk ${f:-0} GB < ${ORPHEUS_GATE_DISK_GB:-12}"; exit 1; fi
exit 0
