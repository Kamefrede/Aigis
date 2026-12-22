#!/usr/bin/env bash
# gxm_state_broken.sh: gxm_state_test must fail for state.h with any one of these wrong. Run from the repository's root.
set -euo pipefail
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
# name | the text in state.h | what replaces its first match
variants=(
  "a raster field keeps its old bits|(s->want.raster & ~field) \| value|s->want.raster \| value"
  "cull mode not sent|if (changed & GXM_RASTER_CULL)|if (0)"
  "fragment program switch not sent|if (changed & GXM_RASTER_PROGRAM)|if (0)"
  "stencil reference not shifted|(v & GXM_RASTER_REF) >> 8|v & GXM_RASTER_REF"
  "stencil operations swapped|(SceGxmStencilOp)(v >> 6 & 7u)|(SceGxmStencilOp)(v >> 3 & 7u)"
  "stencil masks swapped|(uint8_t)(v >> 9), (uint8_t)(v >> 17)|(uint8_t)(v >> 17), (uint8_t)(v >> 9)"
  "clip's far corner not compared| \|\| want->clip[1] != have->clip[1]|"
  "uniforms kept over a vertex program|have->vp = want->vp, have->u = NULL|have->vp = want->vp"
  "reserve kept over a fragment program|, s->fragmentReserved = 0|"
  "second stream not compared|want->stream[k] != have->stream[k]|want->stream[0] != have->stream[0]"
  "texture compared by its first word|t, sizeof *t) == 0|t, 4) == 0"
  "one stale texture at a time|s->stale \|= 1u|s->stale = 1u"
  "textures sent again|s->stale = 0;|"
  "palette not compared|want->palette != have->palette|have->palette == NULL"
  "vertex uniforms compared in part|GXM_VERTEX_UNIFORMS * sizeof(float)) != 0|4) != 0"
  "vertex uniforms not remembered|have->u = want->u;|"
  "fragment uniforms compared in part|sizeof have->fragment) == 0|4 * sizeof(float)) == 0"
  "fragment uniforms not remembered|memcpy(have->fragment, want->fragment, sizeof have->fragment);|"
  "factor sent as the test|&want->fragment[5]|&want->fragment[4]"
  "a scene keeps the last one's state|memset(s, 0, sizeof *s);|"
  "calls miscounted|calls += 2;|calls++;"
)
check() {
    local dir="$work/$1" name from to
    IFS='|' read -r name from to <<<"${2//\\|/$'\x01'}"
    from=${from//$'\x01'/|} to=${to//$'\x01'/|}
    mkdir -p "$dir/src/render/gxm" "$dir/tools/p3/tests"
    cp src/render/gxm/state.h "$dir/src/render/gxm/"
    cp tools/p3/tests/gxm_state_test.c "$dir/tools/p3/tests/"
    FROM=$from TO=$to python3 - "$dir/src/render/gxm/state.h" <<'P' || { echo "NOT APPLIED: $name"; return 1; }
import os, sys
text = open(sys.argv[1]).read()
if os.environ['FROM'] not in text: sys.exit(1)
open(sys.argv[1], 'w').write(text.replace(os.environ['FROM'], os.environ['TO'], 1))
P
    cc -std=c11 -O2 -w "$dir/tools/p3/tests/gxm_state_test.c" -o "$dir/test" || { echo "NOT BUILT: $name"; return 1; }
    if "$dir/test" >"$dir/out"; then echo "NOT CAUGHT: $name"; return 1; fi
    echo "caught: $name ($(head -1 "$dir/out"))"
}
pids=() failed=0
for i in "${!variants[@]}"; do check "$i" "${variants[i]}" & pids+=($!); done
for pid in "${pids[@]}"; do wait "$pid" || failed=1; done
exit $failed
