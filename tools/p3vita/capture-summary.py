#!/usr/bin/env python3
"""Summarises a frame capture of src/render/packet (p4pkt.h): records per kind, draws per target, assets, bytes, distinct state keys."""
import collections, struct, sys

KINDS = ["", "file", "frame_begin", "target_begin", "target_end", "clear", "camera", "lights", "draw_mesh", "draw_im2d", "draw_im3d",
         "draw_ptank", "present", "raster", "geometry", "frame_end", "material"]
DRAWS = {8, 9, 10}

def main(path):
    data = open(path, "rb").read()
    kinds, kbytes = collections.Counter(), collections.Counter()
    per_target, keys, stack, date = collections.Counter(), set(), ["main"], 0
    groups, open_group, pixel_bytes, palette_bytes, bones = [], None, 0, 0, 0
    off, cost = 0, None
    effects, lights = collections.Counter(), []
    asset_no, geoms, mesh_draws = 0, {}, collections.Counter()
    rasters, mesh_tex, im3d, im2d = {}, collections.Counter(), [], collections.Counter()
    canvas = struct.unpack_from("<II", data, 8 + 12)
    # the GXM renderer's full-target passes (gxm.c draw_pass): per target, the stencil route's seed quad before each run of DATE draws,
    # a quad per clear (the frame's own start clear too), and the feedback draws (samples_frame_1to1)
    full = collections.defaultdict(collections.Counter)
    seeded = {}
    while off + 8 <= len(data):
        tag, size = struct.unpack_from("<II", data, off)
        body = data[off + 8:off + 8 + size]
        off += 8 + size
        kinds[KINDS[tag]] += 1
        kbytes[KINDS[tag]] += 8 + size
        if tag == 3:
            raster = struct.unpack_from("<I", body)[0]
            stack.append("main" if raster == 0xffffffff else "raster%d" % raster)
            seeded[stack[-1]] = False
        elif tag == 4 and len(stack) > 1:
            stack.pop()
        elif tag in DRAWS:
            zt, zw, cull, va, sb, db, fog, dt, a1, t1, fm, tex = struct.unpack_from("<8B4I", body)
            per_target[stack[-1]] += 1
            date += dt
            if dt and not seeded.get(stack[-1]):
                full[stack[-1]]["seeds"] += 1
            seeded[stack[-1]] = bool(dt)
            if tag == 9 and feedback(body, rasters, canvas_of(stack[-1], rasters, canvas)):
                full[stack[-1]]["feedback"] += 1
            keys.add((tag, tex != 0xffffffff, a1, t1, fm, fog))
            # a DATE group: an alpha-only write (frame mask keeps RGB), then the draws that test destination alpha (TEST_1.DATE, bit 14)
            if fm == 0x00ffffff:
                open_group = [0]
                groups.append(open_group)
            elif t1 & 0x4000 and open_group is not None:
                open_group[0] += 1
            filt, au, av, _, colour, fix = struct.unpack_from("<6I", body, 24)
            if tag == 8:
                mesh_tex[(tex, filt, au, av, cull)] += 1
            elif tag == 9:
                im2d[(tex, filt, au, av, a1, t1, zt, zw, cull)] += 1
            elif tag == 10:
                im3d.append((tex, filt, au, av, a1, fix, t1, zt, zw, cull, colour))
            if tag == 8:
                mesh_draws[struct.unpack_from("<I", body, 68)[0]] += 1
                bones += struct.unpack_from("<I", body, 68 + 20)[0]  # P4PktState is 68 bytes
        elif tag in (2, 5):
            full[stack[-1]]["clears"] += 1
            seeded[stack[-1]] = False
        elif tag == 14:
            vc, tc, mc, _, sector = struct.unpack_from("<5I", body)
            geoms[asset_no] = (vc, tc, mc, sector, struct.unpack_from("<I", body, 40)[0])
            asset_no += 1
        elif tag == 13:
            rasters[asset_no] = struct.unpack_from("<5i", body, 4) + struct.unpack_from("<I", body, 32)
            asset_no += 1
            pb, pal = struct.unpack_from("<II", body, 32)
            pixel_bytes += pb
            palette_bytes += pal
        elif tag == 7:
            amb = struct.unpack_from("<3f", body)
            lights.append((tuple(round(v, 3) for v in amb), struct.unpack_from("<I", body, 12)[0]))
        elif tag == 16:
            fx, = struct.unpack_from("<I", body, 20)
            dual, = struct.unpack_from("<I", body, 48)
            env, = struct.unpack_from("<I", body, 84)
            effects["fx%d%s%s" % (fx, " dual" if dual != 0xffffffff else "", " env" if env != 0xffffffff else "")] += 1
        elif tag == 15:
            cost = struct.unpack_from("<IIIIQQQQ", body)
    print("capture", path, len(data), "bytes")
    for k in KINDS[1:]:
        if kinds[k]:
            print("  %-13s %5d records %9d bytes" % (k, kinds[k], kbytes[k]))
    print("draws per target:", dict(per_target))
    print("assets: %d rasters %d bytes, %d geometries %d bytes" % (kinds["raster"], kbytes["raster"], kinds["geometry"], kbytes["geometry"]))
    print("raster pixels %d bytes, palettes %d bytes; bone matrices in draws: %d" % (pixel_bytes, palette_bytes, bones))
    print("geometries (asset: vertices, triangles, materials or meshes, sector, triangle bytes, mesh draws):")
    for a, (vc, tc, mc, sector, tb) in sorted(geoms.items()):
        print("  %3d: %5d v %5d t %3d m %s %6d B, %d draws" % (a, vc, tc, mc, "sector" if sector else "atomic", tb, mesh_draws[a]))
    empty = [a for a, g in geoms.items() if g[1] == 0 or g[4] == 0]
    print("geometries with no triangles:", empty)
    def raster_name(t):
        if t == 0xffffffff:
            return "none"
        w, h, d = rasters.get(t, (0, 0, 0))[:3]
        return "%d (%dx%d d%d)" % (t, w, h, d)
    print("mesh draws per texture (raster, filter, address U V, cull):")
    for (t, f, u, v, c), n in sorted(mesh_tex.items(), key=lambda kv: -kv[1]):
        print("  %3d draws: raster %s filter %d address %d %d cull %d" % (n, raster_name(t), f, u, v, c))
    print("im3d draws (raster, filter, address, ALPHA, FIX, TEST, zt zw, cull, material colour):")
    for t, f, u, v, a, fix, tst, zt, zw, c, col in im3d:
        print("  raster %s filter %d address %d %d alpha %08x fix %02x test %05x z %d%d cull %d colour %08x" % (raster_name(t), f, u, v, a, fix, tst, zt, zw, c, col))
    print("im2d draws per state (raster, filter, address, ALPHA, TEST, zt zw, cull):")
    for (t, f, u, v, a, tst, zt, zw, c), n in sorted(im2d.items(), key=lambda kv: -kv[1]):
        print("  %3d draws: raster %s filter %d address %d %d alpha %08x test %05x z %d%d cull %d" % (n, raster_name(t), f, u, v, a, tst, zt, zw, c))
    print("draws with the DATE flag:", date)
    print("light sets (ambient, directional count):", lights)
    print("materials by RpMatFX effect (with a dual or env texture):", dict(effects))
    print("render targets (canvas %dx%d):" % canvas, ", ".join("%s %dx%d" % ((t,) + canvas_of(t, rasters, canvas)) for t in per_target))
    print("GXM full-target passes per target (stencil DATE seeds, feedback draws, clears):",
          {t: dict(c) for t, c in full.items()}, "total", dict(sum(full.values(), collections.Counter())))
    tested = [g[0] for g in groups if g[0]]
    print("DATE groups (alpha-only write, then draws testing it): %d, tested draws %s; alpha-only writes with no test after: %d"
          % (len(tested), tested, len(groups) - len(tested)))
    print("distinct state keys (kind, textured, ALPHA_1, TEST_1, frame mask, fog):", len(keys))
    if cost:
        records, draws, _, assets, ns, instr, ans, ainstr = cost
        print("front half: %d records, %d draws, %d assets, %.3f ms thread CPU, %d instructions" % (records, draws, assets, ns / 1e6, instr))
        print("  first-sight assets (digest, copy): %.3f ms, %d instructions" % (ans / 1e6, ainstr))
        print("  packet writing (the rest): %.3f ms, %d instructions, %.0f per draw" % ((ns - ans) / 1e6, instr - ainstr, (instr - ainstr) / max(draws, 1)))
        print("  steady state on the Vita (all assets seen, 1.38 CPI at 333 MHz): %.2f ms" % ((instr - ainstr) * 1.38 / 333e6 * 1e3))

def canvas_of(target, rasters, canvas):
    if target == "main":
        return canvas
    return tuple(rasters.get(int(target[6:]), (0, 0))[:2])

def feedback(body, rasters, canvas):
    """gxm.c samples_frame_1to1: an Im2D draw sampling a frame raster (32-bit, no pixels, not a camera texture) at the pixel it covers."""
    alpha1, test1, fm, tex = struct.unpack_from("<4I", body, 8)
    w, h, depth, _, kind, pixel_bytes = rasters.get(tex, (0, 0, 0, 0, 0, 1))
    if pixel_bytes != 0 or depth != 32 or (kind & 7) == 5 and 0 < w <= 960 and 0 < h <= 544:
        return False
    vertex_count, vertex_size = struct.unpack_from("<2I", body, 72)
    for i in range(vertex_count):
        x, y, _, _, u, v = struct.unpack_from("<6f", body, 88 + i * vertex_size)
        if abs(u * canvas[0] - x) > 1 / 16 or abs(v * canvas[1] - y) > 1 / 16:
            return False
    every_fragment = (test1 & 1) == 0 or (((test1 >> 1) & 7) == 0 and ((test1 >> 12) & 3) == 1)
    return (alpha1 & 0xff) == 0x58 and every_fragment and fm == 0

if __name__ == "__main__":
    main(sys.argv[1])
