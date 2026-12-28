#!/usr/bin/env python3
"""Predicts the GXM back half's GPU ms per frame on a retail Vita (stock clocks) from a frame capture (src/render/packet/p4pkt.h).

    gpu-model.py CAPTURE [--as-of c0f545a|main] [--top N] [--scale S] [--fuse main|off|raw|round|floor] [--haze-scale 0|2|4] [--entry]
    gpu-model.py --calibrate    refits PARAMS: the menu bench variants, then mesh_instruction_ns on one scene window; prints both fits and the
                                held-out check of every other scene window (SCENES)
    gpu-model.py --table        per calibration capture: measured, model at c0f545a and main, main's top classes

--calibrate and --table read the folder $P3VITA_CAPTURES: bench.log (the replay app's bench of menu-520 on a Vita), the logs of the hardware
runs as SCENE-ROUTE.log (perf windows) and the captures *.p3f that BENCH_LOG, MENU and SCENES name (made with the Linux build).

The draws are built as src/render/gxm/gxm.c read_capture builds them (asset slots, targets, clears, RpMatFX passes, the DATE stencil route),
and each pass's triangles are clipped and rasterised on a grid of one sample per S x S pixels (default 2) with a depth
buffer, so a fragment is counted shaded only when the GPU would shade it:
- a draw whose program can discard, or that blends or masks colour, shades every fragment that passes the depth (and stencil) test;
- an opaque draw with no discard is deferred, as the SGX's hidden-surface removal does: a later opaque fragment in front removes it, a
  translucent or discard fragment over it makes it shade first.

`--as-of c0f545a` is the build the calibration measured on hardware: every draw ran kFragmentSource (discard), and every GEQUAL/GREATER test with
FB_ONLY or RGB_ONLY drew twice. `--as-of main` mirrors src/render/gxm/alphatest.h: the test drawn once when it cannot fail or cannot matter, the latter also
where gxm.c depth_reads drops a depth write no later test can see (a flat Im2D draw that tests depth, no later test farther up to a
depth clear);
each draw runs gxm.c fragment_source's variant with only what it uses (texture, discard, fog, FIX; the cost of each from the bench's
classes, the fog and FIX split UNVERIFIED); a clear joins the clear before it in its pass, and is drawn with the colour-only variant, or,
when it writes depth alone, with the fragment program disabled (costed as no fragment work: UNVERIFIED on hardware); a DATE run's stencil
seed covers the union of its draws' boxes (gxm.c mesh_box, im_box), not the whole target; a stamp writing alpha alone and the layer blended
by that alpha after it (gxm.c clip_to_support) shade only inside the stamp's alpha-support polygon, which a stencil draw with the fragment
program disabled marks first, and the layer is drawn again outside it, blending off, for its alpha write, unless a later draw rewrites
every alpha before any draw reads it (gxm.c alpha_reads); blending is off where it cannot change a pixel (gxm.c new_draw, main_blend): on a
draw writing alpha alone (costed as the bench's no-blend saving, measured with every channel written: UNVERIFIED for an alpha-only write)
and on an over-blend whose every fragment has alpha 1, which is then opaque; a draw writing alpha alone that no stamp's layer reads is
drawn only over the box where a later draw reads that alpha before a rewrite, through a region clip of whole 32 x 32 tiles, and not at all
when none does (gxm.c alpha_reads; two corner triangles of separate draws that share a diagonal rewrite it all, as two in one draw); a
mesh bucket wholly beyond one side of the view is left out with its RpMatFX passes (gxm.c add_mesh; unskinned, its box: cover.h
gxm_box_outside; skinned, its bone spheres placed by the draw's palette: cover.h gxm_spheres_outside);
an Im triangle list whose alpha nothing reads, writing no depth, leaves out each triangle that writes only that alpha: alpha 0 at its three
vertices under a blend weighing Cs by As (a mesh whose every vertex has alpha 0 is left out whole), colour 0 at them (fog off) under one adding or subtracting Cs (gxm.c drop_unseen); an Im3D
triangle list blended by As, with no test and no depth write, is drawn run by run (a particle's quad), each run inside its texture's cells
above the draw's dead level (the texel alphas the GS's whole alpha makes 0 under its largest vertex alpha), which a stencil draw with the
fragment program disabled marks first, and not at all when no texel is above it (gxm.c cut_to_cells), and so is such an Im2D list, at
level 0, where no later draw reads its alpha; one that drop_unseen leaves
triangles out of is cut at the same level, less its runs left out whole (gxm.c keep_seen_runs); where a later draw reads its alpha,
the run of such draws is drawn again after its last, alpha alone, blending off, run by run in reverse, a pixel shaded by the first run to
reach it, less each run inside the outline of a run drawn before it and farther (gxm.c restore_alpha, cover.h gxm_run_hides).
`--fuse MODE` draws main as built with gxm.c P3GXM_FUSE (raw by default, as main builds; off: two draws): each stamp and layer pair that gxm.c fuse_pairs
fuses (the layer writes every channel, its alpha is never read, both draws have the same primitive, indices and positions) is one draw of
the layer's program plus the stamp's texture read and the quantisation's instructions (FUSE_INSTRUCTIONS, UNVERIFIED), inside the stamp's
stencil cut when the pair is cut.
`--haze-scale N` draws main as built with gxm.c P3GXM_HAZE_LOWRES and P3GXM_HAZE_SCALE=N (4 by default, as main builds; 0: full size): the haze segments (find_haze: runs of haze draws
that each save more than their composite costs, whose texels span at least the target's scale in pixels over all but HAZE_FINE_SHARE of their area) on a target 1/N the frame's
width and height, untested, in its own scene (its clear, each run inside its cells, every
fragment shaded); in the main scene the composite at the group's farthest depth, depth-tested, then the group's draws as main draws them
where the composite was not drawn (Pass.under), and the group's alpha written again where read.
A segment that only adds and costs enough to redraw (Segment.choose_depth) is tested on the target against the depth of the solids before it,
and the main scene gets its composite alone.

A mesh pass's vertex work is per vertex it shades, the misses of a FIFO post-transform cache (VERTEX_CACHE) over its index stream, each
costing a fixed part plus its vertex program's primary instructions (PARAMS mesh_shade_ns, mesh_instruction_ns). At main each pass runs
gxm.c mesh_program_source's program for its switches (MESH_INSTRUCTIONS) and walks its bucket in the order gxm.c bucket_indices keeps
(walk_buckets: as recorded, tipsify where triangle order cannot show).

GPU ms = vertex + fragment, as the perf line counts them (gpu: main scene end to fragment done; vertex: to vertex done): the fragment phase
of a scene starts after its vertex phase. At c0f545a the camera-texture target scenes ran while the CPU still issued the main scene, so the
measured `gpu` leaves them out; at main, with frames in flight, they count. Both are printed.
"""
import argparse
import collections
import math
import os
import struct
import sys
from pathlib import Path

WIDTH, HEIGHT = 960, 544
NONE = 0xFFFFFFFF
MAX_BONES = 256
MAX_ASSETS = 4096

# Program features with no bench variant of their own. Split of the measured uber-minus-textured cost (4.1 ns): the discard's share is the
# vitaGL discard-over-blend figure (measured on a Vita: 2.33 vs 1.85 ms a 960x544 layer, 0.92 ns), the alpha compare
# is one instruction (0.56 ns, measured the same way); fog lerp, FIX and their uniforms take the rest. UNVERIFIED split: only the sum is measured.
DISCARD_NS_GUESS = 0.92
COMPARE_NS = 0.56
INSTRUCTION_NS = 0.56
# The quantisation of a fused pair's alpha (gxm.c P3GXM_FUSE): the raw alpha none; a multiply-add, a floor and a multiply otherwise.
# gxm.c kFlashSource over the fused pair's program: 4 instructions for 3, both in halves (the GXPs)
FLASH_INSTRUCTIONS = 1
# gxm.c kTwiceSource over the textured program in floats: 5 instructions in halves for 3 (the GXPs)
TWICE_INSTRUCTIONS = 2
# gxm.c FP_SUBTRACT over the variant in floats: the GS's whole alpha under Cd - Cs * As, 6 instructions for 3 (the GXPs), and
# FP_SUBTRACT_SCALED's, the texture alone, in halves: 4
SUBTRACT_INSTRUCTIONS = 3
SUBTRACT_SCALED_INSTRUCTIONS = 1
# The instructions of the programs gxm.c runs in half floats: in halves, and in floats as the bench measured the textured and the colour
# program. Read from the GXPs of the Vita's compiler, less the NOPs and PHASes. That one of them costs INSTRUCTION_NS is UNVERIFIED.
# "fp": the variant's (textured, discard, fog, fix). A variant not named here runs in floats.
HALF_INSTRUCTIONS = {
    "fp": {(False, False, False, False): (0, 1), (True, False, False, False): (1, 3), (False, False, False, True): (1, 3),
           (True, False, False, True): (2, 4), (False, False, True, False): (3, 5), (True, False, True, False): (4, 6),
           (False, False, True, True): (4, 7), (True, False, True, True): (5, 8),
           (False, True, False, True): (4, 5), (False, True, True, True): (8, 9)},
    "fused-raw": {(False, False, False, False): (1, 2), (True, False, False, False): (3, 5), (False, False, True, False): (3, 6),
                  (True, False, True, False): (4, 7), (False, False, False, True): (3, 5), (True, False, False, True): (3, 6),
                  (False, False, True, True): (5, 7), (True, False, True, True): (6, 9)},
    "dual-1": {(True, False, False, False): (4, 6), (True, False, True, False): (7, 9)},
    "dual-2": {(True, False, False, False): (3, 5), (True, False, True, False): (6, 7)},
}
FUSE_INSTRUCTIONS = {"raw": 0, "round": 3, "floor": 3}
# What the fused pass costs beyond its texture read and instructions: fusing saved 1.81 ms on hardware over date94-1370's 2.14 M fused
# fragments and 0.18 ms over the ramp's 0.52 M, where the model saves 4.01 and 0.96 (the replay app's
# fusion probe).
FUSED_NS = 1.12
# gxm.c P3GXM_HAZE_LOWRES: the haze target's key in Capture.targets; what a segment saves per on-screen pixel its draws cover (a cut one
# inside its cells) and costs per pixel of its composite, and what the haze target's scene costs whatever is on it, which gxm.c find_im3d_haze
# weighs (HAZE_PIXEL_NS); the most segments a frame takes; the height of a composite's rows; the stencil bit the composite marks, which a
# segment's runs of cells stay under (HAZE_BEHIND)
HAZE = "haze"
HAZE_PIXEL_NS = 1.0
HAZE_SUBTRACT_WEIGHT = 1.9  # gxm.c's: a subtracted layer's pixel, and its redraw, against an added one's
HAZE_COMPOSITE_NS = 1.8
HAZE_SCENE_NS = 0.8e6
HAZE_SEGMENTS = 4
HAZE_ROW = 32
HAZE_BEHIND = 0x80
# gxm.c HAZE_FINE_SHARE: the most of a group's triangles' area where a texel spans fewer pixels than the haze target's scale
HAZE_FINE_SHARE = 1.0 / 64.0
HAZE_ADD_FINE_SCALE, HAZE_ADD_FINE_SHARE = 3, 1.0 / 8.0  # an additive layer's own, for texels that span fewer than SCALE pixels
HAZE_ADD_FINER_SCALE, HAZE_ADD_FINER_SHARE = 2, 1.0 / 3.0  # the same in a heavy frame (gxm_haze_finer), when it lets in HAZE_FINER_PIXELS
HAZE_FINER_PIXELS = 1.0e6
SEED_PART_PIXELS = 16384
HAZE_SUBTRACT_FINE_SHARE = 1.0 / 8.0  # the same for layers blended Cd - Cs * As
# hazedepth.h: what the solids' depth can save of a segment (a pixel of the layers nearer than its farthest, less a solid's draw and index) and the
# least it is taken for; the frame's cost with the smoke redrawn, fitted on this model (gxm_haze_frame_ns), and the line from which a frame is
# heavy. A capture is one frame: the hold over live frames (gxm_haze_soft) is not modelled.
HAZE_REDRAW_NS = 1.0
HAZE_SOLID_NS = 2.0e3
HAZE_INDEX_NS = 25.0
HAZE_DEPTH_LEAST_NS = 1.0e6
HAZE_HEAVY_NS = 21.0e6
HAZE_TILE = 32

# ---- Parameters: ns per shaded fragment unless named _ms or _us. `--calibrate` refits them from $P3VITA_CAPTURES and prints the fit; the values
# here are its output (bench f960ea2 menu-520 variants, bench.log; mesh_instruction_ns from town 1351-1500's vertex time), so
# a prediction needs no measurement files. Fragment ms = gpu - vertex of each bench variant, less the empty scene's.
PARAMS = {
    "frame_ms": 1.286,         # fragment phase of a main scene with any draw, over an empty scene's (tile setup and store)
    "uber_blend": 6.827,       # c0f545a's kFragmentSource (texture, discard, fog, FIX: fragment_source's every feature) with blending on
    "blend": 0.6457,           # blending's share (bench no-blend)
    "tex_blend": 2.934,        # tex2D * col, no discard, no uniforms, blending on (bench fp-textured-no-discard-no-uniforms)
    "col_blend": 2.323,        # the vertex colour alone, blending on (bench fp-colour-only)
    "isp": 0.0,                # per rasterised fragment (depth test, hidden-surface removal): fitted -0.13 ns, unphysical, so held at 0
    "vertex0_ms": 0.6214,      # vertex phase of an empty scene
    "draw_us": 2.009,          # vertex phase per sceGxmDraw
    "bin_ms": 0.07045,         # vertex phase per 960x544 of on-screen triangle area (tiling)
    # per vertex a mesh pass shades (a miss of the post-transform cache, VERTEX_CACHE): mesh_shade_ns + mesh_instruction_ns per primary
    # instruction of its program. The intercept is a simple program's measured cost (48 ns a vertex on a Vita) less
    # its instructions; the slope is fitted on town 1351-1500's vertex time at c0f545a's 94-instruction program (203 ns a miss)
    "mesh_shade_ns": 34.0,
    "mesh_instruction_ns": 1.80,
    # what dropping the discard (and its compare) saves a fragment, a variant with no test against its tested one; 0 models "saves nothing"
    "discard_ns": DISCARD_NS_GUESS,
    "fused_ns": 0.0,           # per shaded fragment of a fused pair, over its texture read and instructions (--fused-ns)
}

# The SGX's post-transform vertex cache, modelled as a FIFO of this many vertices per sceGxmDraw (UNVERIFIED: 16
# fits the hardware windows better than 8; the size is not documented).
VERTEX_CACHE = 16
# Primary instructions of the mesh programs (the GXP headers of the programs Vita3K compiled): the generic program at c0f545a, whose
# every mesh pass ran it; at main every pass runs gxm.c mesh_program_source's program for its switches (the second UV set costs nothing). A skinned program sums its bucket's weight slots, 1 to 4, kept as the slots - 1 from
# MV_WEIGHTS_SHIFT (GxmBucketBones.weights).
GENERIC_INSTRUCTIONS = {"c0f545a": 94, "main": 111}
MV_SKINNED, MV_LIT, MV_FOG, MV_UV2, MV_WEIGHTS_SHIFT = 1, 2, 4, 8, 4
MESH_INSTRUCTIONS = {0: 11, MV_LIT: 25, MV_FOG: 16, MV_LIT | MV_FOG: 30}
# per weight slots: unlit, lit, fog, lit and fog
MESH_INSTRUCTIONS.update({MV_SKINNED | (slots - 1) << MV_WEIGHTS_SHIFT | switches: count
                          for slots, counts in {1: (18, 34, 23, 39), 2: (26, 45, 31, 48), 3: (34, 59, 39, 62),
                                                4: (41, 68, 46, 71)}.items()
                          for switches, count in zip((0, MV_LIT, MV_FOG, MV_LIT | MV_FOG), counts)})


# gxm.c MV_DUAL's second UV transform, over the program's without it (UNVERIFIED)
DUAL_VERTEX_INSTRUCTIONS = 4
# gxm.c kDualSource over the base's variant and the second texture read, all in floats: blended over, 6 instructions for 3 and 9 for 6 with
# fog; added, 5 for 3 and 7 for 6 (the GXPs). By (kind, fog).
DUAL_INSTRUCTIONS = {(1, False): 3, (1, True): 3, (2, False): 2, (2, True): 1}
# gxm.c MV_FOG_ADDED over the program with MV_FOG, lit (the GXPs' primary instructions: 35 for 30) and unlit (UNVERIFIED)
MV_FOG_ADDED = 128
# gxm.c MV_ENV, by weight slots (0: rigid), without and with fog (the GXPs' primary instructions)
MV_ENV = 256
ENV_INSTRUCTIONS = {0: (14, 19), 1: (24, 29), 2: (34, 39), 3: (46, 51), 4: (55, 60)}
FOG_ADDED_VERTEX_INSTRUCTIONS = {MV_LIT: 5, 0: 4}
# gxm.c FP_FOG_ADDED, the instructions it saves of the variant with FP_FOG in floats: 2 for 6, and with an alpha test 7 for 10 (the GXPs). The
# second colour costs nothing here: the program without a test interpolates into 6 registers and the one with it into 10, where the fog per
# pixel takes 9 (UNVERIFIED).
FOG_ADDED_SAVES = 4
FOG_ADDED_TESTED_SAVES = 3
FOG_BEND_MOST = 1.0  # fog.h GXM_FOG_BEND_MOST


def program_instructions(d, as_of):
    if as_of == "c0f545a" or d.mesh_switches is None:
        return GENERIC_INSTRUCTIONS[as_of]
    if d.mesh_switches & MV_ENV:
        slots = 1 + (d.mesh_switches >> MV_WEIGHTS_SHIFT & 3) if d.mesh_switches & MV_SKINNED else 0
        # the colour by the vertex's, and for a lit mesh the lights as in the first pass (UNVERIFIED)
        skin = d.mesh_switches & (MV_SKINNED | 3 << MV_WEIGHTS_SHIFT)
        lights = MESH_INSTRUCTIONS[skin | MV_LIT] - MESH_INSTRUCTIONS[skin] if d.mesh_switches & MV_LIT else 0
        return ENV_INSTRUCTIONS[slots][bool(d.mesh_switches & MV_FOG) and not d.mask_alpha] + 1 + lights
    switches = d.mesh_switches & ~(MV_UV2 | (MV_FOG_ADDED if d.dual else 0))
    if d.mask_alpha:  # gxm.c assign_mesh_program: no colour where none is written, nor lighting under a black material
        switches &= ~(MV_LIT | MV_FOG | MV_FOG_ADDED)
    elif d.black and not d.dual:
        switches &= ~MV_LIT
    if switches & MV_FOG_ADDED:
        switches &= ~MV_FOG_ADDED
        return MESH_INSTRUCTIONS[switches] + FOG_ADDED_VERTEX_INSTRUCTIONS[switches & ~MV_FOG]
    return MESH_INSTRUCTIONS[switches] + (DUAL_VERTEX_INSTRUCTIONS if as_of == "main" and d.dual else 0)


# ---- The capture -------------------------------------------------------------------------------------------------------------------------

STATE = struct.Struct("<8B10I5I")  # P4PktState, 68 bytes


def f32(x):
    return struct.unpack("<f", struct.pack("<f", x))[0]


class State:
    __slots__ = ("zTest", "zWrite", "cull", "vertexAlpha", "srcBlend", "dstBlend", "fog", "date", "alpha1", "test1", "frameMask", "texture",
                 "filter", "addressU", "addressV", "fogColor", "materialColour", "alphaFix")

    def __init__(self, data, at):
        v = STATE.unpack_from(data, at)
        (self.zTest, self.zWrite, self.cull, self.vertexAlpha, self.srcBlend, self.dstBlend, self.fog, self.date, self.alpha1, self.test1,
         self.frameMask, self.texture, self.filter, self.addressU, self.addressV, self.fogColor, self.materialColour, self.alphaFix) = v[:18]


class Raster:
    def __init__(self, data, at):
        (self.guest, self.width, self.height, self.depth, self.stride, self.type, self.format, self.flags, self.pixelBytes,
         self.paletteBytes) = struct.unpack_from("<I4i5I", data, at)
        self.pixels = at + 72
        self.palette = self.pixels + self.pixelBytes
        self.target = False   # a colour surface a target pass renders into (gxm.c upload_target)
        self.frame = False    # a frame raster (no pixels, 32-bit): sampled as the frame presented last
        self.has_texture = False
        self.alpha_min = -1   # gxm.c sAlphaMin: 0..255, -1 unknown


def palette_alpha_min(data, r, depth, row_bytes):
    """gxm.c upload_raster + alphatest.h gxm_palette_alpha_min: the GXM palette (csm1-reordered for P8, alpha doubled) over the texels."""
    entries = 256 if depth == 8 else 16
    pal = []
    for i in range(entries):
        src = ((i & ~0x18) | ((i & 8) << 1) | ((i & 16) >> 1)) if depth == 8 else i
        a = data[r.palette + src * 4 + 3]
        pal.append(255 if a >= 128 else a * 2)
    used = set()
    for y in range(r.height):
        row = r.pixels + y * r.stride
        used.update(data[row:row + row_bytes])
    least = 255
    for b in used:
        lo, hi = (b, b) if depth == 8 else (b & 15, b >> 4)
        least = min(least, pal[lo], pal[hi])
    return least


def upload_raster(data, r):
    if (r.type & 7) == 5 and (r.depth == 16 or r.pixelBytes == 0 and r.depth == 32) and 0 < r.width <= WIDTH and 0 < r.height <= HEIGHT:
        r.target = r.has_texture = True
        if r.depth == 16:
            r.alpha_min = 255
        return
    if r.pixelBytes == 0 and r.depth == 32:
        r.frame = True
        return
    if r.depth == 32 and 0 < r.width <= WIDTH and 0 < r.height <= HEIGHT and r.stride >= r.width * 4 and r.pixelBytes >= r.stride * r.height:
        r.target = r.has_texture = True
        return
    if r.depth == 16 and r.pixelBytes >= r.stride * r.height and r.stride >= r.width * 2:
        r.has_texture = True
        r.alpha_min = 255
        for y in range(r.height):
            row = r.pixels + y * r.stride
            for x in range(r.width):
                if data[row + x * 2 + 1] & 0x80 == 0:
                    r.alpha_min = 0
                    return
        return
    depth = 8 if r.format == 0x25 else 4 if r.format == 0x45 else r.depth
    entries = 256 if depth == 8 else 16
    row_bytes = r.width if depth == 8 else r.width // 2
    if depth not in (8, 4) or r.paletteBytes < entries * 4 or r.stride < row_bytes or r.pixelBytes < r.stride * r.height:
        return
    r.has_texture = True
    if r.width % 16 == 0:
        r.alpha_min = palette_alpha_min(data, r, depth, row_bytes)


class Geometry:
    def __init__(self, data, at):
        h = struct.unpack_from("<15I", data, at)
        (self.vertexCount, self.triangleCount, self.materialCount, self.flags, self.sector, positionBytes, normalBytes, uvBytes, uv2Bytes,
         self.prelitBytes, self.triangleBytes, self.boneCount, skinToBoneBytes, boneIndexBytes, boneWeightBytes) = h
        a = at + 92
        self.positions = a
        a += positionBytes + normalBytes + uvBytes + uv2Bytes
        self.prelit = a
        a += self.prelitBytes
        self.triangles = a
        a += self.triangleBytes
        self.skinToBone = a
        a += skinToBoneBytes
        self.boneIndices = a
        a += boneIndexBytes
        self.boneWeights = a
        self.data = data
        self.lit = (self.flags & 0x30) == 0x30 and normalBytes != 0  # gxm.c geometry_lit
        self.buckets = None
        self.bucket_alphas = {}
        self.bone_bounds = {}  # bone_bounds per bucket, None for every vertex
        self.bone_halves = {}      # material -> per bone the half sides of its box, None for a bone that holds no vertex (cover.h GxmBoneSphere.half)
        self.fog_bends = {}
        self.pairs = {}  # split_pair's classes and facts
        self.uvs = self.positions + positionBytes + normalBytes if uvBytes else None
        self.normals = self.positions + positionBytes if normalBytes else None

    def bucket(self, material):
        """gxm.c mesh_buckets: the triangles with matIndex == material in triangle order (out-of-range matIndex in the last bucket)."""
        if self.buckets is None:
            n = self.materialCount + 1
            self.buckets = [[] for _ in range(n)]
            d, vc = self.data, self.vertexCount
            for t in range(self.triangleCount):
                v0, v1, v2, mat = struct.unpack_from("<3Hh", d, self.triangles + t * 8)
                if v0 >= vc or v1 >= vc or v2 >= vc:
                    continue
                b = mat if 0 <= mat < self.materialCount else self.materialCount
                self.buckets[b].append((v0, v1, v2))
        return self.buckets[material] if material < len(self.buckets) else []

    def alphas(self, material):
        """indices.h gxm_bucket_alpha: (the least vertex alpha, the most, the bucket's solid triangles, the others, the others' most). A solid
        triangle has 254 or 255 at its three vertices, taken as alpha 1 at every fragment."""
        if material not in self.bucket_alphas:
            tris = self.bucket(material)
            alpha = [[self.data[self.prelit + v * 4 + 3] if self.prelitBytes else 255 for v in t] for t in tris]
            solid = [t for t, a in zip(tris, alpha) if min(a) >= 254]
            others = [t for t, a in zip(tris, alpha) if min(a) < 254]
            most = max((max(a) for a in alpha if min(a) < 254), default=0)
            self.bucket_alphas[material] = (min((min(a) for a in alpha if min(a) < 254), default=255), 255 if solid else most, solid, others, most)
        return self.bucket_alphas[material]

    def bucket_box(self, material):
        """gxm.c mesh_index_block: the geometry-space box (lo, hi) of the bucket's vertices."""
        pos = struct.unpack_from("<%df" % (self.vertexCount * 3), self.data, self.positions)
        used = {v for t in self.bucket(material) for v in t}
        return ([min(pos[v * 3 + c] for v in used) for c in range(3)], [max(pos[v * 3 + c] for v in used) for c in range(3)])


def fog_bend(g, material):
    """fog.h gxm_fog_bend: over the bucket's triangles the largest extent per axis, that times the prelit colour's range and times each
    normal coordinate's range, and the least prelit colour."""
    if material in g.fog_bends:
        return g.fog_bends[material]
    tris = g.bucket(material)
    used = {v for t in tris for v in t}
    pos = {v: struct.unpack_from("<3f", g.data, g.positions + 12 * v) for v in used}
    tint = {v: [c / 255.0 for c in g.data[g.prelit + 4 * v:g.prelit + 4 * v + 3]] for v in used} if g.prelitBytes else None
    normals = {v: struct.unpack_from("<3f", g.data, g.normals + 12 * v) for v in used} if g.lit else {}
    extent, colour, normal = [0.0] * 3, [0.0] * 3, [[0.0] * 3 for _ in range(3)]
    for a, b, c in tris:
        def ranges(of):
            return [max(x) - min(x) for x in zip(of[a], of[b], of[c])]
        e = ranges(pos)
        tinted = max(ranges(tint)) if tint else 0.0
        turned = ranges(normals) if normals else (0.0, 0.0, 0.0)
        for k in range(3):
            extent[k] = max(extent[k], e[k])
            colour[k] = max(colour[k], tinted * e[k])
            for i in range(3):
                normal[i][k] = max(normal[i][k], turned[i] * e[k])
    least = [min(x) for x in zip(*tint.values())] if tint else [0.0] * 3
    g.fog_bends[material] = extent, colour, normal, least
    return g.fog_bends[material]


def rigid_light(world, at):
    """p4gl_rigidlight.h: a light's direction for a rigid mesh's normal, turned by the world matrix and not normalised."""
    r, u, a = world[0:3], world[4:7], world[8:11]
    column = [[p[(i + 1) % 3] * q[(i + 2) % 3] - p[(i + 2) % 3] * q[(i + 1) % 3] for i in range(3)] for p, q in ((u, a), (a, r), (r, u))]
    scale = abs(sum(x * y for x, y in zip(r, column[0]))) * math.sqrt(sum(c[2] * c[2] for c in column))
    if struct.unpack("<I", struct.pack("<f", world[3]))[0] & 3 == 3 or not scale > 0.0:
        return at
    along = [sum(x * y for x, y in zip(at, c)) / scale for c in column]
    return [sum(along[k] * column[k][i] for k in range(3)) for i in range(3)]


def fog_bend_levels(bend, rows, clip, start, end, light, material):
    """fog.h gxm_fog_bend_levels. light: (ambient, [(direction, colour)]) times the material's, or None."""
    if not end - start > 1e-3:
        return math.inf
    extent, colour, normal, least = bend
    through = [abs(sum(clip[3][r] * rows[r][a] for r in range(3))) / (end - start) for a in range(3)]
    reach, prelit = sum(t * e for t, e in zip(through, extent)), sum(t * c for t, c in zip(through, colour))
    changes = [prelit] * 3
    if light is not None:
        for at, shine in light[1]:
            facing = 0.0
            for i in range(3):
                turn = sum(t * n for t, n in zip(through, normal[i]))
                if turn > 0.0:
                    facing += turn * abs(sum(at[r] * rows[r][i] for r in range(3)))
            changes = [c + s * facing if s > 0.0 else c for c, s in zip(changes, shine)]
        changes = [min(c, reach * max(1.0 - (l + a), 0.0)) for c, l, a in zip(changes, least, light[0])]
    return max(m * c for m, c in zip(material, changes)) * (255.0 / 4.0) * 1.01


def camera_matrix(cam, canvas):
    """camera.h gxm_camera_matrix: world to clip rows, half a pixel of the canvas right and down (gxm_gs_centre)."""
    x, y, z, w = unshifted_camera_matrix(cam)
    return [[x[c] + w[c] / canvas[0] for c in range(4)], [y[c] - w[c] / canvas[1] for c in range(4)], z, w]


def unshifted_camera_matrix(cam):
    l, (vw0, vw1), n, f = cam["ltm"], cam["viewWindow"], cam["near"], cam["far"]
    a, b = -1.0 / vw0, 1.0 / vw1
    view = [[l[j * 4 + i] for i in range(3)] + [-(l[12] * l[j * 4] + l[13] * l[j * 4 + 1] + l[14] * l[j * 4 + 2])] for j in range(3)]
    if cam["projection"] == 2:
        scale, shift = 2.0 / (f - n), -(f + n) / (f - n)
        return [[a * view[0][c] for c in range(4)], [b * view[1][c] for c in range(4)],
                [scale * view[2][c] + (shift if c == 3 else 0.0) for c in range(4)], [0.0, 0.0, 0.0, 1.0]]
    big_a, big_b = (f + n) / (f - n), -2.0 * f * n / (f - n)
    kx, ky = cam["viewOffset"][0] / vw0, cam["viewOffset"][1] / vw1
    past = [view[2][c] - (1.0 if c == 3 else 0.0) for c in range(4)]
    return [[a * view[0][c] + kx * past[c] for c in range(4)], [b * view[1][c] + ky * past[c] for c in range(4)],
            [big_a * view[2][c] + (big_b if c == 3 else 0.0) for c in range(4)], [view[2][c] for c in range(4)]]


def bone_rows(a, b):
    """gxm.c bone_rows: v * a * b as three rows of a column-vector matrix."""
    return [[(b[12 + r] if i == 3 else 0.0) + sum(a[i * 4 + k] * b[k * 4 + r] for k in range(3)) for i in range(4)] for r in range(3)]


IDENTITY = (1.0, 0, 0, 0, 0, 1.0, 0, 0, 0, 0, 1.0, 0, 0, 0, 0, 1.0)

# Draw kinds and program classes
MESH, IM2D, IM3D, CLEAR, SEED = "mesh", "im2d", "im3d", "clear", "seed"


class Draw:
    """One gxm.c Draw (a record's draw or an RpMatFX pass), with what the cost model needs."""

    def __init__(self, kind, target):
        self.kind, self.target = kind, target
        self.blend = 0
        self.depthTest = self.depthWrite = 0
        self.mask_all = True
        self.mask_none = False
        self.mask_alpha = False  # gxm.c SCE_GXM_COLOR_MASK_A: GS FBMSK 0x00ffffff, alpha written alone
        self.date = False
        self.textured = False
        self.fog = False
        self.fog_added = False  # gxm.c fog_added
        self.offset_added = False  # IM2D: the same program adds the vertices' offset (gxm_last_frame_offset)
        self.fix = 1.0
        self.test1 = 0
        self.alpha_min = -1.0
        self.alpha_max = 1.0  # the largest vertex alpha a fragment of a mesh can have, 1 for any other draw
        self.cull = 0         # 0 none, 2 cull GL back faces, 3 cull GL front faces
        self.triangles = []   # screen triangles: (x0, y0, z0, x1, y1, z1, x2, y2, z2), GL winding sign kept by vertex order
        self.indices = 0      # indices the GPU walks per pass
        self.vertices = 0     # distinct vertices the GPU shades per pass (mesh: the bucket's; Im: the vertex count)
        self.parts = None     # mesh of a bucket with solid triangles and others: split_solid's two draws
        self.mixed = None     # the same bucket's (solid triangles, others)
        self.tris = None      # mesh: the bucket's triangles (vertex index triples) in RW's order
        self.walk = None      # mesh: the same in the order the GPU walks them (walk_buckets)
        self.mesh_switches = None  # mesh: gxm.c assign_mesh_program's switches (MV_*); None: the generic program
        self.dual = 0         # gxm.c Draw.dual: the blend (1 over, 2 add) of the dual pass main draws with it (dual_joins), 0: none
        self.rgb_alone = False  # a mesh whose every fragment fails its test with RGB_ONLY: no alpha, no depth
        self.changes_nothing = False  # a shadow left out by its alpha test (date_changes_nothing)
        self.extra_alpha = -1.0  # an environment pass: its texture's smallest alpha
        self.extra = None     # "dual" or "env" for an RpMatFX pass
        self.skinned = False
        self.label = ""
        self.reach = full_box  # gxm.c reach_box, by the target's size
        self.box = None       # DATE, and an Im draw blended by Ad: gxm.c Draw.box, the pixels (x0, y0, x1, y1) holding every fragment
        #                       it can draw
        self.texture_opaque = False
        self.black = False      # mesh: the material is black
        self.one_black = False  # mesh: the material is black and every vertex alpha is 255
        self.screen_uv = self.corners = self.support = None  # Im2D: gxm.c clip_to_support's inputs
        self.cut = None       # gxm.c Draw.clip: "stamp" or "layer" of a pair cut to the stamp's alpha support
        self.cut_polygon = None  # the stamp's support polygon on its target
        self.after_stamp = False  # gxm.c Draw.afterStamp: blended by Ad over the pixels of the stamp drawn just before
        self.alpha_rewritten = False  # gxm.c Draw.alphaRewritten: a stamp's layer whose alpha no later draw reads before a rewrite
        self.im_order = None  # Im2D: (primitive, indices, clip-space positions), as gxm.c fuse_pairs compares a stamp and its layer
        self.fused = False    # gxm.c Draw.fused: a stamp, or its layer, of a pair drawn as one draw (fuse_pairs)
        self.alpha_read = None  # gxm.c Draw.alphaAlone and alphaRead: the tile boxes (x0, y0, x1, y1) a draw writing alpha alone is drawn over
        self.recorded_blend = 0  # the blend as recorded; at main gxm.c new_draw turns it off where it cannot change a pixel (main_blend)
        self.culled = False   # gxm.c add_mesh, add_im: a bucket or an Im draw wholly beyond one side of the view, left out at main
        self.im_vertices = None  # Im: what else makes two draws' fragments the same (fold_again): colour, sampler, the vertices' bytes
        self.im_list = None   # Im triangle list: (indices, clip-space positions, target size, per-vertex colours) for drop_unseen
        self.folded = False   # gxm.c fold_flashes: a flash, or the layer of the fused pair that adds it
        self.strip_colours = None  # Im strip or fan: the colour at each of its indices, for drop_unseen
        self.seen = None      # gxm.c Draw.seen: the screen triangles left once those writing only an unread alpha are out (drop_unseen)
        self.cut_joined = None  # per run of cut_cells, its cells for a batch (add_batched)
        self.cut_cells = None  # Im3D: gxm.c cut_to_cells, per run of triangles (its screen triangles, its cells as drawn, the same disjoint)
        self.cut_runs = None  # cut_cells' runs as triangle ranges (first, end) of the draw
        self.seen_kept = None  # the triangles drop_unseen keeps, by number
        self.cells = None     # gxm.c Draw.cells: cut_cells when no triangle is left out (alpha_reads)
        self.joined = None    # cells as a batch draws them, bands and seams (support.h gxm_strip_open), per run
        self.map = None       # gxm.c Draw.map: the triangles (clip positions, UVs) of an Im3D draw showing a camera texture whose edge has alpha 0
        self.map_box = None   # gxm.c Draw.mapBox, once no later draw reads its alpha
        self.alpha_unread = False  # gxm.c Draw.alphaUnread: no later draw reads the alpha it writes before a rewrite
        self.pair_source = None  # mesh: what split_pair reads: (geometry, bones, clip, raster, wrapped, material alpha, UVs as recorded)
        self.solid_source = None  # mesh: what its bounds are placed by (haze_solid_in): (geometry, bones, clip, bucket)
        self.ray_source = self.ray_cut = None  # mesh: what cut_rays reads; its (screen triangles, index triples) when cut
        self.quad_cut = None  # mesh: its (screen triangles, index triples) when cut_quad cut it
        self.restore = False  # gxm.c Draw.restoreAlpha: cut, and a later draw reads its alpha
        self.cut_pixels = 0.0  # gxm.c Draw.cutPixels: a cut draw's pixels inside its cells, as its triangles' area times the cells' share
        self.texel_spans = None  # textured Im2D draw or Im3D triangle list: texel_spans, per triangle (the fewest pixels a texel spans, its area)
        self.haze_under = None  # gxm.c draw_haze: a haze group's draw, the composite's depth (Pass.under)


def gs_alpha(a):
    """alphatest.h gxm_gs_alpha in float32: the GS's whole fragment alpha of the doubled float product a."""
    return math.floor(f32(f32(a * 128.0) + 1.0 / 256.0))


def alpha_test_main(test1, depth_write, alpha_min, alpha_max=1.0):
    """alphatest.h gxm_alpha_test, in float32: (mode, onePass, noDepthWrite). mode 0 off, 1 two-pass, 2 discard; onePass 4: depth alone."""
    margin = f32(2.0 / 255.0 / 16.0)
    if test1 & 1 == 0:
        return 0, 0, 0
    atst, afail, ref = (test1 >> 1) & 7, (test1 >> 12) & 3, (test1 >> 4) & 0xFF
    if afail == 2 and not depth_write:
        afail = 0
    if atst == 0 and afail == 1:
        return 0, 0, 1
    if atst == 0 and afail == 2:
        return 0, 4, 0
    if atst == 7 and ref == 0:
        atst = 6
    if atst not in (5, 6):
        return 0, 0, 0
    least = ref + 1 if atst == 6 else ref
    level = 1.0 if least >= 128 else f32((least * 2) / 255.0)
    mode = 2 if afail == 0 else 1
    one = 0
    if alpha_min >= 0.0 and least <= 128 and alpha_min >= f32(level - f32(margin / 2.0)):
        one = 1
    elif mode == 1 and not depth_write and afail == 1:
        one = 2
    elif afail != 0 and alpha_max <= f32((2.0 if least > 128 else f32(level - margin)) - f32(margin / 2.0)):
        return (0, 4, 0) if afail == 2 else (0, 3, 1)
    elif afail == 2:
        return 0, 0, 0
    return (0 if one else mode), one, 0


def date_changes_nothing(d):
    """gxm.c shadow_changes_nothing: every fragment of the shadow fails, and leaves the frame as it was: KEEP, or RGB_ONLY blended by an alpha of 0."""
    mode, one, _ = alpha_test_main(d.test1, 0, d.alpha_min, d.alpha_max)
    if one == 3:
        return d.test1 >> 12 & 3 == 3 and d.recorded_blend == 1 and d.alpha_max == 0.0
    least = (d.test1 >> 4 & 0xFF) + (d.test1 >> 1 & 7 != 5)
    level = 2.0 if least > 128 else 1.0 if least == 128 else least * 2 / 255.0
    return mode == 2 and d.alpha_max <= level - 1.5 * (2.0 / 255.0 / 16.0)


def alpha_test_c0f(test1, date):
    """c0f545a new_draw: (mode, noDepthWrite). mode 1 two-pass for GEQUAL/GREATER with FB_ONLY or RGB_ONLY, 2 discard for KEEP."""
    if test1 & 1 == 0 or date:
        return 0, 0
    atst, afail = (test1 >> 1) & 7, (test1 >> 12) & 3
    if atst == 0 and afail == 1:
        return 0, 1
    if atst in (5, 6) and afail in (1, 3):
        return 1, 0
    if atst in (5, 6) and afail == 0:
        return 2, 0
    return 0, 0


BLEND = {0x00: 0, 0x44: 1, 0x48: 2, 0x68: 3, 0x42: 4, 0x62: 9, 0x52: 5, 0x54: 6, 0x58: 7, 0x6A: 8, 0x06: 11, 0x16: 12}


def cell_edge(x, cells, pixels):
    """gxm.c cell_edge: the pixel edge of the GS pixels from x on, on a target `pixels` wide for a canvas `cells` wide."""
    edge = -(-(2 * math.ceil(min(max(x, -4096.0), 4096.0)) * pixels - cells) // (2 * cells))
    return edge - 1 if edge <= 0 else edge + 1 if edge >= pixels else edge


class Capture:
    def __init__(self, path):
        self.path = Path(path)
        data = self.data = self.path.read_bytes()
        tag, size = struct.unpack_from("<II", data, 0)
        magic, version, self.flip, self.canvasW, self.canvasH = struct.unpack_from("<5I", data, 8)
        if tag != 1 or magic != 0x50334650 or version not in (5, 6):
            raise SystemExit(f"{path}: not a version 5 or 6 capture (tag {tag}, magic {magic:#x}, version {version})")
        self.draws = []
        self.targets = {0: (WIDTH, HEIGHT)}   # pass -> surface size
        self.map_rows = {}                    # Raster -> its row in gxm.c's maps' surface (sMaps)
        self.pass_raster = {}                 # pass -> its Raster; Raster.edge_clear is gxm.c sTargetEdgeClear
        self.texture_row = {}                 # raster index of a map a draw samples -> its row
        self.pass_row = {}                    # pass -> its target's row, -1 for a target elsewhere
        self.lights = False                   # a lights record came: gxm.c add_mesh lights a lit geometry from then on
        self._read()

    def _read(self):
        data = self.data
        slots = {}       # slot -> asset index
        assets = {}      # slot -> Raster | Geometry
        next_asset = 0
        cam = None
        clip = None
        material = None
        npass = 1
        cur = 0
        in_pass, held, begun = False, None, 0  # camera.h GxmClears: a clear between passes is the next pass's
        palette_cache = {}

        def slot_of(index):
            s = index % MAX_ASSETS
            return s if slots.get(s) == index else -1

        at = 0
        while at + 8 <= len(data):
            tag, size = struct.unpack_from("<II", data, at)
            body = at + 8
            at = body + size
            if tag == 13:
                s = next_asset % MAX_ASSETS
                slots[s], next_asset = next_asset, next_asset + 1
                r = Raster(data, body)
                upload_raster(data, r)
                self.map_rows.pop(assets.get(s), None)
                assets[s] = r
                free = [row for row in range(MAP_ROWS) if row not in self.map_rows.values()]
                if r.target and (r.width, r.height) == (128, 128) and free:
                    self.map_rows[r] = free[0]
            elif tag == 14:
                s = next_asset % MAX_ASSETS
                slots[s], next_asset = next_asset, next_asset + 1
                assets[s] = Geometry(data, body)
            elif tag == 17:
                s = slot_of(struct.unpack_from("<I", data, body)[0])
                if s >= 0:
                    slots.pop(s, None)
                    self.map_rows.pop(assets.pop(s, None), None)
            elif tag == 6:
                v = struct.unpack_from("<2I16f2f2f3f", data, body)
                cam = {"projection": v[1], "ltm": v[2:18], "viewWindow": v[18:20], "viewOffset": v[20:22], "near": v[22], "far": v[23], "fogPlane": v[24]}
                clip = camera_matrix(cam, self.targets[cur] if cur > 0 else (self.canvasW, self.canvasH))
            elif tag == 3:
                raster = struct.unpack_from("<I", data, body)[0]
                flags, held, in_pass, begun = held, None, True, begun + 1
                if raster == NONE:
                    cur = 0
                    if flags is not None:
                        self.draws.append(self._clear(cur, *flags))
                    continue
                s = slot_of(raster)
                r = assets.get(s) if s >= 0 else None
                if r is None or not isinstance(r, Raster) or not r.target or npass == 64:
                    cur = -1  # no surface: gxm.c drops the target's draws
                    continue
                cur = npass
                npass += 1
                self.targets[cur] = (r.width, r.height)
                self.pass_raster[cur] = r
                self.pass_row[cur] = self.map_rows.get(r, -1)
                if flags is None and begun == 1:
                    flags = (3, 0)  # gxm.c read_capture: the clear the capture lacks
                if flags is not None:
                    self.draws.append(self._clear(cur, *flags))
            elif tag == 4:
                cur, in_pass = 0, False
            elif tag == 16:
                material = body
            elif tag == 7:
                v = struct.unpack_from("<3fI12f", data, body)
                self.lights = v[:3], [(v[4 + 3 * l:7 + 3 * l], v[10 + 3 * l:13 + 3 * l]) for l in range(min(2, v[3]))]
            elif tag == 2:
                self.draws.append(self._clear(cur, 3))
            elif tag == 5:
                flags = struct.unpack_from("<2I", data, body)
                if in_pass:
                    self.draws.append(self._clear(cur, *flags))
                else:
                    held = flags
            elif tag in (9, 10):
                self._add_im(tag, body, cam, cur, slot_of, assets)
            elif tag == 8:
                self._add_mesh(body, cam, clip, cur, slot_of, assets, material, palette_cache)
                material = None
        self.draws = self.recorded = [d for d in self.draws if d.target >= 0]
        for d in [p for d in self.recorded for p in [d] + (d.parts or [])]:
            d.recorded_depth_write = d.depthWrite  # depth_reads drops the dead ones at main

    # -- draws, as gxm.c new_draw / add_im / add_mesh / add_clear build them

    def _clear(self, target, flags, colour=0):
        if target in self.pass_raster and flags & 1:
            self.pass_raster[target].edge_clear = colour >> 24 == 0
        d = Draw(CLEAR, target)
        d.depthWrite = 1 if flags & 2 else 0
        d.mask_all = bool(flags & 1)
        d.mask_none = not flags & 1
        d.colour = colour
        d.triangles = quad_triangles(self.targets.get(target, (WIDTH, HEIGHT)), 1.0)
        d.indices, d.vertices = 4, 4
        d.label = "clear"
        return d

    def _state(self, d, s, slot_of, assets, vertex_alpha_min):
        d.depthTest, d.depthWrite, d.date = s.zTest, s.zWrite, s.date != 0
        d.mask_all = s.frameMask == 0
        d.mask_alpha = s.frameMask == 0x00FFFFFF
        a = s.alpha1 & 0xFF
        if a == 0x64:
            d.blend = 8 if s.alphaFix == 0 else 0 if s.alphaFix == 0x80 else 1
        elif a == 0x24 and s.alphaFix == 0:
            d.blend = 0
        else:
            d.blend = BLEND.get(a, 1)
        if d.blend == 8:
            # gxm.c new_draw: Cd on RGB writes alpha alone
            d.mask_all, d.mask_alpha = False, True
        d.recorded_blend = d.blend
        if a in (0x68, 0x62):
            d.fix = (s.alphaFix & 0xFF) / 128.0
        d.fog = bool(s.fog)
        tex_min, d.textured, d.texture = self._sampled(s.texture, slot_of, assets)
        d.texture_opaque = tex_min == 1.0
        d.test1 = s.test1
        d.alpha_min = -1.0 if tex_min < 0.0 or vertex_alpha_min < 0.0 else f32(tex_min * vertex_alpha_min)
        d.cull = s.cull if s.cull in (2, 3) else 0

    def _sampled(self, texture, slot_of, assets):
        """gxm.c sampled: (alphaMin, a real texture is bound, raster index)."""
        s = slot_of(texture) if texture != NONE else -1
        r = assets.get(s) if s >= 0 else None
        if isinstance(r, Raster) and r.frame:
            return 1.0, True, texture # FRAME_FORMAT: colour alone
        if r is None or not isinstance(r, Raster) or not r.has_texture:
            return 1.0, False, NONE
        if r in self.map_rows:
            self.texture_row[texture] = self.map_rows[r]
        return (r.alpha_min / 255.0 if r.alpha_min >= 0 else -1.0), True, texture

    def _add_im(self, tag, at, cam, target, slot_of, assets):
        data = self.data
        s = State(data, at)
        prim, vc, vsize, ic, isize = struct.unpack_from("<5I", data, at + 68)
        if prim not in (1, 4, 5, 6) or vc == 0 or vc > 65536 or (ic > 0 and isize not in (2, 4)):
            return
        verts = at + 88
        tsize = self.targets.get(target, (WIDTH, HEIGHT))
        canvas = (self.canvasW, self.canvasH) if target == 0 else tsize
        mat = [((s.materialColour >> (8 * k)) & 0xFF) / 255.0 for k in range(4)]
        pos, alphas, alpha_min = [], [], 1.0
        for i in range(vc):
            f = struct.unpack_from("<12f", data, verts + i * vsize)
            if tag == 9:
                gx, gy = math.floor(f[0] * 16.0) / 16.0, math.floor(f[1] * 16.0) / 16.0
                depth = (1.0 - min(max(f[2], 0.0), 65535.0) / 65535.0) * 0.999
                if prim != 1 and canvas != tsize:
                    pos.append((cell_edge(gx, canvas[0], tsize[0]) / tsize[0] * 2.0 - 1.0, 1.0 - cell_edge(gy, canvas[1], tsize[1]) / tsize[1] * 2.0,
                                depth * 2.0 - 1.0, 1.0))
                else:
                    pos.append(((gx + 0.5) / canvas[0] * 2.0 - 1.0, 1.0 - (gy + 0.5) / canvas[1] * 2.0, depth * 2.0 - 1.0, 1.0))
                va = f32(f[11] / 255.0)
            else:
                pos.append(f[0:4])
                va = f[7]
            va = f32(va * mat[3])
            alphas.append(va)
            if alpha_min >= 0.0:
                alpha_min = min(alpha_min, va) if va >= 0.0 else -1.0
        d = Draw(IM2D if tag == 9 else IM3D, target)
        self._state(d, s, slot_of, assets, alpha_min)
        if tag == 9:
            d.cull = 0
            slot = slot_of(s.texture) if s.texture != NONE else -1
            d.offset_added = slot >= 0 and getattr(assets.get(slot), "frame", False) and d.recorded_blend in (1, 2) and not d.fog and \
                any(0 < int(a * 128.0 + 1.0 / 256.0) <= 62 for a in alphas)  # gxm_last_frame_offset is not 0
        idx_at = verts + vc * vsize
        if ic > 0:
            fmt = "<%dH" % ic if isize == 2 else "<%dI" % ic
            idx = [i if i < vc else 0 for i in struct.unpack_from(fmt, data, idx_at)]
        else:
            idx = list(range(vc))
        if s.zWrite and len(idx) <= IM_ALPHA_MAX_INDICES:
            d.alpha_max = max((alphas[i] for i in idx), default=0.0)
        d.indices, d.vertices = len(idx), vc
        d.triangles = triangles_from(prim, idx, pos, tsize, d.cull)
        d.im_order = (prim, tuple(idx), tuple(tuple(p) for p in pos))
        d.im_vertices = (s.materialColour, s.filter, s.addressU, s.addressV, data[verts:idx_at])
        d.wash = False # every vertex adds HAZE_WASH or more to every channel (washed_before)
        if tag == 9:
            light = [struct.unpack_from("<4f", data, verts + i * vsize + 32) for i in range(vc)]
            d.wash = all(min(1.0, c / 255.0 * m) * min(1.0, v[3] / 255.0 * mat[3]) >= HAZE_WASH for v in light for c, m in zip(v, mat[:3]))
        d.culled = prim != 1 and clip_outside(pos)
        cols = []
        for i in range(vc):
            f = struct.unpack_from("<12f", data, verts + i * vsize)
            c = (f[8] / 255.0, f[9] / 255.0, f[10] / 255.0, f[11] / 255.0) if tag == 9 else f[4:8]
            cols.append([c[k] * mat[k] for k in range(4)])
        if prim == 4:
            d.im_list = (idx, pos, tsize, cols)
        elif prim in (5, 6):
            d.strip_colours = [cols[i] for i in idx]
        if tag == 9 and prim != 1:
            # gxm.c clip_to_support's inputs: each vertex's target pixel and texture coordinates as the GPU gets them (keep_attribute_field:
            # a vertex cell_edge moved takes the coordinates of its first triangle with an area where it now lies), the triangles' corners,
            # the raster's alpha support
            fs = [struct.unpack_from("<6f", data, verts + i * vsize) for i in range(vc)]
            centre = [(math.floor(f[0] * 16.0) / 16.0 + 0.5, math.floor(f[1] * 16.0) / 16.0 + 0.5) for f in fs]
            screen = [((p[0] + 1.0) * 0.5 * tsize[0], (1.0 - p[1]) * 0.5 * tsize[1]) for p in pos]
            uv = [(f[4], f[5]) for f in fs]
            d.corners = triangle_corners(prim, idx)
            if canvas != tsize:
                kept, done = list(uv), set()
                for t in d.corners:
                    (ax, ay), (bx, by), (cx, cy) = (centre[k] for k in t)
                    det = (bx - ax) * (cy - ay) - (by - ay) * (cx - ax)
                    if all(k in done for k in t) or abs(det) < 1.0 / 256.0:
                        continue
                    for k in t:
                        if k in done:
                            continue
                        x, y = screen[k][0] * canvas[0] / tsize[0], screen[k][1] * canvas[1] / tsize[1]
                        s_ = ((x - ax) * (cy - ay) - (y - ay) * (cx - ax)) / det
                        t_ = ((bx - ax) * (y - ay) - (by - ay) * (x - ax)) / det
                        kept[k] = tuple(uv[t[0]][a] + s_ * (uv[t[1]][a] - uv[t[0]][a]) + t_ * (uv[t[2]][a] - uv[t[0]][a]) for a in (0, 1))
                        done.add(k)
                uv = kept
            d.screen_uv = [screen[k] + uv[k] for k in range(vc)]
            sl = slot_of(s.texture) if s.texture != NONE else -1
            r = assets.get(sl) if sl >= 0 else None
            d.support = alpha_support(data, r) if d.textured and isinstance(r, Raster) else None
            if d.textured and isinstance(r, Raster):
                d.texel_spans = texel_spans(d.corners, pos, uv, r.width, r.height, tsize)
            # gxm.c add_im: an Im2D draw cut at level 0, its float alpha 0 outside its cells
            raster = r if d.textured and isinstance(r, Raster) else None
            d.cut_cells = cut_to_cells(d, prim, idx, pos, uv, [0.0] * vc, raster, data, tsize, any_alpha=True)
        if tag == 10:
            sl = slot_of(s.texture) if s.texture != NONE else -1
            r = assets.get(sl) if sl >= 0 else None
            uv = [struct.unpack_from("<2f", data, verts + i * vsize + 32) for i in range(vc)]
            alpha = [f32(f32(struct.unpack_from("<f", data, verts + i * vsize + 28)[0]) * f32(mat[3])) for i in range(vc)]
            raster = r if d.textured and isinstance(r, Raster) else None
            if raster is not None and prim == 4 and all(pos[i][3] > 0.0 for i in idx):
                d.texel_spans = texel_spans(triangle_corners(prim, idx), pos, uv, raster.width, raster.height, tsize)
            d.cut_cells = cut_to_cells(d, prim, idx, pos, uv, alpha, raster, data, tsize)
            if prim == 4 and raster is not None and getattr(raster, "edge_clear", False) and d.blend == 1 and not d.depthWrite and not d.date \
                    and s.addressU == 3 and s.addressV == 3:
                d.map = [[list(pos[i]) + list(uv[i]) for i in t] for t in zip(idx[0::3], idx[1::3], idx[2::3])]
        if target in self.pass_raster and not (d.date and s.test1 & 0x8000) and any(c[3] != 0.0 for c in cols):
            self.pass_raster[target].edge_clear = False
        if d.date or d.blend in (5, 6, 7, 12):
            d.box = clip_box(*[(min(p[a] for p in pos), max(p[a] for p in pos)) for a in (0, 1, 3)], tsize)
        d.reach = lambda size, pos=pos: clip_box(*[(min(p[a] for p in pos), max(p[a] for p in pos)) for a in (0, 1, 3)], size)
        d.label = f"{d.kind} tex {d.texture if d.textured else '-'} alpha {s.alpha1 & 0xff:02x} test {s.test1:05x}"
        self.draws.append(d)

    def _split_solid(self, d, material_alpha, others_most, projected):
        """gxm.c split_solid: the draw as its solid triangles, then its others, when their bucket has both; None when main draws it whole."""
        if material_alpha != 1.0 or not d.texture_opaque or d.date or d.blend != 1 or not (d.depthTest and d.depthWrite) or \
           alpha_test_main(d.test1, d.depthWrite, d.alpha_min, d.alpha_max)[0] != 1:
            return None
        parts = []
        for tris, least, most, what in zip(d.mixed, (1.0, d.alpha_min), (1.0, f32(others_most / 255.0)), ("solid", "others")):
            idx = [i for t in tris for i in t]
            p = with_triangles(d, triangles_from(4, idx, projected, self.targets.get(d.target, (WIDTH, HEIGHT)), d.cull), d.label + " " + what)
            p.tris, p.mixed, p.alpha_min, p.alpha_max = tris, None, least, most
            p.indices, p.vertices = len(idx), len(set(idx))
            parts.append(p)
        return parts

    def _add_mesh(self, at, cam, clip, target, slot_of, assets, material, palette_cache):
        data = self.data
        s = State(data, at)
        geometry, _, material_index, index_count, _, bone_count = struct.unpack_from("<6I", data, at + 68)
        world = struct.unpack_from("<16f", data, at + 92)
        nodes_at = at + 156
        sl = slot_of(geometry)
        g = assets.get(sl) if sl >= 0 else None
        if not isinstance(g, Geometry) or g.triangleBytes == 0 or g.boneCount > MAX_BONES:
            return
        tris = g.bucket(material_index)
        if not tris:
            return
        if clip is None:
            return
        material_alpha = (s.materialColour >> 24) / 255.0
        least, most, solid, others, others_most = g.alphas(material_index)
        vmin = f32(f32(least / 255.0) * f32(material_alpha))
        d = Draw(MESH, target)
        self._state(d, s, slot_of, assets, vmin)
        d.alpha_max = f32(f32(most / 255.0) * f32(material_alpha))
        if d.mask_all and s.test1 >> 12 & 3 == 3 and alpha_test_main(s.test1, not d.date and d.depthWrite, d.alpha_min, d.alpha_max)[1] == 3:
            d.mask_all = False  # gxm.c alpha_test: every fragment fails with RGB_ONLY
            d.rgb_alone = True
        if not d.date and alpha_test_main(s.test1, d.depthWrite, d.alpha_min, d.alpha_max)[1] == 4:
            d.mask_all, d.mask_alpha, d.mask_none = False, False, True
        d.fog_span = cam["fogPlane"], cam["far"]
        d.black = s.materialColour & 0xffffff == 0
        d.one_black = least == 255 and s.materialColour & 0xffffff == 0
        d.skinned = g.boneCount > 0 and bone_count > 0
        skin = 0 if g.boneCount == 0 else MV_SKINNED | (bone_bounds(g, material_index)[3] - 1) << MV_WEIGHTS_SHIFT
        d.mesh_switches = (skin | (MV_LIT if g.lit and self.lights else 0) | (MV_FOG if s.fog else 0))
        key =(geometry, data[at + 92:at + 156], data[nodes_at:nodes_at + 64 * bone_count], tuple(map(tuple, clip)), self.targets.get(target))
        cached = palette_cache.get(key)
        if cached is None:
            bones = palette(g, world, data, nodes_at, bone_count)
            cached = palette_cache[key] = (project_mesh(g, bones, data, clip), bones)
        projected, bones = cached
        if g.boneCount == 0:
            d.culled = box_outside(g.bucket_box(material_index), bones[0], clip)
        else:
            d.culled = spheres_outside(bone_bounds(g, material_index), bones, clip)
        if d.fog:
            farthest = (box_farthest(g.bucket_box(material_index), bones[0], clip) if g.boneCount == 0 else
                        spheres_farthest(bone_bounds(g, material_index), bones, clip))
            if cam["far"] - cam["fogPlane"] > 1e-3 and farthest <= cam["fogPlane"]:
                d.fog = False
                d.mesh_switches &= ~MV_FOG
        if d.fog and g.boneCount == 0 and not d.date and d.fix == 1.0 and not d.black and \
                d.textured and not d.mask_alpha:
            ambient, _, diffuse = struct.unpack_from("<3f", data, material + 8) if material is not None else (1.0, 1.0, 1.0)
            light = ([a * ambient for a in self.lights[0]], [(rigid_light(world, at), [c * diffuse for c in shine]) for at, shine in self.lights[1]]) \
                if d.mesh_switches & MV_LIT else None
            tint = [(s.materialColour >> (8 * c) & 255) / 255.0 for c in range(3)]
            d.fog_added = fog_bend_levels(fog_bend(g, material_index), bones[0], clip, cam["fogPlane"], cam["far"], light, tint) <= FOG_BEND_MOST
            if d.fog_added:
                d.mesh_switches |= MV_FOG_ADDED
        if d.date:
            d.box = mesh_box(g, bones, clip, self.targets.get(target, (WIDTH, HEIGHT)))
            if g.boneCount == 0:
                d.box = cut_to_bucket_box(d.box, g.bucket_box(material_index), bones[0], clip, self.targets.get(target, (WIDTH, HEIGHT)))
        d.solid_source = (g, bones, clip, material_index)
        d.reach = lambda size, g=g, bones=bones, clip=clip, material=material_index: mesh_reach(g, bones, clip, size, material)
        edge = self.pass_raster.get(target)
        if edge is not None and getattr(edge, "edge_clear", False) and d.alpha_max != 0.0:
            x0, y0, x1, y1 = mesh_box(g, bones, clip, self.targets[target])
            edge.edge_clear = x0 > 0 and y0 > 0 and x1 < self.targets[target][0] and y1 < self.targets[target][1]
        idx = [i for t in tris for i in t]
        d.indices = len(idx)
        d.vertices = len(set(idx))
        d.tris = tris
        d.ray_source = (g, projected, assets.get(slot_of(s.texture)) if d.textured else None, material)
        uv_moves = struct.unpack_from("<6f", data, material + 24) if material is not None else (1.0, 0.0, 0.0, 1.0, 0.0, 0.0)
        d.pair_source = (g, bones, clip, assets.get(slot_of(s.texture)) if d.textured else None, s.addressU < 2 and s.addressV < 2, material_alpha,
                         uv_moves == (1.0, 0.0, 0.0, 1.0, 0.0, 0.0))
        d.triangles = triangles_from(4, idx, projected, self.targets.get(target, (WIDTH, HEIGHT)), d.cull)
        d.label = f"mesh geo {geometry} mat {material_index} tex {d.texture if d.textured else '-'} alpha {s.alpha1 & 0xff:02x} test {s.test1:05x}"
        if d.date and date_changes_nothing(d):
            d.changes_nothing, d.seen, d.seen_indices, d.seen_dropped = True, [], 0, len(d.triangles)
        if solid and others:
            d.mixed = (solid, others)
            d.parts = self._split_solid(d, material_alpha, others_most, projected)
        self.draws.append(d)
        if material is None:
            return
        effects = struct.unpack_from("<I", data, material + 20)[0]
        dual_tex, dsrc, ddst = struct.unpack_from("<3I", data, material + 48)
        env_tex = struct.unpack_from("<I", data, material + 88)[0]
        env_alpha, env_fix = struct.unpack_from("<2I", data, material + 96)
        base = d
        if effects in (4, 6) and dual_tex != NONE and slot_of(dual_tex) >= 0:
            p = extra_pass(base, "dual")
            p.blend = 1 if (dsrc, ddst) == (5, 6) else 2
            p.recorded_blend = p.blend
            p.depthWrite = 0
            _, p.textured, p.texture = self._sampled(dual_tex, slot_of, assets)
            p.mesh_switches = base.mesh_switches & ~MV_FOG_ADDED | MV_UV2
            if base.parts and dual_joins(base.parts[0], p):
                # gxm.c add_mesh: the solid triangles' own draw holds the pass, which then draws the others alone
                rest = with_triangles(p, base.parts[1].triangles)
                rest.tris, rest.indices, rest.vertices, rest.parts = base.parts[1].tris, base.parts[1].indices, base.parts[1].vertices, None
                base.parts[0].dual, p.parts = p.blend, [rest]
            self.draws.append(p)
        if effects == 2 and env_tex != NONE and slot_of(env_tex) >= 0 and ((env_alpha & 0xFF) == 0x68 and env_fix == 0x80 or env_alpha & 0xFF == 0x58 and not (base.black and shadow_holds_alpha(base, s))):
            p = extra_pass(base, "env")
            p.blend = 3 if env_alpha & 0xFF == 0x68 else 7
            p.recorded_blend = p.blend
            p.mesh_switches = base.mesh_switches & ~MV_FOG_ADDED | MV_ENV
            p.extra_alpha, p.textured, p.texture = self._sampled(env_tex, slot_of, assets)
            if p.blend == 7 and base.black:
                p.blend = p.recorded_blend = 0
                p.mask_all, p.mask_alpha = False, True
            if p.blend == 7:
                p.box = mesh_reach(g, bones, clip, self.targets.get(target, (WIDTH, HEIGHT)), material_index)
            self.draws.append(p)


def shadow_holds_alpha(d, s):
    """gxm.c shadow_holds_alpha: a black pass over this shadow's triangles changes nothing DATE reads."""
    return d.date and not s.zWrite and s.materialColour >> 24 < 255 and alpha_test_main(s.test1, 0, d.alpha_min)[0] == 0


def extra_pass(base, what):
    """gxm.c extra_pass: the same triangles in their own state, no alpha test, no DATE."""
    p = Draw(MESH, base.target)
    for k, v in vars(base).items():
        setattr(p, k, v)
    p.fix, p.test1, p.date, p.extra = 1.0, 0, False, what
    p.alpha_min = 1.0
    p.base = base
    p.fog_added = p.changes_nothing = False
    p.seen = None
    if base.mask_none:
        p.mask_all, p.mask_none = True, False
    if base.rgb_alone:
        p.mask_all, p.rgb_alone = True, False
    p.label = base.label + " +" + what
    return p


def palette(g, world, data, nodes_at, bone_count):
    """gxm.c add_mesh's bone palette: three rows per bone; None for a bone the draw does not carry (zero rows)."""
    nb = g.boneCount if g.boneCount > 0 else 1
    bones = []
    for i in range(nb):
        if g.boneCount == 0 or bone_count == 0:
            bones.append(bone_rows(IDENTITY, world))
        elif i < bone_count:
            a = struct.unpack_from("<16f", data, g.skinToBone + i * 64)
            b = struct.unpack_from("<16f", data, nodes_at + i * 64)
            bones.append(bone_rows(a, b))
        else:
            bones.append(None)
    return bones


def bone_bounds(g, material=None):
    """gxm.c bone_bounds (material None: every vertex) or cover.h gxm_bucket_bones (the bucket's vertices), over the vertices as gxm.c
    mesh_vertices builds them: per bone (centre, radius) or None, the weight sums' (min, max), min -1 for a negative weight, and the weight
    slots the vertices use (GxmBucketBones.weights: past them every weight is 0; at least 1)."""
    if material in g.bone_bounds:
        return g.bone_bounds[material]
    n = g.boneCount if g.boneCount > 0 else 1
    lo = [[math.inf] * 3 for _ in range(n)]
    hi = [[-math.inf] * 3 for _ in range(n)]
    pos = struct.unpack_from("<%df" % (g.vertexCount * 3), g.data, g.positions)
    if g.boneCount > 0:
        bidx = g.data[g.boneIndices:g.boneIndices + 4 * g.vertexCount]
        bw = struct.unpack_from("<%df" % (4 * g.vertexCount), g.data, g.boneWeights)
    wmin, wmax, slots = math.inf, -math.inf, 1
    for v in range(g.vertexCount) if material is None else sorted({v for t in g.bucket(material) for v in t}):
        if g.boneCount > 0:
            ws = [(bidx[v * 4 + k], bw[v * 4 + k]) if bidx[v * 4 + k] < g.boneCount else (0, 0.0) for k in range(4)]
        else:
            ws = [(0, 1.0), (0, 0.0), (0, 0.0), (0, 0.0)]
        total = sum(w for _, w in ws)
        if any(w < 0.0 for _, w in ws):
            wmin = -1.0
        elif wmin >= 0.0:
            wmin = min(wmin, total)
        wmax = max(wmax, total)
        slots = max([slots] + [k + 1 for k, (_, w) in enumerate(ws) if w != 0.0])
        for b, w in ws:
            if w != 0.0:
                for c in range(3):
                    lo[b][c] = min(lo[b][c], pos[v * 3 + c])
                    hi[b][c] = max(hi[b][c], pos[v * 3 + c])
    spheres = []
    for b in range(n):
        if lo[b][0] > hi[b][0]:
            spheres.append(None)
            continue
        centre = [0.5 * (lo[b][c] + hi[b][c]) for c in range(3)]
        half = [0.5 * (hi[b][c] - lo[b][c]) for c in range(3)]
        spheres.append((centre, math.sqrt(sum(h * h for h in half)) + 1e-5 * sum(abs(centre[c]) + half[c] for c in range(3))))
    g.bone_halves[material] = [[0.5 * (h - l) + 1e-5 * (abs(l) + abs(h)) for l, h in zip(lo[b], hi[b])] if lo[b][0] <= hi[b][0] else None for b in range(n)]
    g.bone_bounds[material] = (spheres, wmin, wmax, slots)
    return g.bone_bounds[material]


def full_box(size):
    return (0, 0, size[0], size[1])


def clip_box(x, y, w, size):
    """gxm.c clip_box: pixel box (x0, y0, x1, y1) from clip-coordinate bounds."""
    if not w[0] > 1e-6 or not all(math.isfinite(v) for v in (*x, *y, *w)):
        return full_box(size)

    def edge(ndc, n, out):
        pixel = n * 0.5 * (1.0 + min(max(ndc, -2.0), 2.0))
        e = math.floor(pixel) - 1.0 if out < 0 else math.ceil(pixel) + 1.0
        return int(min(max(e, 0.0), n))
    nx0, nx1 = min(x[0] / w[0], x[0] / w[1]), max(x[1] / w[0], x[1] / w[1])
    ny0, ny1 = min(y[0] / w[0], y[0] / w[1]), max(y[1] / w[0], y[1] / w[1])
    return (edge(nx0, size[0], -1), edge(-ny1, size[1], -1), edge(nx1, size[0], 1), edge(-ny0, size[1], 1))


def mesh_box(g, bones, clip, size, material=None):
    """gxm.c mesh_box: a DATE mesh draw's box from its geometry's (or its bucket's) bone spheres, its palette and the clip rows."""
    spheres, wmin, wmax, _ = bone_bounds(g, material)
    if wmin < 0.0:
        return full_box(size)
    rows = (clip[0], clip[1], clip[3])
    box = None
    for sphere, half, m in zip(spheres, g.bone_halves[material], bones):
        if sphere is None:
            continue
        m = m or [[0.0] * 4] * 3
        cx, cy, cz = sphere[0]
        world = [m[k][0] * cx + m[k][1] * cy + m[k][2] * cz + m[k][3] for k in range(3)]
        ends = []
        for c in rows:
            centre = c[0] * world[0] + c[1] * world[1] + c[2] * world[2] + c[3]
            reach = sum(abs(c[0] * m[0][col] + c[1] * m[1][col] + c[2] * m[2][col]) * half[col] for col in range(3))
            v = [s * e + (1.0 - s) * c[3] for s in (wmin, wmax) for e in (centre - reach, centre + reach)]
            slack = 1e-5 * (abs(min(v)) + abs(max(v)))
            ends.append((min(v) - slack, max(v) + slack))
        if not ends[2][0] > 1e-6:
            return full_box(size)
        own = clip_box(*ends, size)
        box = own if box is None else (min(box[0], own[0]), min(box[1], own[1]), max(box[2], own[2]), max(box[3], own[3]))
    return (0, 0, 0, 0) if box is None or box[2] <= box[0] or box[3] <= box[1] else box


def mesh_reach(g, bones, clip, size, material):
    """gxm.c reach_box of a mesh: a box that holds every fragment of its bucket."""
    if g.boneCount > 0:
        return mesh_box(g, bones, clip, size, material)
    b, m = g.bucket_box(material), bones[0]
    ends = [[], [], []]
    for corner in range(8):
        p = [b[corner >> k & 1][k] for k in range(3)]
        world = [m[r][0] * p[0] + m[r][1] * p[1] + m[r][2] * p[2] + m[r][3] for r in range(3)]
        for a, c in enumerate((clip[0], clip[1], clip[3])):
            ends[a].append(c[0] * world[0] + c[1] * world[1] + c[2] * world[2] + c[3])
    return clip_box(*[(min(e), max(e)) for e in ends], size)


def box_outside(box, rows, clip):
    """cover.h gxm_box_outside: every corner of the geometry-space box, placed by rows and seen through clip, beyond one side plane of the
    view (clip x or y past w or -w) by more than 1e-5 of the magnitudes of the transforms' terms."""
    lo, hi = box
    outside = {(0, 1), (0, -1), (1, 1), (1, -1)}
    for c in range(8):
        g = [hi[k] if c >> k & 1 else lo[k] for k in range(3)]
        world = [rows[r][3] + sum(rows[r][k] * g[k] for k in range(3)) for r in range(3)]
        size = [abs(rows[r][3]) + sum(abs(rows[r][k] * g[k]) for k in range(3)) for r in range(3)]
        at = [clip[a][3] + sum(clip[a][k] * world[k] for k in range(3)) for a in (0, 1, 3)]
        magnitude = [abs(clip[a][3]) + sum(abs(clip[a][k]) * size[k] for k in range(3)) for a in (0, 1, 3)]
        for a in (0, 1):
            slack = 1e-5 * (magnitude[a] + magnitude[2])
            for side in (1, -1):
                if not side * at[a] - at[2] > slack:
                    outside.discard((a, side))
    return bool(outside)


def cut_to_bucket_box(box, bucket, rows, clip, size):
    """gxm.c cut_to_bucket_box: a rigid mesh draw's box cut to its bucket's corners as seen (cover.h gxm_box_seen)."""
    lo, hi = bucket
    corners, seen = [], []
    for c in range(8):
        g = [hi[k] if c >> k & 1 else lo[k] for k in range(3)]
        world = [rows[r][3] + sum(rows[r][k] * g[k] for k in range(3)) for r in range(3)]
        bulk = [abs(rows[r][3]) + sum(abs(rows[r][k] * g[k]) for k in range(3)) for r in range(3)]
        corners.append([(row[3] + sum(row[k] * world[k] for k in range(3)), 1e-5 * (abs(row[3]) + sum(abs(row[k]) * bulk[k] for k in range(3))))
                        for row in clip])
    before = [c[2][0] + c[3][0] + 2.0 * (c[2][1] + c[3][1]) for c in corners]
    if min(before) < 0.0:
        cut = []
        for a, b in ((a, a | 1 << k) for k in range(3) for a in range(8) if not a >> k & 1):
            if (before[a] < 0.0) != (before[b] < 0.0):
                t = before[a] / (before[a] - before[b])
                cut.append([(u[0] + t * (v[0] - u[0]), max(u[1], v[1])) for u, v in zip(corners[a], corners[b])])
        corners = [c for c, d in zip(corners, before) if d >= 0.0] + cut
        if not corners:
            return (0, 0, 0, 0)
    for x, y, _, w in corners:
        if not w[0] - w[1] > 1e-6:
            return box
        ends = (w[0] - w[1], w[0] + w[1])
        seen.append([f((v[0] + s * v[1]) / e for e in ends) for f, s in ((min, -1), (max, 1)) for v in (x, y)])
    own = clip_box((min(s[0] for s in seen), max(s[2] for s in seen)), (min(s[1] for s in seen), max(s[3] for s in seen)), (1.0, 1.0), size)
    cut = (max(box[0], own[0]), max(box[1], own[1]), min(box[2], own[2]), min(box[3], own[3]))
    return cut if cut[2] > cut[0] and cut[3] > cut[1] else (0, 0, 0, 0)


def box_farthest(box, rows, clip):
    """cover.h gxm_box_farthest: a bound from above on the clip w of the geometry-space box, placed by rows and seen through clip."""
    lo, hi = box
    w = clip[3]
    most = w[3] + sum(w[r] * rows[r][3] for r in range(3))
    magnitude = abs(w[3]) + sum(abs(w[r] * rows[r][3]) for r in range(3))
    for k in range(3):
        through = sum(w[r] * rows[r][k] for r in range(3))
        most += max(through * lo[k], through * hi[k])
        magnitude += sum(abs(w[r] * rows[r][k]) for r in range(3)) * max(abs(lo[k]), abs(hi[k]))
    return most + 1e-5 * magnitude


def spheres_farthest(bounds, bones, clip):
    """cover.h gxm_spheres_farthest: box_farthest for a skinned bucket's vertices; infinite when no sphere bounds them."""
    spheres, wmin, wmax, _ = bounds
    if wmin < 0.0:
        return math.inf
    w = clip[3]
    most, magnitude = -math.inf, 0.0
    for sphere, m in zip(spheres, bones):
        if sphere is None:
            continue
        m = m or [[0.0] * 4] * 3
        centre, r = sphere
        through = [sum(w[k] * m[k][c] for k in range(3)) for c in range(3)]
        at = sum(w[k] * m[k][3] for k in range(3)) + sum(through[c] * centre[c] for c in range(3))
        most = max(most, at + r * math.sqrt(sum(t * t for t in through)))
        magnitude = max(magnitude, sum(abs(w[k]) * (abs(m[k][3]) + sum(abs(m[k][c]) * (abs(centre[c]) + r) for c in range(3))) for k in range(3)))
    if most == -math.inf:
        return math.inf
    return max(wmin * most, wmax * most) + w[3] + 1e-5 * (wmax * magnitude + abs(w[3]))


def spheres_outside(bounds, bones, clip):
    """cover.h gxm_spheres_outside: every point a skinned bucket's vertices can reach (gxm.c mesh_box's bound: the weight sum s times a mix
    of its bones' placed spheres, plus 1 - s times the world origin) beyond one side plane of the view (clip x or y past w or -w) by more
    than 1e-5 of the magnitudes of the terms."""
    spheres, wmin, wmax, _ = bounds
    if wmin < 0.0:
        return False
    for a in (0, 1):
        for side in (1.0, -1.0):
            row = [side * clip[a][k] - clip[3][k] for k in range(4)]
            least, magnitude = math.inf, 0.0
            for sphere, m in zip(spheres, bones):
                if sphere is None:
                    continue
                m = m or [[0.0] * 4] * 3
                centre, r = sphere
                world = [m[k][0] * centre[0] + m[k][1] * centre[1] + m[k][2] * centre[2] + m[k][3] for k in range(3)]
                length = math.sqrt(sum((row[0] * m[0][c] + row[1] * m[1][c] + row[2] * m[2][c]) ** 2 for c in range(3)))
                least = min(least, row[0] * world[0] + row[1] * world[1] + row[2] * world[2] - r * length)
                magnitude = max(magnitude, sum(abs(row[k]) * (abs(m[k][3]) + sum(abs(m[k][j]) * (abs(centre[j]) + r) for j in range(3)))
                                               for k in range(3)))
            if least == math.inf:
                continue
            reach = min(wmin * least, wmax * least) + row[3]
            if reach > 1e-5 * (wmax * magnitude + abs(row[3])):
                return True
    return False


def project_mesh(g, bones, data, clip):
    """Clip-space positions of every vertex: gxm.c mesh program's skinning (palette from add_mesh) times the camera's clip rows."""
    c0, c1, c2, c3 = clip
    out = []
    pos = struct.unpack_from("<%df" % (g.vertexCount * 3), data, g.positions)
    if g.boneCount > 0:
        bidx = data[g.boneIndices:g.boneIndices + 4 * g.vertexCount]
        bw = struct.unpack_from("<%df" % (4 * g.vertexCount), data, g.boneWeights)
    for v in range(g.vertexCount):
        x, y, z = pos[v * 3:v * 3 + 3]
        if g.boneCount > 0:
            sx = sy = sz = 0.0
            for k in range(4):
                b = bidx[v * 4 + k]
                if b >= g.boneCount:
                    continue
                w = bw[v * 4 + k]
                m = bones[b]
                if w == 0.0 or m is None:
                    continue
                sx += w * (m[0][0] * x + m[0][1] * y + m[0][2] * z + m[0][3])
                sy += w * (m[1][0] * x + m[1][1] * y + m[1][2] * z + m[1][3])
                sz += w * (m[2][0] * x + m[2][1] * y + m[2][2] * z + m[2][3])
        else:
            m = bones[0]
            sx = m[0][0] * x + m[0][1] * y + m[0][2] * z + m[0][3]
            sy = m[1][0] * x + m[1][1] * y + m[1][2] * z + m[1][3]
            sz = m[2][0] * x + m[2][1] * y + m[2][2] * z + m[2][3]
        out.append((c0[0] * sx + c0[1] * sy + c0[2] * sz + c0[3], c1[0] * sx + c1[1] * sy + c1[2] * sz + c1[3],
                    c2[0] * sx + c2[1] * sy + c2[2] * sz + c2[3], c3[0] * sx + c3[1] * sy + c3[2] * sz + c3[3]))
    return out


def quad_triangles(size, depth):
    w, h = size
    return [(0.0, 0.0, depth, w, 0.0, depth, 0.0, h, depth), (w, 0.0, depth, 0.0, h, depth, w, h, depth)]


def clip_near(poly):
    """Sutherland-Hodgman against GL's near plane (z >= -w), which also keeps w > 0 for a perspective camera."""
    out = []
    n = len(poly)
    for i in range(n):
        a, b = poly[i], poly[(i + 1) % n]
        da, db = a[2] + a[3], b[2] + b[3]
        if da >= 0:
            out.append(a)
        if (da >= 0) != (db >= 0):
            t = da / (da - db)
            out.append(tuple(a[k] + t * (b[k] - a[k]) for k in range(4)))
    return out


def triangles_from(prim, idx, pos, size, cull):
    """Screen triangles of a primitive (TRIANGLES 4, STRIP 5, FAN 6; LINES 1 rasterise nothing here), clipped at the near plane and the
    frustum, culled as GL culls (rwCULLMODE 2 drops GL back faces: clockwise in GL's y-up NDC), in pixels of a size[0] x size[1] surface."""
    W, H = size
    if prim == 4:
        corners = [(idx[k], idx[k + 1], idx[k + 2]) for k in range(0, len(idx) - 2, 3)]
    elif prim == 5:
        corners = [(idx[k], idx[k + 1], idx[k + 2]) if k % 2 == 0 else (idx[k + 1], idx[k], idx[k + 2]) for k in range(len(idx) - 2)]
    elif prim == 6:
        corners = [(idx[0], idx[k + 1], idx[k + 2]) for k in range(len(idx) - 2)]
    else:
        return []
    out = []
    for i0, i1, i2 in corners:
        a, b, c = pos[i0], pos[i1], pos[i2]
        # trivially outside one frustum plane
        if (a[0] > a[3] and b[0] > b[3] and c[0] > c[3]) or (a[0] < -a[3] and b[0] < -b[3] and c[0] < -c[3]) or \
           (a[1] > a[3] and b[1] > b[3] and c[1] > c[3]) or (a[1] < -a[3] and b[1] < -b[3] and c[1] < -c[3]) or \
           (a[2] > a[3] and b[2] > b[3] and c[2] > c[3]) or (a[2] < -a[3] and b[2] < -b[3] and c[2] < -c[3]):
            continue
        poly = [a, b, c]
        if a[2] < -a[3] or b[2] < -b[3] or c[2] < -c[3]:
            poly = clip_near(poly)
            if len(poly) < 3:
                continue
        scr = []
        for x, y, z, w in poly:
            if w <= 1e-9:
                break
            iw = 1.0 / w
            scr.append(((x * iw * 0.5 + 0.5) * W, (0.5 - y * iw * 0.5) * H, z * iw * 0.5 + 0.5))
        if len(scr) < 3:
            continue
        for k in range(1, len(scr) - 1):
            p, q, r = scr[0], scr[k], scr[k + 1]
            # signed area in screen (y down); GL counter-clockwise (front) in y-up NDC is negative here
            area2 = (q[0] - p[0]) * (r[1] - p[1]) - (r[0] - p[0]) * (q[1] - p[1])
            if area2 == 0.0:
                continue
            if cull == 2 and area2 > 0.0 or cull == 3 and area2 < 0.0:
                continue
            out.append((p[0], p[1], p[2], q[0], q[1], q[2], r[0], r[1], r[2]))
    return out


# ---- Alpha-support clipping (gxm.c clip_to_support, support.h) -----------------------------------------------------------------------------

SUPPORT_MAX = 64
SUPPORT_MAX_AREA = 0.9
CLIP_TRIANGLES = 16
CLIP_MIN_PIXELS = 1024.0
CUT_TRIANGLES = 255


def triangle_corners(prim, idx):
    if prim == 4:
        return [tuple(idx[k:k + 3]) for k in range(0, len(idx) - 2, 3)]
    if prim in (5, 6):
        return [(idx[0] if prim == 6 else idx[k], idx[k + 1], idx[k + 2]) for k in range(len(idx) - 2)]
    return []


def convex_hull(points):
    """Andrew's monotone chain, counter-clockwise, collinear points dropped."""
    pts = sorted(set(points))
    if len(pts) < 3:
        return pts

    def cross(o, a, b):
        return (a[0] - o[0]) * (b[1] - o[1]) - (a[1] - o[1]) * (b[0] - o[0])
    lower, upper = [], []
    for p in pts:
        while len(lower) >= 2 and cross(lower[-2], lower[-1], p) <= 0:
            lower.pop()
        lower.append(p)
    for p in reversed(pts):
        while len(upper) >= 2 and cross(upper[-2], upper[-1], p) <= 0:
            upper.pop()
        upper.append(p)
    return lower[:-1] + upper[:-1]


def alpha_support(data, r):
    """support.h gxm_alpha_support: (w, h, outline, hull area) of every sample a texel with alpha can reach, or None (as gxm.c: P8 and P4
    rasters of a width that is a multiple of 16, an outline of at most SUPPORT_MAX vertices, a hull of at most SUPPORT_MAX_AREA of the unit
    square). An outline vertex is (u, v, su, sv): a hull vertex and the rectangle corner a draw moves it by."""
    if hasattr(r, "support"):
        return r.support
    r.support = None
    depth = 8 if r.format == 0x25 else 4 if r.format == 0x45 else r.depth
    if not r.has_texture or r.target or r.frame or depth not in (4, 8) or r.width % 16:
        return None
    w, h = r.width, r.height
    alpha = []
    for i in range(256 if depth == 8 else 16):
        src = ((i & ~0x18) | ((i & 8) << 1) | ((i & 16) >> 1)) if depth == 8 else i
        alpha.append(data[r.palette + src * 4 + 3])
    first, last = [w] * h, [-1] * h
    for y in range(h):
        row = data[r.pixels + y * r.stride:r.pixels + y * r.stride + (w if depth == 8 else w // 2)]
        xs = [x for x in range(w) if alpha[row[x] if depth == 8 else (row[x // 2] >> (4 * (x % 2))) & 15]]
        if xs:
            first[y], last[y] = xs[0], xs[-1]
    points = []
    for cy in range(-1, h):
        rows = (h - 1 if cy < 0 else cy, 0 if cy < 0 else cy, cy + 1 if cy + 1 < h else 0, cy + 1 if cy + 1 < h else h - 1)
        lo, hi = min(first[k] for k in rows), max(last[k] for k in rows)
        if hi < 0:
            continue
        left, right = -1 if hi == w - 1 else lo - 1, w - 1 if lo == 0 else hi
        u0, u1, v0, v1 = (left + 0.5) / w, (right + 1.5) / w, (cy + 0.5) / h, (cy + 1.5) / h
        points += [(u0, v0), (u1, v0), (u0, v1), (u1, v1)]
    hull = convex_hull(points)
    n = len(hull)
    area = sum((hull[k][0] - hull[0][0]) * (hull[k + 1][1] - hull[0][1]) - (hull[k][1] - hull[0][1]) * (hull[k + 1][0] - hull[0][0])
               for k in range(1, n - 1)) / 2 if n >= 3 else 0.0
    if n < 3 or area > SUPPORT_MAX_AREA:
        return None
    corners = ((1, -1), (1, 1), (-1, 1), (-1, -1))   # in the order a counter-clockwise turning normal meets them

    def corner(su, sv):
        return corners.index((su, sv))
    outline, previous = [], None
    for k in range(n + 1):
        (pu, pv), (qu, qv) = hull[k % n], hull[(k + 1) % n]
        du, dv = qu - pu, qv - pv
        nu, nv = (dv > 0) - (dv < 0), (du < 0) - (du > 0)
        start = corner(nu or (-1 if du > 0 else 1), nv or (-1 if dv > 0 else 1))
        end = corner(nu or (1 if du > 0 else -1), nv or (1 if dv > 0 else -1))
        c = previous
        while previous is not None and c != start:
            c = (c + 1) % 4
            outline.append((pu, pv) + corners[c])
        if k == n:
            break
        if previous is None:
            outline.append((pu, pv) + corners[start])
        outline.append((qu, qv) + corners[end])
        previous = end
    outline.pop()
    if len(outline) <= SUPPORT_MAX:
        r.support = (w, h, outline, area)
    return r.support


def support_map(w, h, screen_uv, corners, margin=0.5):
    """support.h gxm_support_map: the UV-to-target map through the largest triangle (x0, xu, xv, y0, yu, yv) and the half-sizes (a, b) of
    the UV rectangle holding every UV within margin pixels (plus the field's stray from affine); None when not clippable."""
    best, best_area = None, 0.0
    for t in corners:
        (ax, ay, au, av), (bx, by, bu, bv), (cx, cy, cu, cv) = (screen_uv[k] for k in t)
        area = abs((bx - ax) * (cy - ay) - (cx - ax) * (by - ay))
        if area > best_area and abs((bu - au) * (cv - av) - (cu - au) * (bv - av)) > 1e-9:
            best, best_area = t, area
    if best is None:
        return None
    (x0, y0, u0, v0), (x1, y1, u1, v1), (x2, y2, u2, v2) = (screen_uv[k] for k in best)
    du1, dv1, du2, dv2 = u1 - u0, v1 - v0, u2 - u0, v2 - v0
    det = du1 * dv2 - du2 * dv1
    xu, xv = ((x1 - x0) * dv2 - (x2 - x0) * dv1) / det, ((x2 - x0) * du1 - (x1 - x0) * du2) / det
    yu, yv = ((y1 - y0) * dv2 - (y2 - y0) * dv1) / det, ((y2 - y0) * du1 - (y1 - y0) * du2) / det
    ox, oy = x0 - xu * u0 - xv * v0, y0 - yu * u0 - yv * v0
    stray = 0.0
    for t in corners:
        for k in t:
            x, y, u, v = screen_uv[k]
            if not (-0.5 / w <= u <= 1 + 0.5 / w and -0.5 / h <= v <= 1 + 0.5 / h):
                return None
            stray = max(stray, abs(ox + xu * u + xv * v - x) + abs(oy + yu * u + yv * v - y))
    if stray > 1.0:
        return None
    grow, jacobian = margin + stray, abs(xu * yv - xv * yu)
    return (ox, xu, xv, oy, yu, yv), grow * (abs(yv) + abs(xv)) / jacobian, grow * (abs(yu) + abs(xu)) / jacobian


def support_polygon(support, screen_uv, corners, margin=0.5):
    """support.h gxm_support_polygon: the outline grown by a rectangle holding every UV within margin pixels (plus the field's stray from
    affine) of the hull, on the target; None when not clippable."""
    w, h, outline, _ = support
    fit = support_map(w, h, screen_uv, corners, margin)
    if fit is None:
        return None
    (ox, xu, xv, oy, yu, yv), a, b = fit
    return [(ox + xu * (u + su * a) + xv * (v + sv * b), oy + yu * (u + su * a) + yv * (v + sv * b)) for u, v, su, sv in outline]


def dead_alpha(vertex_alpha):
    """support.h gxm_dead_alpha: the largest doubled texel alpha whose fragments get the GS's alpha 0 under vertex_alpha, with 1/16 of a step
    to spare; 255 when every texel's does."""
    dead = 0
    while dead < 255 and gs_alpha(f32(f32(f32((dead + 1) / 255.0) * vertex_alpha) + 1.0 / 16.0 / 128.0)) == 0:
        dead += 1
    return dead


def alpha_bands(data, r, dead=0):
    """support.h gxm_alpha_bands: (w, h, bands, area), the sample cells some texel with alpha above dead reaches as UV rectangles (u0, v0, u1,
    v1), each a run of cell rows spanning the same columns, and their share of the unit square; None for a raster gxm.c scans no support of
    or one whose every texel has alpha 0; above a dead level the bands may be none."""
    if not hasattr(r, "bands"):
        r.bands = {}
    if dead in r.bands:
        return r.bands[dead]
    r.bands[dead] = None
    depth = 8 if r.format == 0x25 else 4 if r.format == 0x45 else r.depth
    if not r.has_texture or r.target or r.frame or depth not in (4, 8) or r.width % 16:
        return None
    if dead and alpha_bands(data, r) is None:
        return None
    w, h = r.width, r.height
    alpha = []
    for i in range(256 if depth == 8 else 16):
        src = ((i & ~0x18) | ((i & 8) << 1) | ((i & 16) >> 1)) if depth == 8 else i
        a = data[r.palette + src * 4 + 3]
        alpha.append(255 if a >= 128 else 2 * a)
    first, last = [w] * h, [-1] * h
    for y in range(h):
        row = data[r.pixels + y * r.stride:r.pixels + y * r.stride + (w if depth == 8 else w // 2)]
        xs = [x for x in range(w) if alpha[row[x] if depth == 8 else (row[x // 2] >> (4 * (x % 2))) & 15] > dead]
        if xs:
            first[y], last[y] = xs[0], xs[-1]
    bands, area = [], 0.0
    for cy in range(-1, h):
        rows = (h - 1 if cy < 0 else cy, 0 if cy < 0 else cy, cy + 1 if cy + 1 < h else 0, cy + 1 if cy + 1 < h else h - 1)
        lo, hi = min(first[k] for k in rows), max(last[k] for k in rows)
        if hi < 0:
            continue
        left, right = -1 if hi == w - 1 else lo - 1, w - 1 if lo == 0 else hi
        u0, u1, v0, v1 = (left + 0.5) / w, (right + 1.5) / w, (cy + 0.5) / h, (cy + 1.5) / h
        if bands and bands[-1][3] == v0 and bands[-1][0] == u0 and bands[-1][2] == u1:
            bands[-1] = bands[-1][:3] + (v1,)
        else:
            bands.append((u0, v0, u1, v1))
        area += (u1 - u0) * (v1 - v0)
    if bands or dead:
        r.bands[dead] = (w, h, bands, area)
    return r.bands[dead]


def uv_rectangle(corners, uv):
    """gxm.c flat_rectangle: the two triangles are the halves of a rectangle of UV, each without one of two opposite corners."""
    if len(corners) != 2:
        return False
    at = {tuple(uv[k]) for t in corners for k in t}
    left = [at - {tuple(uv[k]) for k in t} for t in corners]
    return len(at) == 4 and len({u for u, _ in at}) == 2 and len({v for _, v in at}) == 2 and [len(c) for c in left] == [1, 1] and \
        all(a != b for a, b in zip(*(next(iter(c)) for c in left)))


def cut_to_cells(d, prim, idx, pos, uv, alpha, r, data, size, any_alpha=False):
    """gxm.c cut_to_cells: an Im3D triangle list blended by As with no test and no depth write, colour written, drawn run by run, each only
    over its texture's alpha cells (alpha_bands) grown and mapped through the run's own map from UV; a run is the triangles each sharing a
    vertex with the one before, with one w > 0 at every vertex. Per run: its screen triangles, its bands as quads (four (x, y) corners, as
    the stencil draw marks them) and the same bands made disjoint, a shared row edge not grown, to count each pixel once; or None. The cells
    are those above the run's dead level (dead_alpha of its largest vertex alpha, `alpha` per vertex), none when every texel is at or under
    it; with any_alpha, those above 0. The whole draw's level decides only whether to cut."""
    mode, _, no_depth_write = alpha_test_main(d.test1, d.depthWrite, d.alpha_min, d.alpha_max)
    if prim != 4 or main_blend(d) not in (1, 2, 4) or mode != 0 or (d.depthWrite and not no_depth_write) or d.date or not d.mask_all \
            or r is None:
        return None
    corners = triangle_corners(prim, idx)
    if alpha_bands(data, r) is None or not 0 < len(corners) <= CUT_TRIANGLES:
        return None
    cells = alpha_bands(data, r, 0 if any_alpha else dead_alpha(max(alpha[k] for t in corners for k in t)))
    w, h, bands, area = cells
    W, H = size
    screen_uv = {}
    for t in corners:
        if any(not pos[k][3] > 0.0 or pos[k][3] != pos[t[0]][3] for k in t):
            return None
        for k in t:
            x, y, _, cw = pos[k]
            screen_uv[k] = ((f32(x / cw) + 1.0) * 0.5 * W, (1.0 - f32(y / cw)) * 0.5 * H) + tuple(uv[k])
    covered = sum(abs((screen_uv[b][0] - screen_uv[a][0]) * (screen_uv[c][1] - screen_uv[a][1]) -
                      (screen_uv[c][0] - screen_uv[a][0]) * (screen_uv[b][1] - screen_uv[a][1])) / 2 for a, b, c in corners)
    if covered * (1.0 - area) < CLIP_MIN_PIXELS:
        return None
    d.cut_pixels = covered * area
    raster, runs, first = r, [], 0
    d.cut_runs = []
    d.cut_joined = []
    d.flat_runs = not d.cull and all(tuple(pos[k][2:]) == tuple(pos[t[0]][2:]) for t in corners for k in t)

    def shares(a, b):
        """a vertex in common; in an Im2D list, which repeats a quad's shared vertices, a position and texture coordinates"""
        return set(a) & set(b) or (d.kind == IM2D and any(tuple(pos[i]) == tuple(pos[j]) and tuple(uv[i]) == tuple(uv[j]) for i in a for j in b))
    while first < len(corners):
        end = first + 1
        while end < len(corners) and shares(corners[end - 1], corners[end]) and pos[corners[end][0]][3] == pos[corners[end - 1][0]][3]:
            end += 1
        fit = support_map(w, h, screen_uv, corners[first:end])
        if fit is None:
            return None
        (ox, xu, xv, oy, yu, yv), a, b = fit
        if not any_alpha:
            bands = alpha_bands(data, raster, dead_alpha(max(alpha[k] for t in corners[first:end] for k in t)))[2]
            if len(bands) * 4 > 0xFFFF:
                return None

        def quad(u0, v0, u1, v1):
            return [(ox + xu * u + xv * v, oy + yu * u + yv * v) for u, v in ((u0, v0), (u1, v0), (u1, v1), (u0, v1))]
        drawn = [quad(u0 - a, v0 - b, u1 + a, v1 + b) for u0, v0, u1, v1 in bands]
        disjoint = [quad(u0 - a, v0 - (0 if k and bands[k - 1][3] == v0 else b), u1 + a, v1 + (0 if k + 1 < len(bands) and bands[k + 1][1] == v1 else b))
                    for k, (u0, v0, u1, v1) in enumerate(bands)]
        # support.h gxm_strip_open: each band and the seam to the next, a quarter of a texel high in the narrower one at each end
        pixels = sum(abs((screen_uv[q][0] - screen_uv[p][0]) * (screen_uv[t][1] - screen_uv[p][1]) -
                         (screen_uv[t][0] - screen_uv[p][0]) * (screen_uv[q][1] - screen_uv[p][1])) / 2 for p, q, t in corners[first:end])
        bands = band_cut(bands, pixels)
        edges, seam = [], 0.25 / h
        for k, (u0, v0, u1, v1) in enumerate(bands):
            def inside(n):
                """how far band k's edge to n lies inside it, at u0 and at u1"""
                return (seam if n[0] < u0 else 0.0), (seam if n[2] > u1 else 0.0)
            up = [v0 + s for s in inside(bands[k - 1])] if k else [max(0.0, v0 - b)] * 2
            down = [v1 - s for s in inside(bands[k + 1])] if k + 1 < len(bands) else [min(1.0, v1 + b)] * 2
            l, r = max(0.0, u0 - a), min(1.0, u1 + a)
            edges += [((l, up[0]), (r, up[1])), ((l, down[0]), (r, down[1]))]
        joined = [[(ox + xu * u + xv * v, oy + yu * u + yv * v) for u, v in (p[0], p[1], q[1], q[0])] for p, q in zip(edges, edges[1:])]
        d.cut_joined.append(joined)
        d.flat_runs = d.flat_runs and uv_rectangle(corners[first:end], uv)
        runs.append((triangles_from(4, idx[first * 3:end * 3], pos, size, d.cull), drawn, disjoint))
        d.cut_runs.append((first, end))
        first = end
    return runs


def texel_spans(corners, pos, uv, w, h, size):
    """gxm.c haze_area's measure of a triangle list: per triangle, the fewest target pixels a texel of its w x h texture spans along any
    direction (the smaller singular value of its map from texels to pixels, which one w at its vertices makes affine; infinite when it maps
    no texel area) and its area in pixels."""
    W, H = size
    spans = []
    for a, b, c in corners:
        (x0, y0), (x1, y1), (x2, y2) = (((pos[k][0] / pos[k][3] + 1.0) * 0.5 * W, (1.0 - pos[k][1] / pos[k][3]) * 0.5 * H) for k in (a, b, c))
        su, sv = (uv[b][0] - uv[a][0]) * w, (uv[b][1] - uv[a][1]) * h
        tu, tv = (uv[c][0] - uv[a][0]) * w, (uv[c][1] - uv[a][1]) * h
        area = abs((x1 - x0) * (y2 - y0) - (x2 - x0) * (y1 - y0)) / 2.0
        texels = su * tv - sv * tu
        if texels == 0.0:
            spans.append((math.inf, area))
            continue
        m00, m01 = ((x1 - x0) * tv - (x2 - x0) * sv) / texels, ((x2 - x0) * su - (x1 - x0) * tu) / texels
        m10, m11 = ((y1 - y0) * tv - (y2 - y0) * sv) / texels, ((y2 - y0) * su - (y1 - y0) * tu) / texels
        squares, scale = m00 * m00 + m01 * m01 + m10 * m10 + m11 * m11, abs(m00 * m11 - m01 * m10)
        largest = math.sqrt((squares + math.sqrt(max(0.0, squares * squares - 4.0 * scale * scale))) / 2.0)
        spans.append((scale / largest if largest > 0.0 else 0.0, area))
    return spans


def run_cover(corners, size, depth_test, culled):
    """cover.h gxm_run_cover: a run of restore_alpha (1 or 2 triangles, their vertices' clip positions in order) as (outline, the outline
    cut to the target, z / w least, greatest, covers, depth test); None for a run of another shape or with a vertex at w 0 or behind."""
    W, H = size
    if len(corners) == 3:
        quad = list(corners)
    elif len(corners) == 6:
        a, b = corners[:3], corners[3:]
        shared_a = [any(tuple(p) == tuple(q) for q in b) for p in a]
        if sum(shared_a) != 2 or sum(any(tuple(q) == tuple(p) for p in a) for q in b) != 2:
            return None
        own_a = shared_a.index(False)
        own_b = [any(tuple(q) == tuple(p) for p in a) for q in b].index(False)
        quad = [a[own_a], a[(own_a + 1) % 3], b[own_b], a[(own_a + 2) % 3]]
    else:
        return None
    if any(not p[3] > 0.0 for p in quad):
        return None
    outline = [((f32(p[0] / p[3]) + 1.0) * 0.5 * W, (1.0 - f32(p[1] / p[3])) * 0.5 * H) for p in quad]
    zs = [f32(p[2] / p[3]) for p in quad]
    turn = 0.0
    n = len(outline)
    for k in range(n):
        (ax, ay), (bx, by), (cx, cy) = outline[k], outline[(k + 1) % n], outline[(k + 2) % n]
        cross = (bx - ax) * (cy - by) - (by - ay) * (cx - bx)
        if cross == 0.0 or (turn != 0.0 and (cross > 0.0) != (turn > 0.0)):
            return None
        turn = cross
    cut = outline
    for axis, edge, sign in ((0, 0.0, 1.0), (0, W, -1.0), (1, 0.0, 1.0), (1, H, -1.0)):
        out = []
        for i in range(len(cut)):
            a, b = cut[i - 1], cut[i]
            da, db = (a[axis] - edge) * sign, (b[axis] - edge) * sign
            if (da >= 0.0) != (db >= 0.0):
                t = da / (da - db)
                p = [a[0] + t * (b[0] - a[0]), a[1] + t * (b[1] - a[1])]
                p[axis] = edge
                out.append(tuple(p))
            if db >= 0.0:
                out.append(b)
        cut = out
    covers = not culled and (not depth_test or (min(zs) > -1.0 and max(zs) < 1.0))
    return outline, cut, min(zs), max(zs), covers, bool(depth_test)


def run_hides(front, back, margin=1.0):
    """cover.h gxm_run_hides: run back (run_cover) draws no fragment run front, drawn before it in restore_alpha's walk, did not."""
    outline, _, _, z_max, covers, depth_test = front
    if not covers or (depth_test and not (back[5] and z_max < back[2] - 1e-5)):
        return False
    n = len(outline)
    for e in range(n):
        (ax, ay), (bx, by), (cx, cy) = outline[e], outline[(e + 1) % n], outline[(e + 2) % n]
        ex, ey = bx - ax, by - ay
        inward = 1.0 if ex * (cy - ay) - ey * (cx - ax) > 0.0 else -1.0
        length = math.hypot(ex, ey)
        if any((ex * (y - ay) - ey * (x - ax)) * inward < margin * length for x, y in back[1]):
            return False
    return True


def triangle_area(t):
    return abs((t[3] - t[0]) * (t[7] - t[1]) - (t[6] - t[0]) * (t[4] - t[1])) / 2


def cut_pairs(cap):
    """gxm.c clip_to_support: marks each stamp (alpha written alone, no test, no depth write, an estimated CLIP_MIN_PIXELS spared) and the
    layer after it (GS ALPHA 0x52, 0x54 or 0x58, the same triangles and depth test)."""
    def plain(d):
        if d.kind != IM2D or d.date or d.screen_uv is None or not 0 < len(d.corners) <= CLIP_TRIANGLES:
            return False
        mode, _, no_depth_write = alpha_test_main(d.test1, d.depthWrite, d.alpha_min, d.alpha_max)
        return mode == 0 and (no_depth_write or not d.depthWrite)
    for a, b in zip(cap.draws, cap.draws[1:]):
        if not (plain(a) and not a.mask_all and plain(b) and b.blend in (5, 6, 7) and a.target == b.target and a.depthTest == b.depthTest
                and sorted(sorted(t[i:i + 3] for i in (0, 3, 6)) for t in a.triangles)
                == sorted(sorted(t[i:i + 3] for i in (0, 3, 6)) for t in b.triangles)):
            continue
        b.after_stamp = True
        if not a.support or a.cut is not None:
            continue
        if sum(triangle_area(t) for t in a.triangles) * (1.0 - a.support[3]) < CLIP_MIN_PIXELS:
            continue
        poly = support_polygon(a.support, a.screen_uv, a.corners)
        if poly is None:
            continue
        a.cut, b.cut, a.cut_polygon = "stamp", "layer", poly
    depth_reads(cap)
    alpha_reads(cap)


def fuse_pairs(cap):
    """gxm.c fuse_pairs: a stamp and its layer drawn as one draw, the layer's program reading the stamp's alpha, when the layer writes every
    channel, no later draw reads its alpha before a rewrite, and both draws have the same primitive, indices and vertex positions."""
    for a, b in zip(cap.draws, cap.draws[1:]):
        a.fused = b.fused = False
    for a, b in zip(cap.draws, cap.draws[1:]):
        if b.after_stamp and b.alpha_rewritten and b.mask_all and a.im_order is not None and a.im_order[0] == b.im_order[0] \
                and a.im_order[1] == b.im_order[1] and all(a.im_order[2][k] == b.im_order[2][k] for k in a.im_order[1]):
            a.fused = b.fused = True
    fold_flashes(cap)
    fold_again(cap)


def one_colour_flash(cap, d):
    """gxm.c one_colour_flash."""
    w, h = size = cap.targets[d.target]
    return d.kind == IM2D and d.blend == 2 and d.mask_all and not (d.depthTest or d.depthWrite or d.date or d.fog or d.textured) and d.fix == 1.0 and \
        alpha_test_main(d.test1, d.depthWrite, d.alpha_min, d.alpha_max)[0] == 0 and d.seen is None and \
        len(set(map(tuple, d.strip_colours or d.im_list[3]))) == 1 and rect_pixels(d, size) == (0, 0, w, h)


def folding_layer(cap, n):
    """gxm.c fold_flashes: draw n is the layer of a fused pair kFlashSource can draw: it adds a texture times its stamp's alpha, untested."""
    d = cap.draws[n]
    return d.fused and d.after_stamp and d.blend == 7 and not d.depthTest and not d.fog and d.fix == 1.0 and d.textured


def join_flashes(cap):
    """gxm.c join_flashes: a flash with a later one of its target after nothing but fused pairs that add is left out, its colour added to that one's."""
    held = {}
    for n, d in enumerate(cap.draws):
        if d.kind == CLEAR and d.mask_none:
            continue
        if one_colour_flash(cap, d):
            if held.get(d.target) is not None:
                first = held[d.target]
                first.seen, first.seen_indices, first.seen_dropped = [], 0, len(first.triangles)
            held[d.target] = d
        elif not (d.fused and d.blend in (0, 7)):
            held[d.target] = None


def fold_flashes(cap):
    """gxm.c fold_flashes: a flash (one colour added over the whole target) right after a fused pair that adds a textured layer over every
    pixel of its stamp's support, or an uncut one over the whole target, is added by the pair's program there (kFlashSource), and drawn
    itself outside the support alone."""
    for d in cap.draws:
        d.folded = False
    join_flashes(cap)
    for n in range(len(cap.draws) - 2):
        stamp, layer, flash = cap.draws[n:n + 3]
        if not (folding_layer(cap, n + 1) and layer.target == flash.target and one_colour_flash(cap, flash)):
            continue
        w, h = size = cap.targets[flash.target]
        box = quad_pixels(layer, size)
        if box is None:
            continue
        if layer.cut != "layer":
            layer.folded = flash.folded = box == (0, 0, w, h)
            continue
        xs, ys = ([min(max(p[a], 0.0), size[a]) for p in stamp.cut_polygon] for a in (0, 1))
        if min(xs) >= box[0] and min(ys) >= box[1] and max(xs) <= box[2] and max(ys) <= box[3]:
            layer.folded = flash.folded = True


def fold_again(cap):
    """gxm.c fold_again: a rectangle, one draw of two triangles or two of one, blended over the target and then added again: `twice` on the
    draws that draw both passes (kTwiceSource), `again` on those left out."""
    for d in cap.draws:
        d.twice = d.again = False

    def layer(d, blend):
        return d.kind == IM2D and d.blend == blend and d.mask_all and not (d.date or d.fused or d.folded or d.cut or d.fog) and \
            alpha_test_main(d.test1, d.depthWrite, d.alpha_min, d.alpha_max)[0] == 0 and d.fix == 1.0 and d.seen is None and d.cells is None and \
            d.textured and (not d.depthWrite or alpha_test_main(d.test1, d.depthWrite, d.alpha_min, d.alpha_max)[2]) and d.im_order is not None

    def same(a, b):
        return (a.target, a.depthTest, a.texture, a.im_order, a.im_vertices) == (b.target, b.depthTest, b.texture, b.im_order, b.im_vertices)
    i = 0
    while i + 1 < len(cap.draws):
        first = cap.draws[i]
        i += 1
        if not (layer(first, 1)):
            continue
        triangles = len(triangle_corners(first.im_order[0], list(first.im_order[1])))
        count = 2 if triangles == 1 else 1
        over, again = cap.draws[i - 1:i - 1 + count], cap.draws[i - 1 + count:i - 1 + 2 * count]
        if len(again) != count or not all(layer(a, 1) and layer(b, 2) and same(a, b) and a.target == first.target for a, b in zip(over, again)):
            continue
        corners = [d.im_order[2][k] for d in over for t in triangle_corners(d.im_order[0], list(d.im_order[1])) for k in t]
        if len(corners) != 6:
            continue
        whole = Draw(IM2D, first.target)
        whole.im_order = (4, list(range(6)), corners)
        if quad_pixels(whole, cap.targets[first.target]) is None:
            continue
        for a, b in zip(over, again):
            a.twice = b.again = True
        i += 2 * count - 1


def corner_triangles(d, size):
    """gxm.c corner_triangles (cover.h gxm_corner_triangle): for an untested Im2D draw of one or two triangles with no depth test and no
    stencil cut, each triangle's (missing corner, its diagonal's ends) when every one has its vertices at or beyond three target corners;
    [] for any other draw."""
    if d.kind != IM2D or d.date or d.cut or d.depthTest or not 0 < len(d.triangles) <= 2 or \
            alpha_test_main(d.test1, d.depthWrite, d.alpha_min, d.alpha_max)[0] != 0:
        return []
    w, h = size
    out = []
    for t in d.triangles:
        at = {}
        for x, y in ((t[0], t[1]), (t[3], t[4]), (t[6], t[7])):
            if 0 < x < w or 0 < y < h:
                return []
            at[(x >= w) | (y >= h) << 1] = (x, y)
        if len(at) != 3:
            return []
        missing = ({0, 1, 2, 3} - set(at)).pop()
        out.append((missing, {at[missing ^ 1], at[missing ^ 2]}))
    return out


def rect_pixels(d, size):
    """gxm.c rect_pixels: quad_pixels of a draw corner_triangles would take; None for any other draw."""
    if d.kind != IM2D or d.date or d.cut or d.depthTest or alpha_test_main(d.test1, d.depthWrite, d.alpha_min, d.alpha_max)[0] != 0 \
            or d.im_order is None:
        return None
    return quad_pixels(d, size)


def quad_pixels(d, size):
    """gxm.c quad_pixels (cover.h gxm_rect_pixels): for an Im draw whose two triangles make an axis-aligned rectangle, sharing its diagonal
    vertex for vertex, the pixel box (x0, y0, x1, y1) of the pixels whose centres lie inside it by 1/64 of a pixel or more, cut to the
    target; None for any other draw."""
    prim, idx, pos = d.im_order
    corners = triangle_corners(prim, list(idx))
    if len(corners) != 2:
        return None
    p = [tuple(pos[k]) for t in corners for k in t]
    shared = [(a, b) for a in range(3) for b in range(3) if p[a] == p[3 + b]]
    if len(shared) != 2 or any(v[3] != 1.0 for v in p):
        return None
    w, h = size
    xy = [(f32(f32(f32(v[0] / v[3]) + 1.0) * 0.5 * w), f32(f32(1.0 - f32(v[1] / v[3])) * 0.5 * h)) for v in p]
    if len(set(xy[:3])) != 3 or len(set(xy[3:])) != 3:
        return None
    xs, ys = sorted(set(x for x, _ in xy)), sorted(set(y for _, y in xy))
    (a0, _), (a1, _) = shared
    if len(xs) != 2 or len(ys) != 2 or xy[a0][0] == xy[a1][0] or xy[a0][1] == xy[a1][1]:
        return None
    margin = 1.0 / 64.0

    def span(lo, hi, n):
        return max(0, min(n, math.ceil(lo - 0.5 + margin))), max(0, min(n, math.floor(hi - 0.5 - margin) + 1))
    (x0, x1), (y0, y1) = span(xs[0], xs[1], w), span(ys[0], ys[1], h)
    return (x0, y0, x1, y1) if x1 > x0 and y1 > y0 else None


def boxes_cover(boxes, of):
    """cover.h gxm_boxes_add: every pixel of box `of` lies in one of `boxes`."""
    if of[2] <= of[0] or of[3] <= of[1]:
        return False
    inside = sum(max(0, min(b[2], of[2]) - max(b[0], of[0])) * max(0, min(b[3], of[3]) - max(b[1], of[1])) for b in boxes)
    if inside < (of[2] - of[0]) * (of[3] - of[1]):
        return False
    xs = sorted({of[0], of[2]} | {c for b in boxes for c in (b[0], b[2]) if of[0] < c < of[2]})
    ys = sorted({of[1], of[3]} | {c for b in boxes for c in (b[1], b[3]) if of[1] < c < of[3]})
    if (len(xs) - 1) * (len(ys) - 1) > RECT_CELLS:
        return False
    return all(any(b[0] <= xs[i] and xs[i + 1] <= b[2] and b[1] <= ys[j] and ys[j + 1] <= b[3] for b in boxes)
               for i in range(len(xs) - 1) for j in range(len(ys) - 1))


# cover.h GXM_BOXES: the most rectangles kept since the last read; GXM_BOXES_CELLS: the most cells gxm_boxes_add checks
RECTS = 64
RECT_CELLS = 1024


def box_union(box, add):
    """gxm.c box_union: the box holding both (an empty one, x1 <= x0 or y1 <= y0, adds nothing)."""
    if add[2] <= add[0] or add[3] <= add[1]:
        return box
    if box[2] <= box[0] or box[3] <= box[1]:
        return add
    return (min(box[0], add[0]), min(box[1], add[1]), max(box[2], add[2]), max(box[3], add[3]))


def drop_unseen(d):
    """gxm.c drop_unseen: an Im triangle list whose alpha nothing reads, writing no depth, keeps only the triangles that can change a colour
    (d.seen; a strip or a fan is kept or left out whole): one whose three vertices have alpha 0 changes none under blends 1, 2 and 4, one whose three have colour 0 (fog off) none under
    2, 3, 4 and 9."""
    d.seen = None
    no_depth_write = alpha_test_main(d.test1, d.depthWrite, d.alpha_min, d.alpha_max)[2] if not d.date else 0
    if (d.depthWrite and not no_depth_write) or (d.date and d.kind != MESH) or d.cut:
        return
    by_alpha, by_colour = d.blend in (1, 2, 4), d.blend in (2, 3, 4, 9) and not d.fog
    if not by_alpha and not by_colour:
        return
    if d.kind == MESH:
        if by_alpha and d.alpha_max == 0.0:
            d.seen, d.seen_indices, d.seen_dropped = [], 0, len(d.triangles)
        return
    if d.strip_colours is not None:
        if (by_alpha and all(c[3] == 0.0 for c in d.strip_colours)) or (by_colour and all(c[k] == 0.0 for c in d.strip_colours for k in range(3))):
            d.seen, d.seen_indices, d.seen_dropped = [], 0, len(d.triangles)
        return
    if d.im_list is None:
        return
    idx, pos, tsize, cols = d.im_list
    kept = []
    d.seen_kept = set()
    for k in range(0, len(idx) - 2, 3):
        t = idx[k:k + 3]
        if (by_alpha and all(cols[v][3] == 0.0 for v in t)) or (by_colour and all(cols[v][c] == 0.0 for v in t for c in range(3))):
            continue
        kept += t
        d.seen_kept.add(k // 3)
    if len(kept) < len(idx) - len(idx) % 3:
        d.seen = triangles_from(4, kept, pos, tsize, d.cull)
        d.seen_indices = len(kept)
        d.seen_dropped = (len(idx) - len(idx) % 3 - len(kept)) // 3


DEPTH_SLACK = 1e-5 / 2  # gxm.c DEPTH_SLACK, in clip z; the triangles hold window depth, half of it
DEPTH_READS = 32


READS = 8
READS_GAP = 4096


def reads_add(boxes, box):
    """cover.h gxm_reads_add: the set of tile boxes with one more pixel box."""
    if box[2] <= box[0] or box[3] <= box[1]:
        return boxes
    area = lambda b: (b[2] - b[0]) * (b[3] - b[1])
    at = (box[0] // 32 * 32, box[1] // 32 * 32, -(-box[2] // 32) * 32, -(-box[3] // 32) * 32)
    boxes = list(boxes)
    while boxes:
        grown, k = min((area(box_union(at, b)) - area(at) - area(b), k) for k, b in enumerate(boxes))
        if grown > READS_GAP and len(boxes) < READS:
            break
        at = box_union(at, boxes[k])
        boxes[k] = boxes[-1]
        boxes.pop()
    return boxes + [at]


def depth_reads(cap):
    """gxm.c depth_reads: walking each target backwards, a draw that tests and writes depth at one depth z (an Im2D draw whose triangles
    are flat) drops its write when no later draw up to a depth clear tests a fragment farther than z on its pixels; a mesh or Im3D draw
    tests everywhere at any depth, an Im2D draw over its vertices' box, DEPTH_SLACK past its farthest vertex when it is not flat, and
    everywhere when DEPTH_READS boxes are kept already. A clear drops its write when no draw up to the next tests depth. A two-pass FB_ONLY test then cannot matter (alpha_test_main)."""
    farthest = {t: -math.inf for t in cap.targets}
    reads = []
    for d in reversed(cap.draws):
        if d.kind == CLEAR:
            if d.depthWrite:
                if farthest[d.target] == -math.inf and all(r[0] != d.target for r in reads):
                    d.depthWrite = 0
                farthest[d.target] = -math.inf
                reads = [r for r in reads if r[0] != d.target]
            continue
        if not (d.depthTest or d.date):
            continue
        if d.kind != IM2D:
            farthest[d.target] = math.inf
            continue
        zs = [t[k] for t in d.triangles for k in (2, 5, 8)]
        if not zs:
            continue
        xs, ys = ([t[k + a] for t in d.triangles for k in (0, 3, 6)] for a in (0, 1))
        near, far, box = min(zs), max(zs), (min(xs), min(ys), max(xs), max(ys))
        flat = near == far
        slack = [2.0 / 448.0 * n for n in cap.targets[d.target]]
        if d.depthTest and d.depthWrite and not d.date and flat and farthest[d.target] <= near and \
           all(f <= near or t != d.target or box[2] + slack[0] <= b[0] or b[2] + slack[0] <= box[0] or
               box[3] + slack[1] <= b[1] or b[3] + slack[1] <= box[1] for t, f, b in reads):
            d.depthWrite = 0
        if not flat:
            far += DEPTH_SLACK
        if far <= farthest[d.target]:
            continue
        if len(reads) < DEPTH_READS:
            reads.append((d.target, far, box))
        else:
            farthest[d.target] = far


def ray_fewer(hull, most, box):
    """raycut.h gxm_ray_fewer."""
    p = list(hull)
    while len(p) > most:
        best = None
        for k in range(len(p)):
            a, b, c, d = p[k - 1], p[k], p[(k + 1) % len(p)], p[(k + 2) % len(p)]
            ux, uy, vx, vy = b[0] - a[0], b[1] - a[1], c[0] - d[0], c[1] - d[1]
            det = ux * vy - uy * vx
            if abs(det) < 1e-6:
                continue
            s, t = ((c[0] - b[0]) * vy - (c[1] - b[1]) * vx) / det, ((c[0] - b[0]) * uy - (c[1] - b[1]) * ux) / det
            m = (b[0] + s * ux, b[1] + s * uy)
            if abs(m[1] - box[3]) < 1 / 1024:
                m = (m[0], box[3])
            if s < 0 or t < 0 or not (box[0] <= m[0] <= box[2] and box[1] <= m[1] <= box[3]):
                continue
            added = triangle_area(b + (0,) + m + (0,) + c + (0,))
            if best is None or added < best[0]:
                best = added, k, m
        if best is None:
            break
        p[best[1]] = best[2]
        del p[(best[1] + 1) % len(p)]
    return p


def ray_shape(data, r, rect, fades):
    """raycut.h gxm_ray_shape: (share of the rectangle, polygons in fractions of it), the second polygon the strip past the seam."""
    w, h = r.width, r.height
    depth = 8 if r.format == 0x25 else 4 if r.format == 0x45 else r.depth
    alpha = []
    for i in range(256 if depth == 8 else 16):
        a = data[r.palette + (((i & ~0x18) | ((i & 8) << 1) | ((i & 16) >> 1)) if depth == 8 else i) * 4 + 3]
        alpha.append(255 if a >= 128 else 2 * a)
    x0, y0, x1, y1 = rect[0] * w, int(rect[1] * h), rect[2] * w, int(rect[3] * h)
    seam, spans = y1 - 1, []

    def texel(x, y):
        at = r.pixels + y % h * r.stride
        return alpha[data[at + x % w] if depth == 8 else data[at + x % w // 2] >> 4 * (x % w % 2) & 15]
    for cy in range(y0 - 1, y1):
        dead = dead_alpha(min(cy - y0 + 1.5, y1 - y0) / (y1 - y0) if fades else 1.0)
        live = [x for x in range(math.floor(x0 - 0.5), math.ceil(x1 - 0.5) + 1) if max(texel(x, cy), texel(x, cy + 1)) > dead]
        if live:
            spans.append((max(x0, live[0] - 1), max(y0, cy), min(x1, live[-1] + 2), min(y1, cy + 2)))

    def outline(boxes, bottom):
        hull = convex_hull([p for b in boxes for p in ((b[0], b[1]), (b[2], b[1]), (b[0], min(b[3], bottom)), (b[2], min(b[3], bottom)))])
        return ray_fewer(hull, 6, (x0, y0, x1, bottom))

    def area(p):
        return sum(triangle_area(p[0] + (0,) + p[k] + (0,) + p[k + 1] + (0,)) for k in range(1, len(p) - 1))
    if not spans:
        return 0.0, []
    shape = [outline(spans, y1)]
    body, end = [b for b in spans if b[1] < seam], [b for b in spans if b[3] > seam]
    if body and end:
        hull = outline(body, seam)
        on = sorted(p[0] for p in hull if p[1] == seam)
        left, right = min([b[0] for b in end] + on), max([b[2] for b in end] + on)
        if len(hull) <= 6 and area(hull) + right - left < 0.98 * area(shape[0]):
            shape = [hull, [(left, y1), (right, y1)] + [(x, seam) for x in sorted({left, right, *on}, reverse=True)]]
    share = sum(map(area, shape)) / ((x1 - x0) * (y1 - y0)) if len(shape[0]) <= 6 else 1.0
    return share, [[((x - x0) / (x1 - x0), (y - y0) / (y1 - y0)) for x, y in p] for p in shape]


def cut_rays(cap, d):
    """gxm.c cut_rays: a mesh of light rays drawn through its texture's ray shapes (d.ray_cut). Its vertices, the Im program's in gxm.c, are
    priced as the mesh program's, the dearer of the two."""
    g, pos, r, material = d.ray_source or (None,) * 4
    if d.blend not in (1, 2, 4) or d.depthWrite or d.date or d.fog or d.cull or d.extra or not isinstance(r, Raster) or d.texture_opaque or \
            d.mesh_switches or not 2 <= len(d.tris) <= 128 or len(d.tris) % 2 or not g.prelitBytes or \
            alpha_test_main(d.test1, d.depthWrite, d.alpha_min, d.alpha_max)[0] or alpha_bands(cap.data, r) is None or \
            material is not None and struct.unpack_from("<6f", cap.data, material + 24) != (1, 0, 0, 1, 0, 0) or \
            any(o.kind == MESH and o.ray_source and o.ray_source[0] is g and o.depthWrite for o in cap.draws):
        return
    head = struct.unpack_from("<15I", g.data, g.positions - 92)
    if not head[7]:
        return
    uv = {v: struct.unpack_from("<2f", g.data, g.positions + head[5] + head[6] + 8 * v) for t in d.tris for v in t}
    place = {v: struct.unpack_from("<3f", g.data, g.positions + 12 * v) for v in uv}
    if not hasattr(r, "rays"):
        r.rays = {}
    out, walk, sides, fresh = [], [], set(), 0
    for a, b in zip(d.tris[::2], d.tris[1::2]):
        c = set(a) | set(b)
        us, vs = sorted({uv[v][0] for v in c}), sorted({uv[v][1] for v in c})
        at = {(us.index(uv[v][0]), vs.index(uv[v][1])): v for v in c}
        if len(c) != 4 or len(us) != 2 or len(vs) != 2 or len(at) != 4 or us[0] < 0 or vs[0] < 0 or us[1] > 1 or vs[1] > 1 or \
                any(v * r.height % 1 for v in vs) or any(uv[p][k] == uv[q][k] for p, q in [tuple(set(a) & set(b))] for k in (0, 1)):
            return
        o, u, v, f = (at[k] for k in ((0, 0), (1, 0), (0, 1), (1, 1)))
        colour = {k: g.data[g.prelit + 4 * k:g.prelit + 4 * k + 4] for k in c}
        off = sum(abs(place[o][k] - place[u][k] - place[v][k] + place[f][k]) for k in range(3))
        ring = {frozenset((place[p], place[q])) for p, q in ((o, u), (u, f), (f, v), (v, o))}
        if off > sum(abs(place[o][k] - place[f][k]) for k in range(3)) / 65536 or colour[o] != colour[u] or colour[v] != colour[f]:
            return
        fades = colour[o][3] == 0
        if fades and colour[v][3] == 0:
            continue
        if ring & sides:
            return
        sides |= ring
        key = (us[0], vs[0], us[1], vs[1]), fades
        if key not in r.rays:
            if len(r.rays) == 4:
                return
            r.rays[key] = ray_shape(cap.data, r, *key)
        share, shape = r.rays[key]
        if share > 0.9:
            return
        points = {}
        for polygon in shape:
            ids = [points.setdefault(p, len(points)) for p in polygon]
            where = [tuple(pos[o][k] + s * (pos[u][k] - pos[o][k]) + t * (pos[v][k] - pos[o][k]) for k in range(4)) for s, t in polygon]
            for k in range(1, len(polygon) - 1):
                out += triangles_from(4, (0, k, k + 1), where, cap.targets[d.target], 0)
                walk.append((fresh + ids[0], fresh + ids[k], fresh + ids[k + 1]))
        fresh += len(points)
    d.ray_cut = (out, walk)


QUAD_BANDS = 8  # quadcut.h GXM_QUAD_BANDS
QUAD_MAX_SHARE = 0.9  # quadcut.h GXM_QUAD_MAX_SHARE
QUAD_PIXEL_NS, QUAD_VERTEX_NS = 1.9, 100.0  # quadcut.h: a pixel left out against a vertex added


BAND_PIXELS, BAND_CUTS = 174.0, 7  # quadcut.h GXM_BAND_PIXELS, GXM_BAND_CUTS


def fewer_bands(bands, most):
    """quadcut.h gxm_quad_fewer: neighbours joined at the least added area until at most `most` are left."""
    own = list(bands)
    size = lambda b: (b[2] - b[0]) * (b[3] - b[1])
    both = lambda a, b: (min(a[0], b[0]), a[1], max(a[2], b[2]), b[3])
    while len(own) > most:
        k = min(range(len(own) - 1), key=lambda k: size(both(own[k], own[k + 1])) - size(own[k]) - size(own[k + 1]))
        own[k:k + 2] = [both(own[k], own[k + 1])]
    return own


BAND_CUTS_OF = {}


def band_cut(bands, pixels):
    """quadcut.h gxm_band_cut: a sprite's bands as they are, or joined to half as many, a quarter and so on, whichever costs its pixels and
    the render thread least."""
    if not bands:
        return bands
    cuts = BAND_CUTS_OF.get(tuple(bands))
    if cuts is None:
        cuts = [list(bands)]
        while len(cuts[-1]) > 1 and len(cuts) < BAND_CUTS:
            cuts.append(fewer_bands(cuts[-1], len(cuts[-1]) // 2))
        BAND_CUTS_OF[tuple(bands)] = cuts
    return min(cuts, key=lambda c: sum((b[2] - b[0]) * (b[3] - b[1]) for b in c) * pixels + len(c) * BAND_PIXELS)


def quad_shape(bands, rect):
    """quadcut.h gxm_quad_shape: the texture's alpha bands inside the rectangle, joined two and two at the least added area while more than
    QUAD_BANDS, as a mesh without cracks: (share of the rectangle, points in fractions of it, triangles)."""
    u0, v0, u1, v1 = rect
    own = [(max(b[0], u0), max(b[1], v0), min(b[2], u1), min(b[3], v1)) for b in bands]
    own = fewer_bands([b for b in own if b[0] < b[2] and b[1] < b[3]], QUAD_BANDS)
    size = lambda b: (b[2] - b[0]) * (b[3] - b[1])
    share = sum(map(size, own)) / size(rect)
    points, triangles = {}, []
    ends = lambda y: {x for b in own if y in (b[1], b[3]) for x in (b[0], b[2])}
    for b in own:
        top, bottom = ([points.setdefault((x, y), len(points)) for x in sorted(ends(y)) if b[0] <= x <= b[2]] for y in (b[1], b[3]))
        i = j = 0
        at = list(points)
        while i < len(top) - 1 or j < len(bottom) - 1:
            if j == len(bottom) - 1 or (i < len(top) - 1 and at[top[i + 1]][0] <= at[bottom[j + 1]][0]):
                triangles.append((top[i], top[i + 1], bottom[j]))
                i += 1
            else:
                triangles.append((bottom[j], top[i], bottom[j + 1]))
                j += 1
    return share, [((x - u0) / (u1 - u0), (y - v0) / (v1 - v0)) for x, y in points], triangles


def cut_quad(cap, d):
    """gxm.c cut_quad: a geometry of one textured quad, blended by As, drawn through the part of it whose texels have any alpha (d.quad_cut)."""
    g, pos, r, material = d.ray_source or (None,) * 4
    if d.ray_cut or d.blend not in (1, 2, 4) or d.depthWrite or d.date or d.extra or d.dual or not isinstance(r, Raster) or d.texture_opaque or \
            d.skinned or g.boneCount or g.triangleCount != 2 or len(d.tris) != 2 or not g.uvs or \
            alpha_test_main(d.test1, d.depthWrite, d.alpha_min, d.alpha_max)[0] or \
            material is not None and struct.unpack_from("<6f", cap.data, material + 24) != (1, 0, 0, 1, 0, 0) or \
            d.depthTest and any(o.kind == MESH and o.ray_source and o.ray_source[0] is g and o.depthWrite for o in cap.draws):
        return
    a, b = d.tris
    c = sorted(set(a) | set(b))
    uv = {v: struct.unpack_from("<2f", g.data, g.uvs + 8 * v) for v in c}
    us, vs = sorted({uv[v][0] for v in c}), sorted({uv[v][1] for v in c})
    if len(c) != 4 or len(us) != 2 or len(vs) != 2 or len(set(uv.values())) != 4 or us[0] < 0 or vs[0] < 0 or us[1] > 1 or vs[1] > 1 or \
            any(uv[p][k] == uv[q][k] for p, q in [tuple(set(a) & set(b))] for k in (0, 1)):
        return
    at = {uv[v]: v for v in c}
    corner = [at[us[k & 1], vs[k >> 1]] for k in range(4)]
    place = [struct.unpack_from("<3f", g.data, g.positions + 12 * v) for v in corner]
    if sum(abs(place[0][k] - place[1][k] - place[2][k] + place[3][k]) for k in range(3)) > sum(abs(place[0][k] - place[3][k]) for k in range(3)) / 65536 or \
            g.prelitBytes and len({g.data[g.prelit + 4 * v:g.prelit + 4 * v + 4] for v in c}) != 1 or \
            g.normals and len({g.data[g.normals + 12 * v:g.normals + 12 * v + 12] for v in c}) != 1:
        return
    bands = alpha_bands(cap.data, r)
    if bands is None:
        return
    if not hasattr(r, "quads"):
        r.quads = {}
    rect = us[0], vs[0], us[1], vs[1]
    if rect not in r.quads:
        r.quads[rect] = quad_shape(bands[2], rect)
    share, points, triangles = r.quads[rect]
    q = [pos[v] for v in corner]
    if not triangles or share > QUAD_MAX_SHARE or any(p[3] <= 0.0 for p in q) or d.fog and not all(d.fog_span[0] <= p[3] <= d.fog_span[1] for p in q):
        return
    w, h = cap.targets[d.target]
    s = [(p[0] / p[3] * w / 2, p[1] / p[3] * h / 2) for p in q]
    area = abs((s[3][0] - s[0][0]) * (s[2][1] - s[1][1]) - (s[3][1] - s[0][1]) * (s[2][0] - s[1][0])) / 2
    seen = [max(min(max(p[k] for p in s), half) - max(min(p[k] for p in s), -half), 0.0) for k, half in enumerate((w / 2, h / 2))]
    if min(area, seen[0] * seen[1]) * (1.0 - share) * QUAD_PIXEL_NS < len(points) * QUAD_VERTEX_NS:
        return
    where = [tuple(q[0][k] + s_ * (q[1][k] - q[0][k]) + t_ * (q[2][k] - q[0][k]) for k in range(4)) for s_, t_ in points]
    turn = lambda t: (t[1][0] - t[0][0]) * (t[2][1] - t[0][1]) - (t[1][1] - t[0][1]) * (t[2][0] - t[0][0])
    if turn([uv[v] for v in a]) * turn([points[v] for v in triangles[0]] if triangles else [uv[v] for v in a]) < 0:
        triangles = [(x, z, y) for x, y, z in triangles]
    d.quad_cut = triangles_from(4, [v for t in triangles for v in t], where, (w, h), d.cull), triangles


def map_box(triangles, size):
    """gxm.c map_box, mapbox.h gxm_map_box: the box of whole tiles that holds every pixel of the triangles with UV in 0..1."""
    box = [size[0], size[1], 0, 0]
    for points in triangles:
        for axis, sign in ((0, 1), (0, -1), (1, 1), (1, -1)):
            edge, out = 0.0 if sign > 0 else 1.0, []
            for k, b in enumerate(points):
                a = points[k - 1]
                da, db = (a[4 + axis] - edge) * sign, (b[4 + axis] - edge) * sign
                if (da >= 0) != (db >= 0):
                    t = da / (da - db)
                    out.append([x + t * (y - x) for x, y in zip(a, b)])
                    out[-1][4 + axis] = edge
                if db >= 0:
                    out.append(b)
            points = out
        for p in points:
            if not p[3] > 1e-3:
                return (0, 0) + tuple(size)
            for k, at in enumerate(((p[0] / p[3] + 1.0) * 0.5 * size[0], (1.0 - p[1] / p[3]) * 0.5 * size[1])):
                lo, hi = (int(min(max(v, 0.0), size[k])) for v in (math.floor(at) - 1.0, math.ceil(at) + 1.0))
                box[k] = min(box[k], lo & ~31)
                box[k + 2] = max(box[k + 2], (hi + 31) & ~31)
    return tuple(box)


def quad_rewrites(d, size, box):
    """gxm.c quad_rewrites and cover.h gxm_quad_holds: a quad turned any way, a layer cut to its stamp's support too, writes alpha at every
    pixel of the box, which lies a pixel or more inside its four edges."""
    if d.kind != IM2D or box[2] <= box[0] or box[3] <= box[1] or d.date or d.cut == "stamp" or d.depthTest or not (d.mask_all or d.mask_alpha) or \
            alpha_test_main(d.test1, d.depthWrite, d.alpha_min, d.alpha_max)[0] != 0:
        return False
    prim, idx, pos = d.im_order
    corners = triangle_corners(prim, idx) if prim != 1 else []
    if len(corners) != 2 or any(not pos[k][3] > 0.0 for t in corners for k in t):
        return False
    first, second = ([pos[k] for k in t] for t in corners)
    alone, other = [p for p in first if p not in second], [p for p in second if p not in first]
    if len(alone) != 1 or len(other) != 1:
        return False
    at = first.index(alone[0])
    quad = [((p[0] / p[3] + 1.0) * 0.5 * size[0], (1.0 - p[1] / p[3]) * 0.5 * size[1])
            for p in (alone[0], first[(at + 1) % 3], other[0], first[(at + 2) % 3])]
    turn = (quad[1][0] - quad[0][0]) * (quad[3][1] - quad[0][1]) - (quad[3][0] - quad[0][0]) * (quad[1][1] - quad[0][1])
    side = 1.0 if turn > 0.0 else -1.0
    for e in range(4):
        (ax, ay), (bx, by) = quad[e], quad[(e + 1) % 4]
        margin = abs(bx - ax) + abs(by - ay)
        if margin == 0.0 or any(side * ((bx - ax) * (y - ay) - (by - ay) * (x - ax)) < margin for x in (box[0], box[2]) for y in (box[1], box[3])):
            return False
    return True


def overlap(a, b):
    return max(a[0], b[0]), max(a[1], b[1]), min(a[2], b[2]), min(a[3], b[3])


def known_alphas(cap):
    """gxm.c known_alphas: what each DATE run's draws know of the alpha before the run: Draw.alpha_stain, the box outside which every pixel of the
    run's box holds alpha 1 (empty: all do), None when that is not known, or not of enough pixels to be worth a draw (full_parts)."""
    state = {}  # target -> [full, stain, the stain of the run going on, or False]
    for n, d in enumerate(cap.draws):
        full, stain, run = state.get(d.target, (None, None, False))
        d.alpha_stain = None
        if d.date and run is False:
            box = run_box(cap, n)
            run = (stain or (0, 0, 0, 0)) if box is not None and full_parts(full, stain, box)[0] else None
        elif not d.date:
            run = False
        if d.date:
            d.alpha_stain = run
        state[d.target] = full_after(cap, d, full, stain) + (run,)


def alpha_reads(cap):
    """gxm.c alpha_reads: walking each target backwards from its end (a camera-texture target's alpha still to be read whole, the frame's not), the pixel box
    whose alpha some later draw reads before a rewrite: a colour clear, two corner triangles missing opposite corners on one diagonal, or
    rectangles drawn since the last read that together hold the box (rect_pixels, boxes_cover), rewrite it all; a DATE draw, or an Im draw
    blended by Ad other than a stamp's layer, reads its box; a mesh draw blended by Ad the whole target. A draw
    writing alpha alone that no stamp's layer reads gets it as tile boxes (alpha_read, reads_add); a stamp's layer learns whether it is empty (alpha_rewritten):
    a cut layer then leaves out its alpha redraw."""
    known_alphas(cap)
    ahead = {t: [(0, 0) + size, {}, [], reads_add([], (0, 0) + size)] if t != 0 else [(0, 0, 0, 0), {}, [], []] for t, size in cap.targets.items()}
    before_run = {}  # gxm.c alpha_reads beforeRun: a DATE run reads its own draws' alpha whole, and of what was before it the unknown part
    for n in range(len(cap.draws) - 1, -1, -1):
        d = cap.draws[n]
        if not d.date and d.target in before_run:
            ahead[d.target] = before_run.pop(d.target)
        a = ahead[d.target]
        w, h = cap.targets[d.target]
        empty = a[0][2] <= a[0][0] or a[0][3] <= a[0][1]
        if d.after_stamp:
            d.alpha_rewritten = empty
        stamp = n + 1 < len(cap.draws) and cap.draws[n + 1].after_stamp
        d.seen = d.ray_cut = d.quad_cut = None
        if d.changes_nothing:
            d.seen, d.seen_indices, d.seen_dropped = [], 0, len(d.triangles)
        elif empty:
            drop_unseen(d)
            if d.kind == MESH and d.seen is None:
                cut_rays(cap, d)
                cut_quad(cap, d)
        d.cells = d.cut_cells
        d.joined = d.cut_joined
        d.cell_runs = d.cut_runs
        if d.cut_cells is not None and d.seen is not None and d.seen_indices:
            # gxm.c alpha_reads: keep_seen_runs, the runs drop_unseen left out whole left out
            kept = [k for k, (a, b) in enumerate(d.cut_runs) if any(t in d.seen_kept for t in range(a, b))]
            d.cells = [d.cut_cells[k] for k in kept]
            d.joined = [d.cut_joined[k] for k in kept]
            d.cell_runs = [d.cut_runs[k] for k in kept]
            d.seen = None
        if d.kind == IM2D and d.cells is not None and not empty:
            # gxm.c alpha_reads: an Im2D draw whose alpha a later draw reads is drawn uncut
            d.cells = None
        d.restore = d.cells is not None and not empty
        d.alpha_unread = empty
        d.map_box = map_box(d.map, (w, h)) if d.map and empty else None
        mode, _, no_depth_write = alpha_test_main(d.test1, d.depthWrite, d.alpha_min, d.alpha_max) if d.kind != CLEAR else (0, 0, 0)
        d.alpha_read = None
        if d.kind == IM2D and d.mask_alpha and mode == 0 and (no_depth_write or not d.depthWrite) and not d.date \
                and not d.cut and not stamp:
            d.alpha_read = a[3]
        rewrites = d.kind == CLEAR and d.mask_all
        for missing, ends in corner_triangles(d, (w, h)):
            if rewrites:
                break
            rewrites = a[1].get(missing ^ 3) == ends
            a[1][missing] = ends
        rewrites = rewrites or quad_rewrites(d, (w, h), a[0])
        rect = None if rewrites else rect_pixels(d, (w, h))
        if rect is not None and len(a[2]) < RECTS:
            a[2].append(rect)
            rewrites = boxes_cover(a[2], a[0])
        if rewrites:
            a[0], a[1], a[2], a[3] = (0, 0, 0, 0), {}, [], []
        if d.date and d.seen == []:
            continue
        if d.date or (d.box is not None and d.blend in (5, 6, 7, 12) and not d.after_stamp):
            if d.date:
                b = before_run.setdefault(d.target, [a[0], dict(a[1]), list(a[2]), list(a[3])])
                box = d.box if d.alpha_stain is None else overlap(d.box, d.alpha_stain)
                if box[2] > box[0] and box[3] > box[1]:
                    b[0], b[1], b[2], b[3] = box_union(b[0], box), {}, [], reads_add(b[3], box)
            if d.box[2] <= d.box[0] or d.box[3] <= d.box[1]:
                continue
            a[0], a[3] = box_union(a[0], d.box), reads_add(a[3], d.box)
        elif d.blend in (5, 6, 7, 12) and not d.after_stamp:
            a[0], a[3] = (0, 0, w, h), reads_add(a[3], (0, 0, w, h))
        else:
            continue
        a[1], a[2] = {}, []


def split_by_polygon(triangles, poly):
    """The parts of screen triangles inside and outside a convex polygon (either winding), as triangle lists."""
    side = 1.0 if sum(poly[k][0] * poly[(k + 1) % len(poly)][1] - poly[(k + 1) % len(poly)][0] * poly[k][1] for k in range(len(poly))) > 0 else -1.0

    def clip(points, a, b, keep):
        out = []
        for k in range(len(points)):
            p, q = points[k], points[(k + 1) % len(points)]
            sp = side * ((b[0] - a[0]) * (p[1] - a[1]) - (b[1] - a[1]) * (p[0] - a[0])) * keep
            sq = side * ((b[0] - a[0]) * (q[1] - a[1]) - (b[1] - a[1]) * (q[0] - a[0])) * keep
            if sp >= 0:
                out.append(p)
            if (sp >= 0) != (sq >= 0):
                t = sp / (sp - sq)
                out.append(tuple(p[i] + t * (q[i] - p[i]) for i in range(3)))
        return out

    def fan(points):
        return [points[0] + points[k] + points[k + 1] for k in range(1, len(points) - 1)]
    inside, outside = [], []
    for t in triangles:
        rest = [t[0:3], t[3:6], t[6:9]]
        for k in range(len(poly)):
            a, b = poly[k], poly[(k + 1) % len(poly)]
            piece = clip(rest, a, b, -1.0)
            if len(piece) >= 3:
                outside += fan(piece)
            rest = clip(rest, a, b, 1.0)
            if len(rest) < 3:
                break
        if len(rest) >= 3:
            inside += fan(rest)
    return inside, outside


def with_triangles(d, triangles, label=None):
    c = Draw(d.kind, d.target)
    c.__dict__.update(vars(d))
    c.triangles = triangles
    if label:
        c.label = label
    return c


# ---- How a build draws the capture -------------------------------------------------------------------------------------------------------

class Pass:
    """One sceGxmDraw: a draw's first or second alpha-test half, a clear, a stencil seed. Program "none" is the fragment program disabled:
    the ISP writes depth, nothing is shaded, and the fragment deferred under it stays deferred (it writes no colour to hide it)."""
    __slots__ = ("draw", "program", "features", "blend", "depthTest", "depthWrite", "opaque", "second", "rasterised", "shaded", "instructions",
                 "once", "under", "batch")

    def __init__(self, draw, program, blend, depth_test, depth_write, second=False, features=None, once=None):
        self.draw, self.program, self.blend, self.depthTest, self.depthWrite, self.second = draw, program, blend, depth_test, depth_write, second
        self.features = features  # program "fp": gxm.c fragment_source's variant, (textured, discard, fog, fix)
        discards_or_reads = program in ("uber", "seed") or (features is not None and features[1])
        self.opaque = not discards_or_reads and blend == 0 and (draw.mask_all or draw.mask_none)
        self.rasterised = self.shaded = 0.0
        self.instructions = 0  # mesh: the primary instructions of its vertex program
        self.once = once  # gxm.c restore_alpha: a dict the passes of one restore share; a sample is shaded by the first of them to reach it
        self.under = None  # gxm.c draw_haze: the haze composite's depth; a sample whose depth is at or past it is left out (the stencil)
        self.batch = None  # a fused haze group's pair's state (gxm.c same_fused_state); a pass with the state of the pass before joins its sceGxmDraw


def joined_clear(before, clear):
    """gxm.c add_clear: a clear following a clear of the same pass joins it."""
    d = Draw(CLEAR, before.target)
    for k, v in vars(before).items():
        setattr(d, k, v)
    d.depthWrite = before.depthWrite or clear.depthWrite
    d.mask_all = before.mask_all or clear.mask_all
    d.mask_none = not d.mask_all
    return d


def nearest_shows(d):
    """gxm.c nearest_shows: each pixel keeps the draw's nearest fragment, so only faces at one depth show the triangle order. An RpMatFX pass right
    after its base: when the base is such a draw and discards nothing, each pixel holds the depth of the base's nearest triangle there, so only
    that triangle passes again."""
    if d.kind != MESH or d.date:
        return False
    if d.extra is not None:
        return nearest_shows(d.base) and alpha_test_main(d.base.test1, d.base.depthWrite, d.base.alpha_min, d.base.alpha_max)[0] == 0
    mode, _, no_depth_write = alpha_test_main(d.test1, d.depthWrite, d.alpha_min, d.alpha_max)
    opaque = d.blend == 0 or d.blend == 1 and d.alpha_min >= 1.0
    return opaque and bool(d.depthTest) and bool(d.depthWrite) and not no_depth_write and mode != 1


def dual_joins(base, p):
    """gxm.c add_mesh: the dual pass blended (SRCALPHA over INVSRCALPHA or ONE) on a rigid, opaque, untested base is drawn by the base's program."""
    return (p.extra == "dual" and base.kind == MESH and not base.skinned and base.mask_all and base.textured and p.textured and
            nearest_shows(base) and alpha_test_main(base.test1, base.depthWrite, base.alpha_min, base.alpha_max)[0] == 0)


def adds_in_any_order(d):
    """indices.h gxm_adds_in_any_order, for the environment pass."""
    return d.extra == "env" and d.recorded_blend == 3 and not d.depthWrite and d.extra_alpha >= 1.0


def flat_shadow(d):
    """gxm.c flat_shadow: a DATE draw whose fragments all have one colour, so the first at a pixel is as good as any."""
    return d.date and d.extra is None and not d.depthWrite and not d.fog and d.texture_opaque and d.one_black


def tipsify(tris, k=VERTEX_CACHE):
    """indices.h gxm_tipsify: the same triangles in an order a FIFO post-transform cache of k vertices reuses (Sander, Nehab and Barczak, "Fast
    Triangle Reordering for Vertex Locality and Reduced Overdraw", 2007)."""
    n = len(tris)
    adj = collections.defaultdict(list)
    for j, t in enumerate(tris):
        for v in t:
            adj[v].append(j)
    live = {v: len(a) for v, a in adj.items()}
    stamp = dict.fromkeys(adj, 0)
    emitted = [False] * n
    dead, out = [], []
    s, cursor = k + 1, 0
    f = tris[0][0] if n else -1
    while f >= 0:
        first = len(dead)
        for j in adj[f]:
            if emitted[j]:
                continue
            out.append(tris[j])
            for v in tris[j]:
                dead.append(v)
                live[v] -= 1
                if s - stamp[v] > k:
                    stamp[v] = s
                    s += 1
            emitted[j] = True
        f, priority = -1, -1
        for v in dead[first:]:
            if live[v] > 0:
                p = s - stamp[v] if s - stamp[v] + 2 * live[v] <= k else 0
                if p > priority:
                    f, priority = v, p
        while f < 0 and dead:
            v = dead.pop()
            if live[v] > 0:
                f = v
        if f < 0:
            while cursor < n and emitted[cursor]:
                cursor += 1
            f = tris[cursor][0] if cursor < n else -1
    return out


def walk_buckets(cap, as_of, entry=False):
    """Each mesh draw's triangles in the order the GPU walks them (Draw.walk). At main, gxm.c bucket_indices: a draw whose order cannot show
    (flat_shadow, adds_in_any_order) walks its bucket reordered (tipsify), its solid triangles first when it has others too; any other draw
    walks the recorded order. entry: before any bucket is reordered (indices.h gxm_reorder), as an area's first frame walks them."""
    reordered = {}
    for d in cap.draws:
        if d.kind != MESH or d.tris is None:
            continue
        d.walk = d.tris
        if as_of != "main" or not (flat_shadow(d) or adds_in_any_order(d)):
            continue
        if id(d.tris) not in reordered:
            solid, others = d.mixed or (d.tris, [])
            reordered[id(d.tris)] = (solid if entry else tipsify(solid)) + others
        d.walk = reordered[id(d.tris)]


# ---- A two-pass test by triangle (testpair.h, gxm.c test_pairs) ------------------------------------------------------------------------------

IM_ALPHA_MAX_INDICES = 64  # gxm.c: an Im draw of more has 1 for its largest vertex alpha
PAIR_TRIANGLES = 256
PAIR_GROUPS = 48
PAIR_DRAW_PIXELS = 2048.0
PAIR_FLAT = 1e-5
PAIR_TESTED, PAIR_PASSES, PAIR_FAILS, PAIR_APART, PAIR_BOTH = range(5)


def texel_alphas(data, r):
    """gxm.c alpha_plane: (width, rows of doubled texel alphas) of a P8 or P4 raster with alpha facts, else None."""
    if not hasattr(r, "texel_alphas"):
        r.texel_alphas = None
        depth = 8 if r.format == 0x25 else 4 if r.format == 0x45 else r.depth
        if r.has_texture and not r.target and not r.frame and depth in (4, 8) and r.width % 16 == 0:
            alpha = []
            for i in range(256 if depth == 8 else 16):
                src = ((i & ~0x18) | ((i & 8) << 1) | ((i & 16) >> 1)) if depth == 8 else i
                alpha.append(min(255, 2 * data[r.palette + src * 4 + 3]) if data[r.palette + src * 4 + 3] < 128 else 255)
            table = bytes(alpha) if depth == 8 else None
            rows = []
            for y in range(r.height):
                row = data[r.pixels + y * r.stride:r.pixels + y * r.stride + (r.width if depth == 8 else r.width // 2)]
                rows.append(bytes(row).translate(table) if table else bytes(alpha[k] for b in row for k in (b & 15, b >> 4)))
            r.texel_alphas = rows
    return r.texel_alphas


def pair_texels(rows, corners):
    """testpair.h gxm_pair_texels."""
    spans = []
    for k, size in ((0, len(rows[0])), (1, len(rows))):
        lo, hi = min(c[k] for c in corners) * size, max(c[k] for c in corners) * size
        first, last = 0, size - 1
        if -1e6 < lo and hi < 1e6 and hi - lo <= size:
            a, b = math.floor(lo - 0.5625), math.floor(hi - 0.4375) + 1
            if b - a + 1 < size:
                first, last = a % size, a % size + b - a
        spans.append((first, last + 1))
    (x0, x1), (y0, y1) = spans
    least, most = 255, 0
    for y in range(y0, y1):
        row = rows[y % len(rows)]
        part = (row + row)[x0:x1]
        least, most = min(least, min(part)), max(most, max(part))
        if least == 0 and most == 255:
            break
    return least, most


def pair_apart(a, b, normal, flat):
    """testpair.h gxm_pair_apart."""
    for t, o in ((a, b), (b, a)):
        for k in range(3):
            p, q, r = t[k], t[(k + 1) % 3], t[(k + 2) % 3]
            d = [q[c] - p[c] for c in range(3)]
            n = (d[1] * normal[2] - d[2] * normal[1], d[2] * normal[0] - d[0] * normal[2], d[0] * normal[1] - d[1] * normal[0])
            length = math.sqrt(sum(c * c for c in n))
            if length == 0.0:
                return False
            sign = 1.0 if sum(n[c] * (r[c] - p[c]) for c in range(3)) > 0.0 else -1.0
            if all(sign * sum(n[c] * (v[c] - p[c]) for c in range(3)) <= flat * length for v in o):
                return True
    return False


def pair_hides(tris, pos):
    """testpair.h gxm_pair_hides: (planes, per later triangle its four facts as bit masks of earlier ones), or None."""
    if not 0 < len(tris) <= PAIR_TRIANGLES:
        return None
    used = [pos[v] for t in tris for v in t]
    flat = max(max(p[c] for p in used) - min(p[c] for p in used) for c in range(3)) * PAIR_FLAT
    planes = []
    for t in tris:
        a, b, c = (pos[v] for v in t)
        u, v = [b[k] - a[k] for k in range(3)], [c[k] - a[k] for k in range(3)]
        n = (u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0])
        length = math.sqrt(sum(k * k for k in n))
        n = tuple(k / length for k in n) if length else (0.0, 0.0, 0.0)
        planes.append(n + (-sum(n[k] * a[k] for k in range(3)),))
    clear = []
    for l, tl in enumerate(tris):
        later, (lx, ly, lz, lw) = [pos[v] for v in tl], planes[l]
        facts = [0, 0, 0, 0]
        for e in range(l):
            (nx, ny, nz, nw), earlier = planes[e], [pos[v] for v in tris[e]]
            off = [nx * p[0] + ny * p[1] + nz * p[2] + nw for p in later]
            back = [lx * p[0] + ly * p[1] + lz * p[2] + lw for p in earlier]
            has = (min(off) >= -flat, max(off) <= flat, max(back) <= flat, min(back) >= -flat)
            if (has[0] and has[1] or has[2] and has[3]) and not pair_apart(earlier, later, planes[e], flat):
                continue
            for f in range(4):
                facts[f] |= has[f] << e
        clear.append(facts)
    return planes, clear


def pair_eye(clip):
    """testpair.h gxm_pair_eye: (eye, turn) of geometry-to-clip rows, or None."""
    x, y, w = clip[0], clip[1], clip[3]

    def cross(a, b):
        return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])
    yw, wx, xy = cross(y, w), cross(w, x), cross(x, y)
    det = sum(x[c] * yw[c] for c in range(3))
    if not abs(det) > 1e-4 * math.sqrt(sum(c * c for c in x[:3]) * sum(c * c for c in y[:3]) * sum(c * c for c in w[:3])):
        return None
    return [-(x[3] * yw[c] + y[3] * wx[c] + w[3] * xy[c]) / det for c in range(3)], 1 if det < 0.0 else -1


def pair_groups(hides, kinds, eye, turn, drawn):
    """testpair.h gxm_pair_groups: [first, end, kind] of each group, or None when more than PAIR_GROUPS."""
    groups, front, writes, is_open = [], 0, 0, True
    for t, own in enumerate(kinds):
        seen, in_front, hidden = True, False, 0
        if hides:
            n = hides[0][t]
            in_front = n[0] * eye[0] + n[1] * eye[1] + n[2] * eye[2] + n[3] > 0.0
            front |= in_front << t
            seen = any(n[:3]) and (drawn == 0 or (turn if in_front else -turn) == drawn)
            if seen and groups:
                facts = hides[1][t]
                hidden = writes & ~(front & facts[0] | ~front & facts[1] | facts[2 if in_front else 3])
        g = groups[-1] if groups else None
        joins = g is not None and (not seen or g[2] == own or g[2] == PAIR_BOTH + own or bool(hides) and is_open and not hidden)
        is_open = is_open and not hidden
        if not joins:
            if len(groups) == PAIR_GROUPS:
                return None
            g = [t, t, (PAIR_APART if hides else PAIR_BOTH) if own == PAIR_TESTED else own]
            groups.append(g)
            writes, is_open = 0, True
        if seen and hides and own != g[2]:
            g[2] = PAIR_APART
        g[1] = t + 1
        if seen and hides and own != PAIR_FAILS:
            writes |= 1 << t
    return groups


def pair_worth(cap, d, groups, kinds):
    """testpair.h gxm_pair_worth."""
    draws = sum(2 if kind == PAIR_BOTH else 1 + len({PAIR_PASSES, PAIR_TESTED} & set(kinds[first:end])) if kind == PAIR_APART else 1
                for first, end, kind in groups)
    projected, (w, h) = d.ray_source[1], cap.targets[d.target]
    area = 0.0
    for first, end, kind in groups:
        for t in d.tris[first:end] if draws > 2 and kind != PAIR_BOTH else ():
            v = [projected[k] for k in t]
            if any(p[3] <= 0.0 or p[2] < -p[3] for p in v):
                continue
            x, y = [(p[0] / p[3] + 1.0) * 0.5 * w for p in v], [(1.0 - p[1] / p[3]) * 0.5 * h for p in v]
            box = max(min(max(x), w) - max(min(x), 0.0), 0.0) * max(min(max(y), h) - max(min(y), 0.0), 0.0)
            area += min(box, 0.5 * abs((x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0])))
    return area >= (draws - 2) * PAIR_DRAW_PIXELS


def split_pair(cap, d):
    """gxm.c test_pairs: (groups, each triangle's class) of a two-pass mesh draw, or None: its two halves whole."""
    if d.kind != MESH or d.date or d.pair_source is None or d.extra is not None or d.ray_cut or not (d.depthTest and d.depthWrite) or \
            d.test1 >> 12 & 3 != 1:
        return None
    g, bones, clip, raster, wraps, material_alpha, plain_uv = d.pair_source
    tris = d.tris
    data = cap.data
    key = (tuple(tris[0]), len(tris), d.texture, d.test1, wraps, plain_uv, material_alpha)
    kept = g.pairs.get(key)
    if kept is None:
        rows = None if d.texture_opaque or raster is None or g.uvs is None or not plain_uv else texel_alphas(data, raster)
        kinds = [PAIR_TESTED] * len(tris)
        for k, t in enumerate(tris):
            vertex = [data[g.prelit + v * 4 + 3] if g.prelitBytes else 255 for v in t]
            texel = 255 if d.texture_opaque else 0, 255
            if rows is not None:
                uv = [struct.unpack_from("<2f", data, g.uvs + v * 8) for v in t]
                if wraps or all(0.0 <= c <= 1.0 for p in uv for c in p):
                    texel = pair_texels(rows, uv)
            least, most = (f32(f32(texel[n] / 255.0) * f32(f32(end(vertex) / 255.0) * f32(material_alpha))) for n, end in ((0, min), (1, max)))
            one = alpha_test_main(d.test1, 1, least, most)[1]
            kinds[k] = PAIR_PASSES if one == 1 else PAIR_FAILS if one == 3 else PAIR_TESTED
        hides = None
        if g.boneCount == 0:
            hides = pair_hides(tris, [struct.unpack_from("<3f", data, g.positions + v * 12) for v in range(g.vertexCount)])
        kept = g.pairs[key] = (kinds, hides)
    kinds, hides = kept
    eye = None
    if hides:
        rows = [[sum(c[k] * bones[0][k][j] for k in range(3)) + (c[3] if j == 3 else 0.0) for j in range(4)] for c in clip]
        eye = pair_eye(rows)
    groups = pair_groups(hides if eye else None, kinds, *(eye or (None, 0)), {0: 0, 2: 1, 3: -1}[d.cull])
    if groups is None or len(groups) == 1 and groups[0][2] == PAIR_BOTH:
        return None
    if g.boneCount and len(groups) > 1 or not g.boneCount and not pair_worth(cap, d, groups, kinds):
        return None
    return groups, kinds


def pair_passes(cap, d, groups, kinds, program, blend, features):
    """gxm.c issue_pairs: each group's draws."""
    _, projected, _, _ = d.ray_source
    size = cap.targets[d.target]

    def part(first, end, kind=None):
        tris = [d.tris[t] for t in range(first, end) if kind is None or kinds[t] == kind]
        idx = [v for t in tris for v in t]
        p = with_triangles(d, triangles_from(4, idx, projected, size, d.cull))
        p.tris = p.walk = tris
        p.indices, p.vertices = len(idx), len(set(idx))
        return p if tris else None
    untested = (features[0], False) + tuple(features[2:])
    out = []
    for first, end, kind in groups:
        whole = part(first, end)
        if kind == PAIR_BOTH:
            out += [Pass(whole, program, blend, 1, 1, features=features), Pass(whole, program, blend, 1, 0, second=True, features=features)]
            continue
        out.append(Pass(whole, program, blend, 1, int(kind == PAIR_PASSES), features=untested))
        if kind != PAIR_APART:
            continue
        passing, tested = part(first, end, PAIR_PASSES), part(first, end, PAIR_TESTED)
        if passing:
            out.append(Pass(passing, "none", 0, 1, 1))
        if tested:
            out.append(Pass(tested, program, 0, 1, 1, features=features))  # the passing half's own program
    return out


def haze_list(d):
    """An Im draw's triangles as a list: (indices, clip-space positions)."""
    prim, idx, pos = d.im_order
    return [k for t in triangle_corners(prim, list(idx)) for k in t], pos


def haze_draw(d):
    """gxm.c haze_draw: an Im3D triangle list blended (Cs - Cd) * As + Cd, depth-tested, writing every channel and no depth, no test, its
    program the texture alone, with one w > 0 at the three vertices of each triangle (a cut draw has); or one blended Cs * As + Cd, which may
    be an Im2D draw. No later draw reads its alpha, but a cut over-blended or subtracted one's."""
    mode, _, no_depth_write = alpha_test_main(d.test1, d.depthWrite, d.alpha_min, d.alpha_max)
    if not (d.kind == IM3D and d.im_list is not None and d.blend in (1, 2, 4) or d.kind == IM2D and d.im_order[0] != 1 and d.blend == 2) or not d.depthTest or (d.depthWrite and not no_depth_write) or mode != 0 \
            or d.date or not d.mask_all or not d.textured or d.fog or d.fix != 1.0:
        return False
    if d.cells is not None:
        return d.blend != 2 or not d.restore
    if not d.alpha_unread:
        return False
    idx, pos = haze_list(d)
    return all(pos[idx[i]][3] > 0.0 and pos[idx[i + 1]][3] == pos[idx[i]][3] == pos[idx[i + 2]][3] for i in range(0, len(idx) - 2, 3))


def haze_area(d, scale):
    """gxm.c haze_area: (the draw's triangles' area, the area of those where a texel spans fewer than `scale` pixels); an untextured draw's
    (no texel_spans) all fine."""
    if d.texel_spans is None:
        return 1.0, 1.0
    return sum(a for _, a in d.texel_spans), sum(a for s, a in d.texel_spans if s < scale)


class Segment:
    """gxm.c HazeSegment: the draws of one composite (indices into cap.draws), their farthest depth, and the composite's rectangles, one a
    row of HAZE_ROW pixels, each as wide as the segment's cells there."""

    def __init__(self):
        self.members, self.gap = [], False
        self.subtracts = False  # its layers are blended Cd - Cs * As
        self.pixels = self.area = self.fine = 0.0
        self.runs = 0
        self.rows = {}
        self.solids = None  # gxm.c HazeSegment.depth: the solids whose depth its layers meet on the haze target; None: redrawn at full size

    def find_solids(self, cap):
        """gxm.c haze_solids_from and gxm_haze_solid: the solids drawn since the last clear of the depth, light rays with their place not looked at."""
        solids = []
        for d in cap.draws[:self.members[0]]:
            mode, _, no_depth_write = alpha_test_main(d.test1, d.depthWrite, d.alpha_min, d.alpha_max) if d.kind != CLEAR else (0, 0, 0)
            if d.target != 0 or d.date or not d.depthWrite or no_depth_write:
                continue
            if d.kind == CLEAR:
                solids = []
            else:
                d.haze_tested = mode != 0
                solids.append(d)
        return solids

    def depth_gain(self, cap):
        """gxm.c segment_depth_gain: what the solids' depth can save of the segment; and the solids."""
        layers = [cap.draws[n] for n in self.members]
        far, nearer, area = haze_depth(layers), 0.0, 0.0
        for d in layers:
            idx, pos = haze_list(d)
            for i in range(0, len(idx) - 2, 3):
                a, b, c = (pos[idx[i + k]] for k in range(3))
                size = abs((b[0] - a[0]) * (c[1] - a[1]) - (c[0] - a[0]) * (b[1] - a[1])) / (a[3] * a[3])
                area += size
                nearer += size if a[2] / a[3] * 0.5 + 0.5 < far else 0.0
        rows = self.composite()
        box = (min(r[0] for r in rows), rows[0][1], max(r[2] for r in rows), rows[-1][3])
        solids = [d for d in self.find_solids(cap) if haze_solid_in(d, box, 2.0 * far - 1.0)]
        gain = self.pixels * nearer / area * self.weight() * HAZE_REDRAW_NS if area else 0.0
        return gain - len(solids) * HAZE_SOLID_NS - sum(d.indices for d in solids) * HAZE_INDEX_NS, solids

    def redrawn(self, cap):
        """gxm.c haze_redrawn: the pixels of the layers drawn again after the composite, by the chance in each tile that a solid is nearer than the
        farthest layer, a subtracted one's by its weight."""
        layers = [cap.draws[n] for n in self.members]
        far = 2.0 * haze_depth(layers) - 1.0
        far_w = max(pos[k][3] for idx, pos in map(haze_list, layers) for k in idx)
        tiles = {}
        for solid in self.find_solids(cap):
            boxes, share = nearer_boxes(solid, far, far_w)
            for tile in {(x, y) for b in boxes for x0, y0, x1, y1 in [haze_tiles(b)] for y in range(y0, y1) for x in range(x0, x1)}:
                tiles[tile] = 1.0 - (1.0 - tiles.get(tile, 0.0)) * (1.0 - share)
        again = 0.0
        for d in layers:
            every = sum(triangle_area(t) for t in d.triangles)
            share = d.cut_pixels / every if d.cells is not None and every else 1.0
            for t in d.triangles:
                b = (min(t[0::3]), min(t[1::3]), max(t[0::3]), max(t[1::3]))
                size = (b[2] - b[0]) * (b[3] - b[1])
                if min(t[2::3]) * 2.0 - 1.0 >= far or size <= 0.0:
                    continue
                x0, y0, x1, y1 = haze_tiles(b)
                hit = sum(tiles.get((x, y), 0.0) * (min(b[2], (x + 1) * HAZE_TILE) - max(b[0], x * HAZE_TILE)) *
                          (min(b[3], (y + 1) * HAZE_TILE) - max(b[1], y * HAZE_TILE)) for y in range(y0, y1) for x in range(x0, x1))
                again += hit * triangle_area(t) / size * share
        return again * self.weight()

    def composite(self):
        return [(x0, y * HAZE_ROW, x1, min(HEIGHT, (y + 1) * HAZE_ROW)) for y, (x0, x1) in sorted(self.rows.items())]

    def composite_pixels(self):
        return sum((x1 - x0) * (y1 - y0) for x0, y0, x1, y1 in self.composite())

    def weight(self):
        return HAZE_SUBTRACT_WEIGHT if self.subtracts else 1.0

    def saves_ns(self):
        """gxm.c segment_saves: what the segment saves of the frame, the haze target's scene left out."""
        return self.pixels * self.weight() * HAZE_PIXEL_NS - self.composite_pixels() * HAZE_COMPOSITE_NS

    def add(self, cap, n):
        """gxm.c segment_add"""
        d = cap.draws[n]
        self.members.append(n)
        self.subtracts = d.blend == 4
        if d.kind == MESH:
            x0, y0, x1, y1 = mesh_reach_box(d)
            self.pixels += self.reach([(x0, y0), (x1, y1)])[1]
            return
        a, f = haze_area(d, MAIN_HAZE)
        self.area, self.fine = self.area + a, self.fine + (0.0 if d.blend == 2 else f)
        if d.cells is None:
            # gxm.c segment_add_whole
            for t in d.seen if d.seen is not None else d.triangles:
                if triangle_area(t):
                    whole, shown = self.reach([(t[k], t[k + 1]) for k in (0, 3, 6)])
                    self.pixels += triangle_area(t) * min(1.0, shown / whole)
            return
        boxes = [[p for q in disjoint for p in q] for _, _, disjoint in d.cells if disjoint]
        self.runs += len(boxes)
        reached = [self.reach(points) for points in boxes]
        whole = sum(r[0] for r in reached)
        if whole > 0.0:
            self.pixels += d.cut_pixels * min(1.0, sum(r[1] for r in reached) / whole)

    def reach(self, points):
        """gxm.c segment_reach over the points' box: (the box's area, its area on screen grown by the target's filter)"""
        x0, x1 = min(p[0] for p in points), max(p[0] for p in points)
        y0, y1 = min(p[1] for p in points), max(p[1] for p in points)
        whole = (x1 - x0) * (y1 - y0)
        x0, x1 = max(0.0, x0 - MAIN_HAZE), min(float(WIDTH), x1 + MAIN_HAZE)
        y0, y1 = max(0.0, y0 - MAIN_HAZE), min(float(HEIGHT), y1 + MAIN_HAZE)
        if x1 <= x0 or y1 <= y0:
            return whole, 0.0
        for y in range(int(y0) // HAZE_ROW, math.ceil(y1 / HAZE_ROW)):
            a, b = self.rows.get(y, (x0, x1))
            self.rows[y] = (min(a, x0), max(b, x1))
        return whole, (x1 - x0) * (y1 - y0)


def haze_tiles(box):
    """hazedepth.h gxm_haze_tiles_of"""
    clamp = [min(max(box[k] / HAZE_TILE, 0.0), (WIDTH // HAZE_TILE, HEIGHT // HAZE_TILE)[k % 2]) for k in range(4)]
    return math.floor(clamp[0]), math.floor(clamp[1]), math.ceil(clamp[2]), math.ceil(clamp[3])


def haze_solid_in(d, box, far):
    """gxm.c haze_solid_in: the solid's bounds reach the box nearer than far (clip z / w)."""
    if d.kind != MESH or d.ray_cut:
        return True
    g, bones, clip, material = d.solid_source
    w, h = (box[2] - box[0]) / WIDTH, (box[3] - box[1]) / HEIGHT
    x, y = (box[0] + box[2]) / WIDTH - 1.0, 1.0 - (box[1] + box[3]) / HEIGHT
    views = ([[(clip[0][k] - x * clip[3][k]) / w for k in range(4)], [(clip[1][k] - y * clip[3][k]) / h for k in range(4)], clip[2], clip[3]],
             [[clip[2][k] - far * clip[3][k] + clip[3][k] for k in range(4)], [0.0] * 4, clip[2], clip[3]])
    if g.boneCount == 0:
        return not any(box_outside(g.bucket_box(material), bones[0], view) for view in views)
    return not any(spheres_outside(bone_bounds(g, material), bones, view) for view in views)


def nearer_boxes(d, far, far_w):
    """gxm.c haze_tiles_solid: the boxes in pixels where the solid can be nearer than far, and gxm_haze_nearer_share."""
    if not haze_solid_in(d, (0, 0, WIDTH, HEIGHT), far):
        return [], 0.0
    if d.kind != MESH or d.ray_cut:
        return [d.reach((WIDTH, HEIGHT))], 1.0
    g, bones, clip, material = d.solid_source
    back = [clip[0], clip[1], clip[2], [-v for v in clip[3]]]
    if g.boneCount == 0:
        bounds = g.bucket_box(material)
        boxes = box_nearer(bounds, bones[0], clip, far)
        nearest, farthest = -box_farthest(bounds, bones[0], back), box_farthest(bounds, bones[0], clip)
    else:
        bounds = bone_bounds(g, material)
        boxes = [d.reach((WIDTH, HEIGHT))]
        nearest, farthest = -spheres_farthest(bounds, bones, back), spheres_farthest(bounds, bones, clip)
    if not nearest > 0.0:
        return boxes, 0.0
    return boxes, min(max((far_w - nearest) / (farthest - nearest), 0.0), 1.0) if farthest > nearest else 1.0


def box_nearer(bounds, rows, clip, far):
    """hazedepth.h gxm_haze_nearer_boxes: the pixel box of what each face of the bounds shows on the screen nearer than far."""
    corners = []
    for c in range(8):
        p = [bounds[c >> k & 1][k] for k in range(3)]
        world = [sum(rows[r][k] * p[k] for k in range(3)) + rows[r][3] for r in range(3)]
        corners.append([sum(row[k] * world[k] for k in range(3)) + row[3] for row in clip])
    boxes = []
    for face in ((0, 1, 3, 2), (4, 5, 7, 6), (0, 1, 5, 4), (2, 3, 7, 6), (0, 2, 6, 4), (1, 3, 7, 5)):
        poly = [corners[k] for k in face]
        for plane in ((0, 0, 1, 1), (0, 0, -1, far), (1, 0, 0, 1), (-1, 0, 0, 1), (0, 1, 0, 1), (0, -1, 0, 1)):
            side = [sum(q * v for q, v in zip(plane, p)) for p in poly]
            kept = []
            for i, p in enumerate(poly):
                j = (i + 1) % len(poly)
                if side[i] >= 0.0:
                    kept.append(p)
                if (side[i] >= 0.0) != (side[j] >= 0.0):
                    kept.append([a + side[i] / (side[i] - side[j]) * (b - a) for a, b in zip(p, poly[j])])
            poly = kept
        if len(poly) > 2 and all(p[3] > 0.0 for p in poly):
            xs, ys = [(p[0] / p[3] + 1.0) * 0.5 * WIDTH for p in poly], [(1.0 - p[1] / p[3]) * 0.5 * HEIGHT for p in poly]
            boxes.append((min(xs), min(ys), max(xs), max(ys)))
    return boxes


def drawn_pixels(d):
    """gxm.c drawn_pixels: an Im draw's, or a mesh of light rays', on-screen pixels."""
    kept = d.ray_cut[0] if d.ray_cut else d.seen if d.seen is not None else d.triangles
    seen = sum(triangle_area([min(max(v, 0.0), (WIDTH, HEIGHT)[k % 3]) if k % 3 < 2 else v for k, v in enumerate(t)]) for t in kept)
    whole = sum(triangle_area(t) for t in kept)
    return d.cut_pixels * seen / whole if d.cells is not None and whole else seen


def haze_frame_ns(cap, segments):
    """gxm.c haze_frame_ns (hazedepth.h gxm_haze_frame_ns): the frame's GPU cost with every segment redrawn, from what gxm.c knows of its draws."""
    inside = {n for g in segments for n in g.members}
    meshes = im = boxes = 0.0
    for n, d in enumerate(cap.draws):
        if d.kind == CLEAR or n in inside or d.folded or d.extra == "dual" and dual_joins(d.base, d):
            continue
        meshes += d.kind == MESH
        if d.target != 0 or d.blend == 0:
            continue
        if d.kind == MESH and not d.ray_cut:
            b = d.reach((WIDTH, HEIGHT))
            boxes += max(0, b[2] - b[0]) * max(0, b[3] - b[1])
        else:
            im += drawn_pixels(d)
    return 2.24e6 + meshes * 27.0e3 + im * 2.31 + boxes * 0.714 + sum(g.composite_pixels() for g in segments) * 3.26 + \
        sum(g.pixels for g in segments) * 0.309 + sum(g.redrawn(cap) for g in segments) * 1.056


def choose_depths(cap, segments):
    """gxm.c segments_choose_depth: the solids' depth where it pays, in a frame that is heavy with its smoke redrawn (gxm_haze_soft)."""
    gains = [g.depth_gain(cap) for g in segments]
    if max((gain for gain, _ in gains), default=0.0) < HAZE_DEPTH_LEAST_NS or haze_frame_ns(cap, segments) < HAZE_HEAVY_NS:
        return
    for g, (gain, solids) in zip(segments, gains):
        if gain >= HAZE_DEPTH_LEAST_NS:
            g.solids = solids


def one_way_mesh(d, blend):
    """gxm.c one_way_mesh: a mesh that only adds to the frame (blend 2), or only subtracts (4), and writes no depth: it commutes with a layer
    of the same blend."""
    return d.kind == MESH and d.blend == blend and not d.date and \
        alpha_test_main(d.test1, d.depthWrite, d.alpha_min, d.alpha_max)[0] == 0 and \
        (not d.depthWrite or alpha_test_main(d.test1, d.depthWrite, d.alpha_min, d.alpha_max)[2])


# gxm.c P3GXM_HAZE_MESHES: under a flash that adds HAZE_WASH to every channel (hazemesh.h), one_way_mesh draws are layers of a segment tested
# against the solids' depth.
HAZE_WASH = 0.9
HAZE_MESH_PIXELS = 65536.0  # a smaller one saves about 0.1 ms at most


def mesh_triangles(d):
    return d.ray_cut[0] if d.ray_cut is not None else d.quad_cut[0] if d.quad_cut is not None else d.triangles


def mesh_reach_box(d):
    """gxm.c Draw.hazeBox, from the triangles on the screen for the bucket's bounds."""
    xs, ys = ([t[k + a] for t in mesh_triangles(d) for k in (0, 3, 6)] or [0.0] for a in (0, 1))
    return max(0.0, min(xs)), max(0.0, min(ys)), min(float(WIDTH), max(xs)), min(float(HEIGHT), max(ys))


def washed_before(cap):
    """gxm.c washed_before: the last draw that washes out what was drawn before it, 0 when none does. Its quad's corners are recorded
    beside its colours, a P4Sky2Vertex each: the box of its triangles stands for the corners."""
    for n in range(len(cap.draws) - 1, 0, -1):
        d = cap.draws[n]
        if d.target != 0 or d.kind != IM2D or d.blend != 2 or d.textured or d.fog or d.fix != 1.0 or not d.triangles or len(d.triangles) != 2 or not d.wash:
            continue
        xs, ys = ([t[k + a] for t in d.triangles for k in (0, 3, 6)] for a in (0, 1))
        if min(xs) <= 0.0 and min(ys) <= 0.0 and max(xs) >= WIDTH and max(ys) >= HEIGHT and sum(map(triangle_area, d.triangles)) >= WIDTH * HEIGHT * 0.999:
            return n
    return 0


def mesh_layer(d):
    return d.blend in (2, 4) and one_way_mesh(d, d.blend) and d.alpha_unread and d.depthTest and d.mask_all and not d.extra and not d.dual and \
        not d.skinned and d.fix == 1.0 and (lambda b: max(0.0, b[2] - b[0]) * max(0.0, b[3] - b[1]))(mesh_reach_box(d)) >= HAZE_MESH_PIXELS


def find_haze(cap, scale):
    """gxm.c find_im3d_haze: choose_segments, again with finer additive layers in a frame that needs the time (gxm_haze_finer)."""
    segments = choose_segments(cap, scale, False)
    inside = {n for g in segments for n in g.members}
    pixels = 0.0
    for n, d in enumerate(cap.draws):
        if d.target != 0 or n in inside or d.blend != 2 or d.kind == MESH or not haze_draw(d):
            continue
        a, f = haze_area(d, HAZE_ADD_FINE_SCALE)
        if f > a * HAZE_ADD_FINE_SHARE and haze_area(d, HAZE_ADD_FINER_SCALE)[1] <= a * HAZE_ADD_FINER_SHARE:
            pixels += drawn_pixels(d)
    if pixels < HAZE_FINER_PIXELS or haze_frame_ns(cap, segments) < HAZE_HEAVY_NS:
        return segments
    return choose_segments(cap, scale, True)


def choose_segments(cap, scale, finer):
    """gxm.c choose_segments: find_segments, with the meshes a flash washes out among the layers."""
    meshes = {n for n, d in enumerate(cap.draws[:washed_before(cap)]) if d.target == 0 and d.kind == MESH and mesh_layer(d)}
    while meshes:  # gxm.c close_segment: a segment not worth its solids gives its meshes back, and is then judged without them
        trial = find_segments(cap, scale, meshes, finer)
        failed = set()
        for g in trial:
            if not meshes & set(g.members):
                continue
            rows = g.composite()
            box = (min(r[0] for r in rows), rows[0][1], max(r[2] for r in rows), rows[-1][3])
            g.solids = [d for d in g.find_solids(cap) if haze_solid_in(d, box, 1.0)]
            if g.saves_ns() - len(g.solids) * HAZE_SOLID_NS - sum(d.indices for d in g.solids) * HAZE_INDEX_NS < HAZE_DEPTH_LEAST_NS:
                failed |= meshes & set(g.members)
        if not failed:
            choose_depths(cap, [g for g in trial if g.solids is None])
            return trial
        meshes -= failed
    return find_segments(cap, scale, set(), finer)


def find_segments(cap, scale, meshes, finer):
    """gxm.c find_im3d_haze: the main target's runs of haze_draw draws that each save more than their composite costs, when together they
    save more than the haze target's scene costs, each with at most HAZE_FINE_SHARE of its area finer than the target (haze_area), its
    additive layers left out: each of those has at most HAZE_ADD_FINE_SHARE of its own finer than HAZE_ADD_FINE_SCALE. An added or subtracted
    layer joins the run before it over draws that do the same (hazejoin.h, one_way_mesh); one finer than the target stays at full size, such a
    draw itself. A blended layer after an added one starts a run, and so does a coarse one after a run mostly finer than the target. Draws of other targets leave a run whole. [] when there is none."""
    segments, now = [], None
    add_scale, add_share = (HAZE_ADD_FINER_SCALE, HAZE_ADD_FINER_SHARE) if finer else (HAZE_ADD_FINE_SCALE, HAZE_ADD_FINE_SHARE)

    def close():
        if now is not None and len(segments) < HAZE_SEGMENTS and now.fine <= now.area * (HAZE_SUBTRACT_FINE_SHARE if cap.draws[now.members[0]].blend == 4 else HAZE_FINE_SHARE) and \
                now.saves_ns() > 0.0:
            segments.append(now)

    for n, d in enumerate(cap.draws):
        if d.target != 0:
            continue
        layer = haze_draw(d) or n in meshes
        a, f = haze_area(d, add_scale if d.blend == 2 else scale) if layer and d.kind != MESH else (0.0, 0.0)
        commutes = now is not None and d.blend == (4 if now.subtracts else 2)
        if layer and f > a * (HAZE_SUBTRACT_FINE_SHARE if d.blend == 4 else add_share) and d.blend != 1 or not layer and one_way_mesh(d, d.blend) and d.blend in (2, 4):
            if commutes:
                now.gap = True
                continue
            close()
            now = None
            continue
        added = now is not None and cap.draws[now.members[-1]].blend == 2  # the frame clamps a sum before a later layer covers it
        if now is not None and (not layer or now.gap and not commutes or added and d.blend == 1 or (d.blend == 4) != now.subtracts):
            close()
            now = None
        if not layer:
            continue
        if now is not None and d.blend == 1 and now.fine * 2.0 > now.area and f <= a * HAZE_FINE_SHARE:  # hazejoin.h gxm_haze_apart
            close()
            now = None
        if now is None:
            now = Segment()
        now.add(cap, n)
    close()
    if sum(g.saves_ns() for g in segments) <= HAZE_SCENE_NS:
        return []
    if not meshes:
        choose_depths(cap, segments)
    return segments


# gxm.c P3GXM_HAZE_FUSED: the fused group's target scale; what half size saves per pixel of its layers, and costs per pixel of its box and
# for its scene (FUSED_HAZE_LAYER_NS); the most of its layers' area where a texel spans fewer pixels than the target's scale.
FUSED_HAZE_SCALE = 2
FUSED_HAZE_LAYER_NS = 0.8
FUSED_HAZE_BOX_NS = 2.2
FUSED_HAZE_SCENE_NS = 0.94e6
FUSED_HAZE_FINE_SHARE = 1.0 / 11.5


def fused_run(draws, first, end):
    """gxm.c find_fused_haze's measure of the run of pairs draws[first:end]: (its layers' area, the area of those finer than the target
    (haze_area), its box (even, on the target), the box's pixels)."""
    layers = draws[first + 1:end:2]
    area = fine = 0.0
    for d in layers:
        a, f = haze_area(d, FUSED_HAZE_SCALE)
        area, fine = area + a, fine + f
    xs = [t[k] for d in layers for t in d.triangles for k in (0, 3, 6)]
    ys = [t[k] for d in layers for t in d.triangles for k in (1, 4, 7)]
    box = (max(0, int(min(xs)) & ~1), max(0, int(min(ys)) & ~1), min(WIDTH, (int(math.ceil(max(xs))) + 1) & ~1),
           min(HEIGHT, (int(math.ceil(max(ys))) + 1) & ~1))
    return area, fine, box, max(0, box[2] - box[0]) * max(0, box[3] - box[1])


def find_fused_haze(cap):
    """gxm.c find_fused_haze: (first, end, box) of the first run of main-target fused pairs, each uncut, that saves more than it costs at
    half size (FUSED_HAZE_LAYER_NS) with at most FUSED_HAZE_FINE_SHARE of its layers' area finer than the target. None when there is none."""
    first = count = 0
    n = 0
    draws = cap.draws
    while n <= len(draws):
        if n + 1 < len(draws):
            a, b = draws[n], draws[n + 1]
            if a.fused and b.fused and a.mask_alpha and b.mask_all and a.target == b.target == 0 and a.cells is None and b.cells is None:
                if count == 0:
                    first = n
                count += 1
                n += 2
                continue
        if count:
            end = first + 2 * count
            area, fine, box, box_pixels = fused_run(draws, first, end)
            if box_pixels and area * FUSED_HAZE_LAYER_NS >= box_pixels * FUSED_HAZE_BOX_NS + FUSED_HAZE_SCENE_NS and \
                    fine <= area * FUSED_HAZE_FINE_SHARE:
                return first, end, box
        count = 0
        n += 1
    return None


def clip_outside(pos):
    """cover.h gxm_clip_outside: every vertex at or beyond one same side of the view."""
    return any(all(sign * p[a] >= p[3] for p in pos) for a in (0, 1) for sign in (1.0, -1.0))


def box_triangles(box, depth):
    x0, y0, x1, y1 = box
    return [(x0, y0, depth, x1, y0, depth, x0, y1, depth), (x1, y0, depth, x0, y1, depth, x1, y1, depth)]


def batches(d):
    """gxm.c batches: a cut draw whose every run is a flat rectangle of UV in one colour, not culled."""
    if d.cells is None:
        return False
    idx, _, _, col = d.im_list
    return d.flat_runs and all(len({tuple(col[k]) for k in idx[a * 3:b * 3]}) == 1 for a, b in d.cell_runs)


def add_batched(out, d, before, scale, **state):
    """gxm.c batch_haze and draw_strips: d's cells, as triangles with their own UVs, into the sceGxmDraw of `before` (the draw before it on this target)
    when that batches too and has d's texture, else into a new one in `out` (Pass's arguments in state); on a target 1/scale the frame's."""
    triangles = [shrunk(t, scale) for (run, _, _), joined in zip(d.cells, d.joined) for q in joined for t in split_by_polygon(run, q)[0]]
    if before is None or not batches(before) or before.texture != d.texture or before.blend != d.blend:
        out.append(Pass(with_triangles(d, [], d.label + " (cell strips)"), "fp", **state))
        out[-1].draw.indices = out[-1].draw.vertices = 0
    batch = out[-1].draw
    batch.triangles = batch.triangles + triangles
    corners = sum(2 * (len(joined) + 1) + 2 for joined in d.joined if joined)
    batch.indices += corners
    batch.vertices += corners


def strip_before(cap, n):
    """gxm.c draw_strips: the draw whose strips draw n's cells join: the one before it when it is cut too and shares its state, over those that
    have no cell to draw; or None."""
    d = cap.draws[n]
    for e in reversed(cap.draws[:n]):
        if e.kind == CLEAR or e.target != d.target or not strips(e) or e.restore != d.restore or e.haze_under is not None or \
                (e.texture, e.blend, e.depthTest, e.fix, e.kind) != (d.texture, d.blend, d.depthTest, d.fix, d.kind):
            return None
        if any(c[1] for c in e.cells):
            return e
    return None


def strips(d):
    """gxm.c strips."""
    return d.cells is not None and d.seen is None and not d.fog and batches(d)


def haze_depth(group):
    """gxm.c haze_depth: the largest depth (z / w * 0.5 + 0.5) of any vertex of a segment's draws, which no fragment of theirs passes."""
    return max(p[2] / p[3] * 0.5 + 0.5 for idx, pos in map(haze_list, group) for p in (pos[k] for k in idx)
               if p[3] > 0.0)


def shrunk(t, scale):
    return tuple(v / scale if k % 3 != 2 else v for k, v in enumerate(t))


# What main builds by default: gxm.c P3GXM_FUSE 1 (raw) and P3GXM_HAZE_LOWRES 1 with P3GXM_HAZE_SCALE 4.
MAIN_FUSE = "raw"
MAIN_HAZE = 4


def build_passes(cap, as_of, bench=None, fuse="main", haze="main", haze_fused=True, entry=False):
    """The sceGxmDraw calls of each target, in order, as the build issues them. bench: a replay bench variant's switches (gxm.c sBench).
    At main each draw's program is "fp", gxm.c fragment_source's variant with only what the draw uses (Pass.features). fuse: gxm.c
    P3GXM_FUSE's quantisation ("raw", "round" or "floor"), each fused pair one draw (fuse_pairs); None: off. haze: as built with gxm.c
    P3GXM_HAZE_LOWRES, the haze group (find_haze) on a target 1/haze the frame's width and height, passes[HAZE] (draw_haze), haze 2 or 4
    (P3GXM_HAZE_SCALE); 0: off. "main": as main builds by default (MAIN_FUSE, MAIN_HAZE; off at c0f545a)."""
    if fuse == "main":
        fuse = MAIN_FUSE if as_of == "main" else None
    if haze == "main":
        haze = MAIN_HAZE if as_of == "main" else 0
    bench = bench or {}
    features = None
    cap.as_of = as_of
    cap.draws = cap.recorded
    if as_of == "main":
        cap.draws = [p for d in cap.recorded if not d.culled for p in d.parts or [d]]
    for d in cap.draws:
        d.blend = main_blend(d) if as_of == "main" else d.recorded_blend
        d.depthWrite = d.recorded_depth_write
        d.haze_under = None
    passes = {t: [] for t in cap.targets}
    seeded = {t: False for t in cap.targets}
    for d in cap.draws:
        if d.extra == "dual":
            d.base.dual = d.recorded_blend if as_of == "main" and dual_joins(d.base, d) else 0
    walk_buckets(cap, as_of, entry)
    cutting = as_of == "main" and not bench
    if cutting:
        cut_pairs(cap)
        fuse_pairs(cap)
    fusing = cutting and fuse is not None
    outside = None   # the cut stamp's triangles outside its support polygon: the layer after it is drawn there again for alpha
    segments = find_haze(cap, haze) if cutting and haze else []
    segment_of = {n: g for g in segments for n in g.members}
    fused_group = find_fused_haze(cap) if not segments and fusing and haze and haze_fused else None
    cap.haze_scenes = max(1, len(segments))  # the haze target's height in segments
    if fused_group is not None:
        haze = FUSED_HAZE_SCALE
    if segments or fused_group is not None:
        cap.targets[HAZE] = (WIDTH // haze, HEIGHT // haze)
        passes[HAZE] = []
    restoring = {t: [] for t in cap.targets}  # per target, the run of cut draws whose alpha restore_alpha writes again after its last

    def restore_alpha(t):
        """gxm.c restore_alpha: each run of the target's last run of cut draws, in reverse, its own program writing alpha alone, blending
        off, a sample shaded by the first run to pass its depth test there; a run hidden by one drawn before it (run_hides) is left out."""
        once = {}
        shown = []
        for c in reversed(restoring[t]):
            for (triangles, drawn, disjoint), (a, b) in reversed(list(zip(c.cells, c.cell_runs))):
                idx, pos = c.im_list[0], c.im_list[1]
                cover = run_cover([pos[k] for k in idx[a * 3:b * 3]], cap.targets[t], c.depthTest, c.cull != 0)
                if cover is not None and (not cover[1] or any(run_hides(f, cover) for f in shown)):
                    continue
                if cover is not None and cover[4]:
                    shown.append(cover)
                run = with_triangles(c, triangles, c.label + " alpha written again")
                run.haze_under = None
                run.mask_all = run.mask_none = False
                run.mask_alpha = True
                run.indices = run.vertices = 0
                passes[t].append(Pass(run, "fp", 0, c.depthTest, 0, features=(c.textured, False, c.fog, c.fix != 1.0), once=once))
        restoring[t] = []

    def haze_passes(segment):
        """gxm.c draw_haze: on the haze target (a clear before the first segment), the batches (add_batched), any other draw's runs each inside
        its cells (the stencil marks first), untested; on the main target, the composite over the segment's rows at its farthest depth
        (haze_depth), depth-tested; the segment's draws then follow as main draws them, left out where the composite was drawn
        (Pass.under). The model leaves a member after a gap where it was recorded; its cost is the same.
        With solids (Segment.solids) their depth goes on the haze target first, the layers are tested against it, and the main target gets
        the composite alone, untested."""
        hz = passes[HAZE]
        clear = Draw(CLEAR, HAZE)
        clear.triangles = quad_triangles(cap.targets[HAZE], 1.0)
        clear.indices = clear.vertices = 4
        clear.label = "haze target clear"
        if segment is segments[0]:
            hz.append(Pass(clear, "fp", 0, 0, 0, features=(False, False, False, False)))
        tex = (True, False, False, False)
        under = haze_depth(cap.draws[n] for n in segment.members) if segment.solids is None else 0.5
        tested = 1 if segment.solids is not None else 0
        for solid in segment.solids or []:
            d = with_triangles(solid, [shrunk(t, haze) for t in solid.triangles], solid.label + " depth (haze)")
            d.mesh_switches, d.dual = (solid.mesh_switches or 0) & (MV_SKINNED | 3 << MV_WEIGHTS_SHIFT), 0
            if solid.haze_tested:
                d.mesh_switches, d.mask_all, d.mask_none = solid.mesh_switches, False, True
                hz.append(Pass(d, "fp", 0, d.depthTest, 1, features=(d.textured, True, d.fog, d.fix != 1.0)))
                continue
            hz.append(Pass(d, "none", 0, d.depthTest, 1))
        before = previous = None
        for n in segment.members:
            c = cap.draws[n]
            c.haze_under = under
            c.batch_after, before = before, c
            c.after_gap = previous is not None and any(e.target == 0 for e in cap.draws[previous + 1:n])
            previous = n
            if c.kind == MESH:
                run = with_triangles(c, [shrunk(t, haze) for t in mesh_triangles(c)], c.label + " (haze)")
                if c.ray_cut or c.quad_cut:
                    run.walk = (c.ray_cut or c.quad_cut)[1]
                hz.append(Pass(run, "fog-added" if c.fog_added else "fp", 1, tested, 0, features=(c.textured, False, c.fog, False)))
                continue
            if batches(c):
                add_batched(hz, c, c.batch_after, haze, blend=1, depth_test=tested, depth_write=0, features=tex)
                continue
            if c.cells is None:
                # uncut: whole, or only the triangles drop_unseen keeps (the rest have alpha 0)
                run = with_triangles(c, [shrunk(t, haze) for t in (c.seen if c.seen is not None else c.triangles)], c.label + " (haze)")
                hz.append(Pass(run, "fp", 1, tested, 0, features=tex))
                continue
            if not any(k[1] for k in c.cells):
                continue
            for triangles, drawn, disjoint in c.cells:
                if not drawn:
                    continue
                stencil = with_triangles(c, [tuple(v for p in (q[0], q[k], q[k + 1]) for v in (p[0] / haze, p[1] / haze, 0.5)) for q in drawn
                                             for k in (1, 2)], "alpha cells stencil (haze)")
                stencil.indices, stencil.vertices = 6 * len(drawn), 4 * len(drawn)
                hz.append(Pass(stencil, "none", 0, 0, 0))
                run = with_triangles(c, [shrunk(t, haze) for q in disjoint for t in split_by_polygon(triangles, q)[0]], c.label + " (haze)")
                run.indices = run.vertices = 0
                hz.append(Pass(run, "fp", 1, tested, 0, features=tex))
            hz[-1].draw.indices, hz[-1].draw.vertices = c.indices, c.vertices
        composite = Draw(IM2D, 0)
        rows = segment.composite()
        composite.triangles = [t for row in rows for t in box_triangles(row, under)]
        composite.indices, composite.vertices = 6 * len(rows), 4 * len(rows)
        composite.textured = True
        composite.mask_all = False
        composite.label = "haze composite"
        if tested:
            passes[0].append(Pass(composite, "fp", 1, 0, 0, features=tex))
            return
        # the stencil to 0 before the composite and again after the group (gxm.c stencil_quad), the ISP alone
        for label in ("haze stencil reset", "haze stencil reset after the group"):
            reset = Draw(SEED, 0)
            reset.triangles = box_triangles((min(r[0] for r in rows), rows[0][1], max(r[2] for r in rows), rows[-1][3]), 0.5) if rows else []
            reset.indices = reset.vertices = 4
            reset.label = label
            passes[0].append(Pass(reset, "none", 0, 0, 0))
        passes[0].insert(-1, Pass(composite, "fp", 1, 1, 0, features=tex))

    def fused_haze_passes(first, end, box):
        """gxm.c fused_haze_scene and draw_haze for a fused group: on the half-size target a clear over the box grown by a target pixel, then
        each layer whole, untested; on the main target the stencil resets and the composite over the box, at the tested draws' farthest
        depth (untested when none is); the pairs then follow whole, left out where the composite was drawn (Pass.under). On either target
        a run of pairs sharing their state is one sceGxmDraw (Pass.batch)."""
        hz = passes[HAZE]
        grown = (max(0, box[0] - 4), max(0, box[1] - 4), min(WIDTH, box[2] + 4), min(HEIGHT, box[3] + 4))
        clear = Draw(CLEAR, HAZE)
        clear.triangles = [shrunk(t, haze) for t in box_triangles(grown, 1.0)]
        clear.indices = clear.vertices = 4
        clear.label = "fused haze target clear"
        hz.append(Pass(clear, "fp", 0, 0, 0, features=(False, False, False, False)))
        tested = [t[k] for c in cap.draws[first:end] if c.depthTest for t in c.triangles for k in (2, 5, 8)]
        under = max(tested) if tested else None
        for n in range(first, end):
            c = cap.draws[n]
            c.haze_under = under if under is not None else -1.0
            if not c.mask_all:
                continue
            run = with_triangles(c, [shrunk(t, haze) for t in (c.seen if c.seen is not None else c.triangles)], c.label + " (fused haze)")
            hz.append(Pass(run, "fused-" + fuse, 1, 0, 0, features=(c.textured, False, c.fog, c.fix != 1.0)))
            hz[-1].batch = (cap.draws[n - 1].texture, c.texture, hz[-1].features)
        composite = Draw(IM2D, 0)
        composite.triangles = box_triangles(box, under if under is not None else 0.5)
        composite.indices = composite.vertices = 4
        composite.textured = True
        composite.mask_all = False
        composite.label = "fused haze composite"
        for label in ("haze stencil reset", "haze stencil reset after the group"):
            reset = Draw(SEED, 0)
            reset.triangles = box_triangles(box, 0.5)
            reset.indices = reset.vertices = 4
            reset.label = label
            passes[0].append(Pass(reset, "none", 0, 0, 0))
        passes[0].insert(-1, Pass(composite, "fp", 1, 1 if under is not None else 0, 0, features=(True, False, False, False)))

    for n, d in enumerate(cap.draws):
        if n >= bench.get("limit", 1 << 30):
            break
        if bench.get("no_clears") and d.kind == CLEAR:
            continue
        out = passes[d.target]
        in_fused_group = fused_group is not None and fused_group[0] <= n < fused_group[1]
        segment = segment_of.get(n)
        if fused_group is not None and n == fused_group[0]:
            fused_haze_passes(*fused_group)
        elif segment is not None and n == segment.members[0]:
            haze_passes(segment)
        if segment is not None and segment.solids is not None:
            if d.restore:
                restoring[0].append(d)
            continue
        if restoring[d.target] and not (cutting and d.cells is not None and d.restore):
            restore_alpha(d.target)
        if d.kind == CLEAR and as_of == "main":
            # gxm.c draw_clear: the colour program, or depth alone with the fragment program disabled; the bench's switches leave it
            seeded[d.target] = False
            if out and out[-1].draw.kind == CLEAR:
                d = joined_clear(out.pop().draw, d)
            if d.mask_none and not d.depthWrite:
                continue
            clearing = "none" if not d.mask_all else "fp" if as_of == "main" else "colour"
            out.append(Pass(d, clearing, 0, 0, d.depthWrite, features=(False, False, False, False)))
            continue
        if d.kind == CLEAR:
            mode, depth_write, program = 0, d.depthWrite, "uber"
        elif as_of == "c0f545a":
            mode, nodw = alpha_test_c0f(d.test1, d.date) if d.extra is None else (0, 0)
            depth_write = 0 if nodw else d.depthWrite
            program = "uber"
        else:
            mode, _, nodw = alpha_test_main(d.test1, not d.date and d.depthWrite, d.alpha_min, d.alpha_max) if d.extra is None else (0, 0, 0)
            depth_write = 0 if nodw else d.depthWrite
            program, features = "none" if d.mask_none else "fp", (d.textured, mode != 0, d.fog and not d.mask_alpha, d.fix != 1.0 and not d.mask_alpha)
        if not d.date:
            seeded[d.target] = False
        if cutting and d.date and d.seen == []:
            continue
        if d.date:
            if not seeded[d.target]:
                seed = seed_draw(cap, d.target, n if as_of == "main" else None)
                parts, rest = full_parts(seed.box, d.alpha_stain, seed.box, 0) if as_of == "main" and not bench and seed.triangles and d.alpha_stain is not None else ([], seed.box)
                if parts:
                    known = with_triangles(seed, [t for b in parts for t in box_triangles(b, 0.5)])
                    known.indices, known.vertices = 6 * len(parts), 4 * len(parts)
                    out.append(Pass(known, "none", 0, 0, 0))
                    seed.triangles = box_triangles(rest, 0.5) if rest is not None else []
                if rest is not None or not parts:
                    out.append(Pass(seed, "seed", 0, 0, 0))
                seeded[d.target] = True
            out.append(Pass(d, program, d.blend, 1, 0, features=features))
            continue
        if as_of == "main" and not bench and d.extra == "dual" and d.base.dual:
            continue
        if fusing and d.again or cutting and d.kind == IM2D and d.seen == []:
            continue
        if fusing and d.twice:
            out.append(Pass(d, "twice", 1, d.depthTest, 0, features=features))
            continue
        if "fp" in bench:
            program, features = bench["fp"], None
        blend = 0 if bench.get("no_blend") else d.blend
        depth_test, dw = (0, 0) if bench.get("no_depth") else (d.depthTest, depth_write)
        if cutting and d.alpha_read is not None:
            # gxm.c draw_pass: drawn only over the pixels whose alpha is read, once through a region clip for each box of tiles
            w, h = cap.targets[d.target]
            for x0, y0, x1, y1 in d.alpha_read:
                x1, y1 = min(w, x1), min(h, y1)
                clipped = with_triangles(d, split_by_polygon(d.triangles, [(x0, y0), (x1, y0), (x1, y1), (x0, y1)])[0])
                out.append(Pass(clipped, program, blend, depth_test, dw, features=features))
            continue
        elif cutting and d.map_box is not None:
            # gxm.c draw_pass: a shadow map's plane, only over the tiles that hold its map
            w, h = cap.targets[d.target]
            x0, y0, x1, y1 = d.map_box[0], d.map_box[1], min(w, d.map_box[2]), min(h, d.map_box[3])
            if x1 > x0 and y1 > y0:
                clipped = with_triangles(d, split_by_polygon(d.triangles, [(x0, y0), (x1, y0), (x1, y1), (x0, y1)])[0])
                out.append(Pass(clipped, program, blend, depth_test, dw, features=features))
            continue
        elif fusing and d.fused and d.mask_alpha:
            # gxm.c draw_pass: a fused pair's stamp draws nothing of its own; a cut one marks its support polygon in the stencil first,
            # except in a fused haze group, whose pairs draw_haze draws whole
            if d.cut == "stamp" and not in_fused_group:
                poly = [(x, y, 0.5) for x, y in d.cut_polygon]
                stencil = with_triangles(d, [poly[0] + poly[k] + poly[k + 1] for k in range(1, len(poly) - 1)], "support stencil")
                stencil.indices = stencil.vertices = len(poly)
                out.append(Pass(stencil, "none", 0, 0, 0))
            continue
        elif fusing and d.fused:
            # the layer's program with the stamp's texture read and alpha (FUSE_INSTRUCTIONS), blended by that alpha as the source's
            if d.cut == "layer" and not in_fused_group:
                d = with_triangles(d, split_by_polygon(d.triangles, cap.draws[n - 1].cut_polygon)[0])
            out.append(Pass(d, "flash" if d.folded and fuse == "raw" else "fused-" + fuse, blend, depth_test, dw, features=features))
            if in_fused_group:
                # gxm.c draw_haze: a pair joins the sceGxmDraw of the pair before it when they share its state (same_fused_state)
                out[-1].batch = (cap.draws[n - 1].texture, d.texture, blend, depth_test, dw, features)
            continue
        elif fusing and d.folded and fuse == "raw":
            # gxm.c issue_flash: the flash outside the stencil the pair before it was cut by, if it was
            if cap.draws[n - 2].cut_polygon is None:
                continue
            d = with_triangles(d, split_by_polygon(d.triangles, cap.draws[n - 2].cut_polygon)[1])
            out.append(Pass(d, program, blend, depth_test, dw, features=features))
            continue
        elif cutting and d.cut == "stamp":
            # gxm.c stencil_support: the polygon into the stencil, the ISP alone; then the stamp and its layer inside it
            poly = [(x, y, 0.5) for x, y in d.cut_polygon]
            stencil = with_triangles(d, [poly[0] + poly[k] + poly[k + 1] for k in range(1, len(poly) - 1)], "support stencil")
            stencil.indices = stencil.vertices = len(poly)
            out.append(Pass(stencil, "none", 0, 0, 0))
            inside, outside = split_by_polygon(d.triangles, d.cut_polygon)
            d = with_triangles(d, inside)
        elif cutting and d.cut == "layer":
            out.append(Pass(with_triangles(d, split_by_polygon(d.triangles, cap.draws[n - 1].cut_polygon)[0]), program, blend, depth_test, dw,
                            features=features))
            # its alpha write alone outside the polygon, blending off: the vertex colour, or the texture too when its alpha is not 1;
            # none when a later draw rewrites every alpha before any draw reads it
            if d.alpha_rewritten:
                continue
            fill = with_triangles(d, outside, d.label + " alpha outside the support")
            fill.mask_all = fill.mask_none = False
            out.append(Pass(fill, "fp", 0, depth_test, 0, features=(not d.texture_opaque, False, False, False)))
            continue
        if cutting and d.ray_cut is not None:
            walk = d.ray_cut[1]
            d = with_triangles(d, d.ray_cut[0])
            d.walk = walk
        if cutting and d.quad_cut is not None:
            walk = d.quad_cut[1]
            d = with_triangles(d, d.quad_cut[0])
            d.walk = walk
        if cutting and d.seen is not None:
            if d.seen_indices == 0:
                continue
            d = with_triangles(d, d.seen)
        if cutting and d.cells is not None:
            if d.restore:
                restoring[d.target].append(d)
            # gxm.c draw_pass: per run, its cells into the stencil, the ISP alone; then the run's triangles inside them; nothing when no
            # texel is above the run's dead level
            if not any(c[1] for c in d.cells):
                continue
            if segment is not None and batches(cap.draws[n]):
                add_batched(out, d, None if d.after_gap else d.batch_after, 1, blend=blend, depth_test=depth_test, depth_write=dw, features=features)
                continue
            if segment is None and strips(cap.draws[n]):
                add_batched(out, d, strip_before(cap, n), 1, blend=blend, depth_test=depth_test, depth_write=dw, features=features)
                continue
            for triangles, drawn, disjoint in d.cells:
                if not drawn:
                    continue
                stencil = with_triangles(d, [tuple(c for p in (q[0], q[k], q[k + 1]) for c in (p[0], p[1], 0.5)) for q in drawn for k in (1, 2)],
                                         "alpha cells stencil")
                stencil.indices, stencil.vertices = 6 * len(drawn), 4 * len(drawn)
                out.append(Pass(stencil, "none", 0, 0, 0))
                run = with_triangles(d, [t for q in disjoint for t in split_by_polygon(triangles, q)[0]])
                run.indices = run.vertices = 0
                out.append(Pass(run, program, blend, depth_test, dw, features=features))
            out[-1].draw.indices, out[-1].draw.vertices = d.indices, d.vertices
            continue
        if d.dual and program == "fp" and not bench and d.extra is None:
            program = f"dual-{d.dual}"
        elif d.fog_added and program == "fp" and not bench and as_of == "main":
            program = "fog-added"
        elif d.offset_added and blend and program == "fp" and not bench and as_of == "main":
            program, features = "fog-added", (True, features[1], True, False)
        pair = split_pair(cap, d) if cutting and mode == 1 and program in ("fp", "fog-added") else None
        if pair:
            out += pair_passes(cap, d, *pair, program, blend, features)
            continue
        out.append(Pass(d, program, blend, depth_test, dw, features=features))
        if mode == 1 and not bench.get("one_pass"):
            fail_program = bench.get("fp", "fp" if as_of == "main" else "uber")
            if program == "fog-added":
                fail_program = program
            out.append(Pass(d, fail_program, blend, depth_test, 0, second=True, features=features if fail_program in ("fp", "fog-added") else None))
    for t in passes:
        if restoring[t]:
            restore_alpha(t)
    for t, plist in passes.items():
        for p in plist:
            # the composite's depth leaves out the group's draws on the main target; the haze target's copies of them are drawn untested
            p.under = p.draw.haze_under if t != HAZE else None
            if p.draw.kind == MESH:
                p.instructions = program_instructions(p.draw, as_of)
    return passes


def main_blend(d):
    """gxm.c new_draw at main: blending off where it cannot change a pixel: alpha written alone (As under every blend), or (Cs - Cd) * As +
    Cd with every fragment's As 1 and no test. An RpMatFX pass keeps its own blend."""
    if d.extra is not None or d.kind == CLEAR:
        return d.recorded_blend
    mode = alpha_test_main(d.test1, not d.date and d.depthWrite, d.alpha_min, d.alpha_max)[0]
    if d.mask_alpha or d.mask_none or (d.recorded_blend == 1 and d.alpha_min >= 1.0 and mode == 0):
        return 0
    return d.recorded_blend


def full_after(cap, d, full, stain):
    """cover.h gxm_full_after: the box of draw d's target whose alpha is 1 at every pixel, or None, but those of a second box, None when there is
    none, from what they were before it."""
    size = cap.targets[d.target]
    if not (d.mask_all or d.mask_alpha):
        return full, stain
    if d.kind == CLEAR or d.dual or d.extra is not None or not d.alpha_min >= 1.0:
        if full is not None:
            reach = d.box if d.date else d.reach(size)
            if reach[2] > reach[0] and reach[3] > reach[1]:
                stain = reach if stain is None else (min(stain[0], reach[0]), min(stain[1], reach[1]), max(stain[2], reach[2]), max(stain[3], reach[3]))
        return full, stain
    rect = rect_pixels(d, size)
    if rect is not None and stain is not None and full_holds(rect, stain):
        stain = None
    if rect is not None and (full is None or (rect[2] - rect[0]) * (rect[3] - rect[1]) >= (full[2] - full[0]) * (full[3] - full[1])):
        full = rect
    return full, stain


def full_holds(full, box):
    """box lies in full"""
    return full is not None and box[0] >= full[0] and box[1] >= full[1] and box[2] <= full[2] and box[3] <= full[3]


def full_parts(full, stain, box, least=SEED_PART_PIXELS):
    """cover.h gxm_full_parts: (the boxes of the seed's box that hold alpha 1, the box of its other pixels or None)."""
    if not full_holds(full, box):
        return [], box
    rest = None if stain is None else (max(box[0], stain[0]), max(box[1], stain[1]), min(box[2], stain[2]), min(box[3], stain[3]))
    if rest is None or rest[2] <= rest[0] or rest[3] <= rest[1]:
        return [box], None
    around = ((box[0], box[1], box[2], rest[1]), (box[0], rest[3], box[2], box[3]), (box[0], rest[1], rest[0], rest[3]), (rest[2], rest[1], box[2], rest[3]))
    parts = [b for b in around if b[2] > b[0] and b[3] > b[1]]
    return (parts, rest) if sum((b[2] - b[0]) * (b[3] - b[1]) for b in parts) >= least else ([], box)


def run_box(cap, first):
    """gxm.c run_box: the union of the boxes of the DATE run draw `first` starts, None when it holds no pixel."""
    boxes = []
    for e in cap.draws[first:]:
        if e.target != cap.draws[first].target or (e.date and e.seen == []):
            continue
        if not e.date:
            break
        if e.box[2] > e.box[0] and e.box[3] > e.box[1]:
            boxes.append(e.box)
    return (min(b[0] for b in boxes), min(b[1] for b in boxes), max(b[2] for b in boxes), max(b[3] for b in boxes)) if boxes else None


def seed_draw(cap, target, first=None):
    """gxm.c draw_pass's stencil seed: at c0f545a a full-target quad; from draw `first` (main), gxm.c run_box: the union of the boxes of
    the DATE run it starts."""
    d = Draw(SEED, target)
    d.triangles = quad_triangles(cap.targets[target], 0.5)
    if first is not None:
        box = run_box(cap, first)
        if box is None:
            d.triangles = []
            return d
        x0, y0, x1, y1 = box
        d.triangles = [(x0, y0, 0.5, x1, y0, 0.5, x0, y1, 0.5), (x1, y0, 0.5, x0, y1, 0.5, x1, y1, 0.5)]
        d.box = (x0, y0, x1, y1)
    d.indices = d.vertices = 4
    d.label = "DATE stencil seed"
    return d


# ---- Rasterisation with a depth buffer and hidden-surface removal ------------------------------------------------------------------------

def rasterise(passes, size, scale):
    """Counts each pass's rasterised and shaded fragments on a grid of one sample per scale x scale pixels (pixel centres)."""
    W, H = size
    gw, gh = max(1, W // scale), max(1, H // scale)
    depth = [[1.0] * gw for _ in range(gh)]
    pending = [[None] * gw for _ in range(gh)]   # the opaque pass whose fragment is deferred at the sample
    weight = scale * scale
    for p in passes:
        dt, dw, opaque, under = p.depthTest, p.depthWrite, p.opaque, p.under
        shaded = 0
        raster = 0
        once = None
        if p.once is not None:
            once = p.once.setdefault("grid", bytearray(gw * gh))
        for tri in p.draw.triangles:
            x0, y0, z0, x1, y1, z1, x2, y2, z2 = tri
            ymin, ymax = min(y0, y1, y2), max(y0, y1, y2)
            j0 = max(0, math.ceil(ymin / scale - 0.5))
            j1 = min(gh - 1, math.ceil(ymax / scale - 0.5) - 1)
            if j1 < j0:
                continue
            det = (x1 - x0) * (y2 - y0) - (x2 - x0) * (y1 - y0)
            if det == 0.0:
                continue
            # depth plane z = A x + B y + C
            A = ((z1 - z0) * (y2 - y0) - (z2 - z0) * (y1 - y0)) / det
            B = ((x1 - x0) * (z2 - z0) - (x2 - x0) * (z1 - z0)) / det
            C = z0 - A * x0 - B * y0
            edges = ((x0, y0, x1, y1), (x1, y1, x2, y2), (x2, y2, x0, y0))
            for j in range(j0, j1 + 1):
                y = (j + 0.5) * scale
                xs = []
                for ax, ay, bx, by in edges:
                    if (ay <= y < by) or (by <= y < ay):
                        xs.append(ax + (y - ay) * (bx - ax) / (by - ay))
                if len(xs) < 2:
                    continue
                xl, xr = min(xs), max(xs)
                i0 = max(0, math.ceil(xl / scale - 0.5))
                i1 = min(gw, math.ceil(xr / scale - 0.5))
                if i1 <= i0:
                    continue
                raster += i1 - i0
                if p.program == "none":
                    if dw:
                        zr = B * y + C
                        drow = depth[j]
                        for i in range(i0, i1):
                            z = A * ((i + 0.5) * scale) + zr
                            if not dt or z <= drow[i]:
                                drow[i] = z
                    continue
                if not dt and not dw and not opaque and once is None and under is None:
                    # every fragment shades; the deferred opaque fragments under it shade first, so none stays deferred
                    pending[j][i0:i1] = [None] * (i1 - i0)
                    shaded += i1 - i0
                    continue
                drow, prow = depth[j], pending[j]
                zr = B * y + C
                for i in range(i0, i1):
                    z = A * ((i + 0.5) * scale) + zr
                    if dt and z > drow[i]:
                        continue
                    if under is not None and drow[i] >= under:
                        continue
                    if once is not None:
                        if once[j * gw + i]:
                            continue
                        once[j * gw + i] = 1
                    q = prow[i]
                    if opaque:
                        if q is not None:
                            q.shaded -= weight
                        prow[i] = p
                        p.shaded += weight
                    else:
                        if q is not None:
                            prow[i] = None
                        shaded += 1
                    if dw:
                        drow[i] = z
        p.shaded += shaded * weight
        p.rasterised = raster * weight


# ---- Cost --------------------------------------------------------------------------------------------------------------------------------

def halves_ns(program, features):
    """What gxm.c's half floats save a fragment of a program, of its cost in floats."""
    halves, floats = HALF_INSTRUCTIONS.get(program, {}).get(tuple(map(bool, features)), (0, 0))
    return (floats - halves) * INSTRUCTION_NS


def fragment_ns(program, blend, params, features=None):
    """ns per shaded fragment of a program class."""
    if program in HALF_INSTRUCTIONS:
        return float_ns(program, blend, params, features) - halves_ns(program, features)
    return float_ns(program, blend, params, features)


def float_ns(program, blend, params, features=None):
    """The same with every program in floats, but those that have no such form here (fog-added, twice, flash)."""
    blend_ns = params["blend"] if blend else 0.0
    uber_noblend = params["uber_blend"] - params["blend"]
    tex = params["tex_blend"] - params["col_blend"]
    col = params["col_blend"] - params["blend"]
    drop = params["discard_ns"] + COMPARE_NS if params["discard_ns"] else 0.0
    fogfix = uber_noblend - col - tex - drop  # fog lerp, FIX and the uniform loads (UNVERIFIED split)
    if program == "uber":
        return uber_noblend + blend_ns
    if program == "untested":
        return uber_noblend - drop + blend_ns
    if program == "textured":
        return col + tex + blend_ns
    if program == "colour":
        return col + blend_ns
    if program == "fp":
        # gxm.c fragment_source: only what the draw uses. features: (textured, discard, fog, fix)
        textured, discard, fog, fix = features
        ns = col + blend_ns + (tex if textured else 0.0)
        if discard:
            ns += drop
        # fog lerp and FIX multiply split as their instruction counts, 3 and 1 vec3 ops (UNVERIFIED)
        if fog:
            ns += fogfix * 0.75
        if fix:
            ns += fogfix * 0.25
        return ns
    if program == "fog-added":
        saves = FOG_ADDED_TESTED_SAVES if features[1] else FOG_ADDED_SAVES
        return float_ns("fp", blend, params, features) - saves * INSTRUCTION_NS
    if program.startswith("dual-"):
        return float_ns("fp", blend, params, features) + tex + DUAL_INSTRUCTIONS[int(program[5:]), bool(features[2])] * INSTRUCTION_NS
    if program == "twice":
        return float_ns("fp", blend, params, features) + TWICE_INSTRUCTIONS * INSTRUCTION_NS
    if program == "flash":
        return fragment_ns("fused-raw", blend, params, features) + FLASH_INSTRUCTIONS * INSTRUCTION_NS
    if program.startswith("fused-"):
        # gxm.c fused_source: the layer's variant, one more texture read and multiply, and the quantisation's instructions
        return float_ns("fp", blend, params, features) + tex + FUSE_INSTRUCTIONS[program[6:]] * INSTRUCTION_NS + params["fused_ns"]
    if program == "none":
        # fragment program disabled: depth and stencil in the ISP only (the floor variant puts the ISP's share near 0; UNVERIFIED)
        return 0.0
    if program == "seed":
        # native colour read, a compare or a few ops and a discard: costed as the colour-only program plus a discard (UNVERIFIED)
        return col + DISCARD_NS_GUESS + 2 * INSTRUCTION_NS
    raise ValueError(program)


def cache_misses(indices, size):
    """Vertices a FIFO post-transform cache of `size` entries shades for an index stream."""
    fifo, held, misses = [], set(), 0
    for i in indices:
        if i in held:
            continue
        misses += 1
        fifo.append(i)
        held.add(i)
        if len(fifo) > size:
            held.discard(fifo.pop(0))
    return misses


_shades = {}


def shades(tris):
    """Vertices a mesh pass over these triangles shades (VERTEX_CACHE)."""
    key = id(tris)
    if key not in _shades:
        _shades[key] = (tris, cache_misses([i for t in tris for i in t], VERTEX_CACHE))
    return _shades[key][1]


MAP_ROWS, MAPS_JOINED = 8, 4   # maps.h GXM_MAP_ROWS, GXM_MAPS_JOINED


def target_scenes(cap):
    """The camera-texture passes gxm.c replay_frame draws a scene for: not one whose target already holds the one clear it is
    (maps.h gxm_target_needs_scene). The frame before is taken to be this one: a map with no caster has been clear since then."""
    held, scenes = {}, []
    for _ in range(2):
        scenes = []
        for t, raster in cap.pass_raster.items():
            draws = [d for d in cap.draws if d.target == t]
            clear = draws[0].colour if len(draws) == 1 and draws[0].kind == CLEAR and draws[0].mask_all else None
            if clear is None or held.get(raster) != clear:
                scenes.append(t)
            held[raster] = clear
    return scenes


def joined_maps(cap, scenes):
    """The passes drawn in the scene of the pass before them (maps.h gxm_maps_joined): 128x128 maps on neighbouring rows, none sampled by a
    draw of the run."""
    sampled = {t: {cap.texture_row[d.texture] for d in cap.draws if d.target == t and d.textured and d.texture in cap.texture_row} for t in scenes}
    later, i = set(), 0
    while i < len(scenes):
        joined, rows, reads = 1, set(), set()
        for n, t in enumerate(scenes[i:i + MAPS_JOINED], 1):
            row = cap.pass_row[t]
            if row < 0 or row in rows:
                break
            rows.add(row)
            reads |= sampled[t]
            if rows & reads:
                break
            if max(rows) - min(rows) + 1 == n:
                joined = n
        later.update(scenes[i + 1:i + joined])
        i += joined
    return later


def cost(cap, passes, params):
    """Per target: vertex ms, fragment ms and the per-pass rows (ms, class)."""
    as_main = cap.as_of == "main"
    out = {}
    scenes = target_scenes(cap) if as_main else list(cap.pass_raster)
    sharing = joined_maps(cap, scenes) if as_main else set()
    for t, plist in passes.items():
        if not plist or t in cap.pass_raster and t not in scenes:
            continue
        frag = 0.0 if t in sharing else params["frame_ms"]
        vert = 0.0 if t in sharing else params["vertex0_ms"]
        rows = []
        for p in plist:
            d = p.draw
            ns = fragment_ns(p.program, p.blend, params, p.features)
            if p.program == "fp" and p.blend == 4 and d.kind == IM3D and as_main:
                ns += halves_ns(p.program, p.features) + \
                    (SUBTRACT_SCALED_INSTRUCTIONS if tuple(map(bool, p.features)) == (True, False, False, False) else SUBTRACT_INSTRUCTIONS) * INSTRUCTION_NS
            f_ms = (p.shaded * ns + p.rasterised * params["isp"]) * 1e-6
            joined = p.batch is not None and rows and rows[-1][3].batch == p.batch
            v_ms = (0.0 if joined else params["draw_us"] * 1e-3) + params["bin_ms"] * p.rasterised / (WIDTH * HEIGHT)
            if d.kind == MESH:
                v_ms += (params["mesh_shade_ns"] + params["mesh_instruction_ns"] * p.instructions) * shades(d.walk) * 1e-6
            frag += f_ms
            vert += v_ms
            rows.append((f_ms + v_ms, f_ms, v_ms, p, klass(p, d)))
        out[t] = (vert, frag, rows)
    if HAZE in out:
        # gxm.c draw_haze: the haze target's scene, its tile setup and store by its area
        vert, frag, rows = out[HAZE]
        w, h = cap.targets[HAZE]
        out[HAZE] = (vert, frag + params["frame_ms"] * (w * h * cap.haze_scenes / (WIDTH * HEIGHT) - 1.0), rows)
    return out


def klass(p, d):
    kind = (d.kind if d.kind != MESH else "skinned" if d.skinned else "rigid") + ("+" + d.extra if d.extra else "")
    if p.program == "seed":
        return p.program
    program = p.program
    if p.features is not None:
        textured, discard, fog, fix = p.features
        program = ("fp" if program == "fp" else program) + "-tex" * textured + "-fog" * fog + "-fix" * fix + "-test" * discard
    feats = [program, "blend" if p.blend else "alpha-alone" if d.mask_alpha else "opaque", "zwrite" if p.depthWrite else "no-zwrite"]
    if p.second:
        feats.append("fail-half")
    return kind + " " + " ".join(feats)


def predict(path, as_of, params, scale, fuse="main", haze="main", haze_fused=True, entry=False):
    cap = path if isinstance(path, Capture) else Capture(path)
    passes = build_passes(cap, as_of, fuse=fuse, haze=haze, haze_fused=haze_fused, entry=entry)
    for t, plist in passes.items():
        rasterise(plist, cap.targets[t], scale)
    return cap, passes, cost(cap, passes, params)


def totals(c):
    main_v, main_f, _ = c[0]
    targets = sum(v + f for t, (v, f, _) in c.items() if t != 0)
    return main_v, main_f, targets


# ---- Calibration ---------------------------------------------------------------------------------------------------------------------------

CAPTURES = Path(os.environ.get("P3VITA_CAPTURES", "captures"))
BENCH_LOG = CAPTURES / "bench.log"
MENU = CAPTURES / "menu-520.p3f"
# name: bench switches, as gxm.c p3gxm_bench's variants (the texture variants change nothing measurable and are left out)
BENCH = {
    "full": {},
    "limit-0-empty-scene": {"limit": 0},
    "limit-1": {"limit": 1},
    "limit-10": {"limit": 10},
    "limit-40": {"limit": 40},
    "no-clears": {"no_clears": True},
    "no-blend": {"no_blend": True},
    "no-depth": {"no_depth": True},
    "no-alpha-fail-pass": {"one_pass": True},
    "fp-textured-no-discard-no-uniforms": {"fp": "textured"},
    "fp-colour-only": {"fp": "colour"},
    "floor-colour-only-one-pass-no-blend": {"fp": "colour", "one_pass": True, "no_blend": True},
}


def bench_measured():
    got = {}
    for line in BENCH_LOG.read_text().splitlines():
        if line.startswith("bench "):
            w = line.split()
            gpu = float(line.split(" gpu ")[1].split("/")[0])
            vertex = float(line.split(" vertex ")[1].split()[0])
            got[w[1].rstrip(":")] = (gpu, vertex)
    return got


def solve(rows, ys):
    """Least squares by the normal equations (few unknowns, no numpy here)."""
    n = len(rows[0])
    a = [[sum(r[i] * r[j] for r in rows) for j in range(n)] for i in range(n)]
    b = [sum(r[i] * y for r, y in zip(rows, ys)) for i in range(n)]
    for c in range(n):
        piv = max(range(c, n), key=lambda r: abs(a[r][c]))
        a[c], a[piv], b[c], b[piv] = a[piv], a[c], b[piv], b[c]
        for r in range(n):
            if r != c and a[c][c] != 0:
                f = a[r][c] / a[c][c]
                a[r] = [x - f * y for x, y in zip(a[r], a[c])]
                b[r] -= f * b[c]
    return [b[i] / a[i][i] if a[i][i] else 0.0 for i in range(n)]


def bench_counts(scale):
    """Per bench variant: the menu capture's passes under its switches, rasterised (as c0f545a / f960ea2 drew it)."""
    cap = Capture(MENU)
    counts = {}
    for name, sw in BENCH.items():
        passes = build_passes(cap, "c0f545a", sw)
        rasterise(passes[0], cap.targets[0], scale)
        counts[name] = passes[0]
    return cap, counts


def fit_bench(scale, verbose=True):
    """Fits the fragment and vertex parameters on the menu bench: F = gpu - vertex, V = vertex."""
    measured = bench_measured()
    cap, counts = bench_counts(scale)
    frag_rows, frag_y, vert_rows, vert_y, names = [], [], [], [], []
    for name, plist in counts.items():
        gpu, vertex = measured[name]
        # unknowns: frame_ms, uber_blend, blend, tex_blend, col_blend; blend's coefficient counts the passes with blending off
        r = [0.0] * 5
        if plist:
            r[0] = 1.0
        for p in plist:
            s = p.shaded * 1e-6
            if p.program == "uber":
                r[1] += s
                if not p.blend:
                    r[2] -= s
            elif p.program == "textured":
                r[3] += s
                if not p.blend:
                    r[2] -= s
            elif p.program == "colour":
                r[4] += s
                if not p.blend:
                    r[2] -= s
        frag_rows.append(r)
        frag_y.append(gpu - vertex - (measured["limit-0-empty-scene"][0] - measured["limit-0-empty-scene"][1]))
        vert_rows.append([1.0, len(plist) * 1e-3, sum(p.rasterised for p in plist) / (WIDTH * HEIGHT)])
        vert_y.append(vertex)
        names.append(name)
    fx = solve(frag_rows, frag_y)
    vx = solve(vert_rows, vert_y)
    empty_f = measured["limit-0-empty-scene"][0] - measured["limit-0-empty-scene"][1]
    params = {"frame_ms": fx[0] + empty_f, "uber_blend": fx[1], "blend": fx[2], "tex_blend": fx[3], "col_blend": fx[4], "isp": 0.0,
              "vertex0_ms": vx[0], "draw_us": vx[1], "bin_ms": vx[2], "mesh_shade_ns": 0.0, "mesh_instruction_ns": 0.0,
              "discard_ns": DISCARD_NS_GUESS, "fused_ns": PARAMS["fused_ns"]}
    if verbose:
        print("menu bench fit (menu-520 as f960ea2/c0f545a drew it; fragment = gpu - vertex):")
        print(f"  {'variant':38} {'passes':>6} {'shaded M':>9} {'gpu ms':>7} {'model':>7} {'err':>6}   {'vertex':>6} {'model':>6}")
        for name, r, y, vr, vy in zip(names, frag_rows, frag_y, vert_rows, vert_y):
            plist = counts[name]
            f_model = sum(a * b for a, b in zip(r, fx)) + empty_f
            v_model = sum(a * b for a, b in zip(vr, vx))
            gpu = measured[name][0]
            model = f_model + v_model
            shaded = sum(p.shaded for p in plist) / 1e6
            print(f"  {name:38} {len(plist):6d} {shaded:9.2f} {gpu:7.2f} {model:7.2f} {100 * (model - gpu) / gpu:5.1f}%   {vy:6.2f} {v_model:6.2f}")
    return params


# The captures and the hardware window each is compared with (c0f545a, P4PC_GXM_DATE=stencil; flips match between the Linux build and the
# Vita: town's `measure` is flip 1240 on both). None: no window holds the captured flip.
SCENES = [
    ("town 1201-1350", "town-stencil", "1201-1350", [CAPTURES / "town-1300.p3f"]),
    ("town 1351-1500", "town-stencil", "1351-1500", [CAPTURES / "town-1420.p3f"]),
    ("battle 2551-2700", "battle-stencil", "2551-2700", [CAPTURES / "battle-2700.p3f"]),
    ("battle 2701-2850", "battle-stencil", "2701-2850", [CAPTURES / "battle-2780.p3f"]),
    ("date94 1351-1500", "date94-stencil", "1351-1500", [CAPTURES / ("date94-%d.p3f" % f) for f in (1370, 1425, 1470)]),
    ("(no window)", "battle-stencil", None, [CAPTURES / "battle-3453.p3f"]),
    ("(no window)", "date94-stencil", None, [CAPTURES / "date94-1583.p3f"]),
]
VERTEX_FIT_SCENE = "town 1351-1500"


def window(run, frames):
    """(gpu mean, gpu p95, vertex mean) of a p3gxm perf window in a hardware run's log."""
    for line in (CAPTURES / f"{run}.log").read_text(errors="replace").splitlines():
        if line.startswith(f"p3gxm: perf frames={frames} "):
            gpu = line.split(" gpu=")[1].split("ms")[0].split("/")
            vertex = line.split(" vertex=")[1].split("ms")[0].split("/")
            return float(gpu[0]), float(gpu[1]), float(vertex[0])
    raise SystemExit(f"no perf window {frames} in {run}")


def mesh_shades(passes):
    """Vertices the main scene's mesh passes shade."""
    return sum(shades(p.draw.walk) for p in passes[0] if p.draw.kind == MESH)


def scene_runs(scale, as_of="c0f545a"):
    runs = []
    for name, run, frames, paths in SCENES:
        caps = []
        for path in paths:
            cap = Capture(path)
            passes = build_passes(cap, as_of)
            for t, plist in passes.items():
                rasterise(plist, cap.targets[t], scale)
            caps.append((cap, passes))
        runs.append((name, run, frames, caps))
    return runs


def calibrate_scenes(params, scale):
    """Fits mesh_instruction_ns on VERTEX_FIT_SCENE's vertex time, mesh_shade_ns held at PARAMS'; every fragment number is a held-out
    prediction from the bench fit. A window with several captures is compared with the mean of their predictions."""
    runs = scene_runs(scale)
    params["mesh_shade_ns"] = PARAMS["mesh_shade_ns"]
    zero = dict(params, mesh_shade_ns=0.0, mesh_instruction_ns=0.0)
    for name, run, frames, caps in runs:
        if name == VERTEX_FIT_SCENE:
            got = window(run, frames)
            v0 = sum(totals(cost(c, p, zero))[0] for c, p in caps) / len(caps)
            shaded = sum(mesh_shades(p) for _, p in caps) / len(caps)
            per_shade = (got[2] - v0) / shaded * 1e6
            params["mesh_instruction_ns"] = (per_shade - params["mesh_shade_ns"]) / GENERIC_INSTRUCTIONS["c0f545a"]
    print(f"scenes at c0f545a (mesh_instruction_ns {params['mesh_instruction_ns']:.2f} fitted on {VERTEX_FIT_SCENE}'s vertex time; "
          "every fragment ms held out):")
    print(f"  {'hardware window':18} {'captures':15} {'gpu':>6} {'p95':>6} {'vertex':>6} | {'model':>6} {'err':>5} {'vertex':>6} {'err':>5} "
          f"{'frag':>6} {'meas':>6} {'err':>5}")
    for name, run, frames, caps in runs:
        per = [totals(cost(c, p, params)) for c, p in caps]
        v = sum(x[0] for x in per) / len(per)
        f = sum(x[1] for x in per) / len(per)
        flips = ",".join(str(c.flip) for c, _ in caps)
        if frames is None:
            print(f"  {name:18} {flips:15} {'-':>6} {'-':>6} {'-':>6} | {v + f:6.1f} {'':>5} {v:6.1f} {'':>5} {f:6.1f}")
            continue
        gpu, p95, vertex = window(run, frames)
        spread = "" if len(per) == 1 else "  (each: " + ", ".join(f"{a + b:.1f}" for a, b, _ in per) + ")"
        print(f"  {name:18} {flips:15} {gpu:6.1f} {p95:6.1f} {vertex:6.1f} | {v + f:6.1f} {100 * (v + f - gpu) / gpu:4.0f}% {v:6.1f} "
              f"{100 * (v - vertex) / vertex:4.0f}% {f:6.1f} {gpu - vertex:6.1f} {100 * (f - gpu + vertex) / (gpu - vertex):4.0f}%{spread}")
    return params


def apply_alpha_counts(cap):
    """Single-pass counts at main, as gxm.c say_alpha_tests prints them (for checking against a replay log)."""
    twice = discard = cannot_fail = cannot_matter = cannot_pass = 0
    for d in cap.draws:
        if d.kind == CLEAR or d.extra:
            continue
        mode, one, _ = alpha_test_main(d.test1, not d.date and d.depthWrite, d.alpha_min, d.alpha_max)
        mode = 2 if d.date and mode == 1 else mode  # gxm.c alpha_test: a DATE draw's passing half alone
        twice += mode == 1
        discard += mode == 2
        cannot_fail += one == 1
        cannot_matter += one == 2
        cannot_pass += one == 3
    return twice, discard, cannot_fail, cannot_matter, cannot_pass


# ---- Report ------------------------------------------------------------------------------------------------------------------------------

def report(path, as_of, params, scale, top, fuse="main", haze="main", haze_fused=True, entry=False):
    if fuse == "main":
        fuse = MAIN_FUSE if as_of == "main" else None
    if haze == "main":
        haze = MAIN_HAZE if as_of == "main" else 0
    cap, passes, c = predict(path, as_of, params, scale, fuse, haze, haze_fused, entry)
    v, f, targets = totals(c)
    tw, dc, cf, cm, cp = apply_alpha_counts(cap)
    fused = sum(d.fused for d in cap.draws) // 2
    print(f"{cap.path.name} (flip {cap.flip}) as of {as_of}" + (f", {fused} stamp and layer pairs fused ({fuse})" if fuse else "") +
          (f" with the haze at 1/{haze} size" if haze else "") + ":")
    print(f"  alpha test at main: {tw} twice, {dc} discard, {cf} once as it cannot fail, {cm} once as it cannot matter, {cp} once as it cannot pass")
    print(f"  main scene: vertex {v:.1f} ms + fragment {f:.1f} ms = {v + f:.1f} ms (the perf line's gpu at c0f545a)")
    print(f"  target scenes ({len(c) - 1}): {targets:.1f} ms; with them {v + f + targets:.1f} ms (GPU time per frame with frames in flight)")
    rows = [r for t in c for r in c[t][2]]
    by_class = {}
    for total, f_ms, v_ms, p, k in rows:
        e = by_class.setdefault(k, [0.0, 0.0, 0, 0.0])
        e[0] += f_ms
        e[1] += v_ms
        e[2] += 1
        e[3] += p.shaded
    print("  per class (fragment ms, vertex ms, passes, shaded M fragments):")
    for k, (f_ms, v_ms, n, sh) in sorted(by_class.items(), key=lambda kv: -(kv[1][0] + kv[1][1])):
        print(f"    {f_ms + v_ms:6.2f} ms  frag {f_ms:6.2f} vert {v_ms:5.2f}  {n:4d} passes {sh / 1e6:6.2f} M  {k}")
    print(f"  top {top} passes:")
    for total, f_ms, v_ms, p, k in sorted(rows, key=lambda r: -r[0])[:top]:
        t = "main" if p.draw.target == 0 else f"target {p.draw.target}"
        print(f"    {total:6.2f} ms  frag {f_ms:5.2f} vert {v_ms:5.2f}  shaded {p.shaded / 1e6:5.2f} M of {p.rasterised / 1e6:5.2f} M  "
              f"{t}: {p.draw.label} [{k}]")
    return v, f, targets, by_class


def table(params, scale):
    """Per capture: measured ms (c0f545a), the model at c0f545a and main, and main's top three classes."""
    rows = [("menu-520", MENU, "bench full", bench_measured()["full"][0])]
    for name, run, frames, paths in SCENES:
        for path in paths:
            rows.append((path.stem, path, f"{run.split('-')[0]} {frames}" if frames else "no window", window(run, frames)[0] if frames else None))
    print("model per capture (ms; main scene = vertex + fragment, the perf line's gpu; +targets = with the target scenes):")
    print(f"  {'capture':12} {'measured':>17} {'c0f545a':>8} {'main':>6} {'+targets':>8} {'no-discard-gain':>15}  top 3 classes at main (ms)")
    flat = dict(params, discard_ns=0.0)
    for name, path, where, got in rows:
        cap = Capture(path)
        old = totals(predict(cap, "c0f545a", params, scale)[2])
        _, _, c = predict(cap, "main", params, scale)
        new = totals(c)
        flat_main = sum(totals(predict(cap, "main", flat, scale)[2]))
        by = {}
        for t in c:
            for total, _, _, _, k in c[t][2]:
                by[k] = by.get(k, 0.0) + total
        top3 = "; ".join(f"{k} {ms:.1f}" for k, ms in sorted(by.items(), key=lambda kv: -kv[1])[:3])
        meas = f"{got:5.1f} {where}" if got is not None else where
        print(f"  {name:12} {meas:>17} {old[0] + old[1]:8.1f} {new[0] + new[1]:6.1f} {sum(new):8.1f} {flat_main:15.1f}  {top3}")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("capture", nargs="?")
    ap.add_argument("--as-of", choices=("c0f545a", "main"), default="main")
    ap.add_argument("--top", type=int, default=10)
    ap.add_argument("--fuse", choices=("main", "off", "raw", "round", "floor"), default="main", help="as built with gxm.c P3GXM_FUSE: "
                    "each fusable stamp and layer pair one draw, its alpha quantised so, or off (default: as main builds, raw)")
    ap.add_argument("--haze-scale", type=int, choices=(0, 2, 4), help="as built with gxm.c P3GXM_HAZE_LOWRES and P3GXM_HAZE_SCALE: the "
                    "haze group drawn on a target 1/N of the frame's width and height and composited, 0 at full size (default: as main "
                    "builds, 4)")
    ap.add_argument("--haze-fused", action=argparse.BooleanOptionalAction, default=True, help="as built with gxm.c P3GXM_HAZE_FUSED: a "
                    "run of fused stamp and layer pairs drawn as a haze group at half size over its bounding box (default: as main builds, on)")
    ap.add_argument("--entry", action="store_true", help="every mesh bucket in RW's order, as on an area's first frame (gxm.c bucket_indices)")
    ap.add_argument("--scale", type=int, default=2, help="one depth sample per SCALE x SCALE pixels (default 2)")
    ap.add_argument("--calibrate", action="store_true", help="refit on the menu bench and the scene windows, and print both fits")
    ap.add_argument("--table", action="store_true", help="every calibration capture: measured, model at c0f545a and main, top classes")
    ap.add_argument("--fused-ns", type=float, nargs="?", const=FUSED_NS, default=0.0, help="ns a fused pair's fragment costs over its texture "
                    f"read and instructions (without a number: {FUSED_NS}, measured by the replay app's fusion probe; default: 0)")
    a = ap.parse_args()
    params = dict(PARAMS)
    if a.calibrate:
        params = calibrate_scenes(fit_bench(a.scale), a.scale)
    params["fused_ns"] = a.fused_ns
    if a.table:
        table(params, a.scale)
    if a.capture:
        report(a.capture, a.as_of, params, a.scale, a.top, None if a.fuse == "off" else a.fuse,
               "main" if a.haze_scale is None else a.haze_scale, a.haze_fused, a.entry)
    elif not a.calibrate and not a.table:
        ap.print_usage()
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main())
