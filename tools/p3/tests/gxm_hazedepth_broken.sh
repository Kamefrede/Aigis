#!/usr/bin/env bash
# gxm_hazedepth_broken.sh: gxm_hazedepth_test must fail for hazedepth.h with any one of these wrong. Run from the repository's root.
set -euo pipefail
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
# name @ the text @ what replaces its first match
variants=(
  "another target's draws taken@!d->main || @"
  "draws that write no depth taken@ || !d->depthWrite@"
  "every solid lost@: GXM_HAZE_SOLID;@: GXM_HAZE_PASSED;"
  "alpha-tested draws taken whole@d->tested ? GXM_HAZE_TESTED : @"
  "alpha-tested draws left out@d->tested ? GXM_HAZE_TESTED@d->tested ? GXM_HAZE_PASSED"
  "a depth clear taken for a solid@return GXM_HAZE_EMPTIED@return GXM_HAZE_SOLID"
  "a depth clear passed over@return GXM_HAZE_EMPTIED@return GXM_HAZE_PASSED"
  "the box not narrowed in x@) / w;@);"
  "the box not narrowed in y@) / h;@);"
  "the box not moved in x@clip[k] - x * clip[12 + k]@clip[k]"
  "y up for down@y = 1.0f - (float)(box[1] + box[3]) / height@y = (float)(box[1] + box[3]) / height - 1.0f"
  "the farthest layer taken nearer@clip[8 + k] - far * clip[12 + k]@clip[8 + k] - 0.5f * far * clip[12 + k]"
  "every solid before the layers@clip[8 + k] - far * clip[12 + k] + clip[12 + k]@0.0f"
  "the screen's height kept@view[4 + k] = 0.0f@(void)0"
  "the solids' draws free@ - (float)solids * GXM_HAZE_SOLID_NS@"
  "the solids' vertices free@ - (float)indices * GXM_HAZE_INDEX_NS@"
  "the farthest layer not cut at@{0, 0, -1, far}@{0, 0, 0, 1}"
  "the screen's bottom not cut at@{0, 1, 0, 1}@{0, 0, 0, 1}"
  "the screen's side not cut at@{-1, 0, 0, 1}@{0, 0, 0, 1}"
  "bounds around the camera counted@if (!(nearest > 0.0f)) return 0.0f;@"
  "bounds across the layer whole@(layer - nearest) / (farthest - nearest)@layer > nearest"
  "a solid before forgotten@(1.0f - t->nearer[y][x]) * share@share"
  "every solid the first@t->nearer[y][x] += more;@"
  "the layers' pixels not counted@again += more * l->pixels[y][x]@again += more"
  "pixels off the target drawn@pixels / area@pixels / ((x1 - x0) * (y1 - y0))"
  "layers off the left kept@gxm_maxf(box[0], 0.0f)@box[0] < 0.0f ? 0.5f : box[0]"
  "the tiles above not added@above[x] += row@row"
  "the tiles to the left not added@row += l->pixels[y][x]@row = l->pixels[y][x]"
  "a span's start whole@step[0] = (float)GXM_HAZE_TILE - step[1]@step[0] = (float)GXM_HAZE_TILE"
  "a span's end whole@step[2] = -(float)GXM_HAZE_TILE - step[3]@step[2] = 0.0f"
  "one tile short across@(1u << in[2]) - (1u << in[0])@(1u << in[2]) / 2u - (1u << in[0])"
  "fine by the larger value@ < 0.0f || t * 2.0f > squares@ < 0.0f && t * 2.0f > squares"
  "fine only past one value@ || t * 2.0f > squares@"
  "the redraw free@ + f->redrawn * GXM_HAZE_REDRAWN_PIXEL_NS@"
  "always soft@if (frameNs >= GXM_HAZE_HEAVY_NS)@if (1)"
  "never soft@if (frameNs >= GXM_HAZE_HEAVY_NS)@if (0)"
  "no hold@h->calm >= GXM_HAZE_CALM_FRAMES@frameNs < GXM_HAZE_HEAVY_NS"
  "calm frames not in a row@(uint8_t)(h->calm + 1u) : 0@(uint8_t)(h->calm + 1u) : h->calm"
  "calm at the line@frameNs <= GXM_HAZE_CALM_NS@frameNs <= GXM_HAZE_HEAVY_NS"
  "soft for good@h->soft = h->calm = 0@(void)0"
  "calm forgets the finer@h->soft = h->calm = 0@*h = (GxmHazeHold){0}"
  "finer in any frame@if (frameNs < GXM_HAZE_HEAVY_NS) return 0@(void)frameNs"
  "finer for one frame@*held = GXM_HAZE_CALM_FRAMES@*held = 0"
  "finer for good@--*held@(void)held"
)
check() {
    local dir="$work/$1" name from to
    IFS=@ read -r name from to <<<"$2"
    mkdir -p "$dir/src/render/gxm" "$dir/tools/p3/tests"
    cp src/render/gxm/hazedepth.h src/render/gxm/cover.h "$dir/src/render/gxm/"
    cp tools/p3/tests/gxm_hazedepth_test.c "$dir/tools/p3/tests/"
    FROM=$from TO=$to python3 - "$dir/src/render/gxm/hazedepth.h" <<'P' || { echo "NOT APPLIED: $name"; return 1; }
import os, sys
text = open(sys.argv[1]).read()
if os.environ['FROM'] not in text: sys.exit(1)
open(sys.argv[1], 'w').write(text.replace(os.environ['FROM'], os.environ['TO'], 1))
P
    cc -std=c11 -O2 -w "$dir/tools/p3/tests/gxm_hazedepth_test.c" -lm -o "$dir/test" || { echo "NOT BUILT: $name"; return 1; }
    if timeout 60 "$dir/test" >"$dir/out" 2>&1; then echo "NOT CAUGHT: $name"; return 1; fi
    echo "caught: $name"
}
pids=() failed=0
for i in "${!variants[@]}"; do check "$i" "${variants[$i]}" & pids+=($!); done
for p in "${pids[@]}"; do wait "$p" || failed=1; done
exit $failed
