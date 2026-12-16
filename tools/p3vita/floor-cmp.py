#!/usr/bin/env python3
"""Compares the mesh draws of two format-4 captures field by field, in record order: material and dual raster checksums, UV transforms,
state, geometry array checksums. floor-cmp.py A.p3f B.p3f [sector] (sector: world-sector draws only)"""
import struct, sys, zlib
SECTORS_ONLY = len(sys.argv) > 3

def crc(b): return "%08x" % zlib.crc32(b)

def parse(path):
    d = open(path, "rb").read()
    o, n, assets, draws, mat = 0, 0, {}, [], None
    while o + 8 <= len(d):
        tag, size = struct.unpack_from("<II", d, o); p = o + 8; o = p + size
        if tag == 13:
            h = struct.unpack_from("<I4i5I", d, p); pb, pal = h[8], h[9]
            px = d[p + 72:p + 72 + pb]; pl = d[p + 72 + pb:p + 72 + pb + pal]
            assets[n] = ("raster", "%dx%d d%d s%d type %x fmt %x flags %x" % h[1:8], crc(px), crc(pl)); n += 1
        elif tag == 14:
            h = struct.unpack_from("<15I", d, p); a = p + 92; arr = []
            for sz in list(h[5:11]) + list(h[12:15]):
                arr.append(d[a:a + sz]); a += sz
            assets[n] = ("geometry", "%dv %dt %dm flags %x sector %d" % h[:5], {"pos": crc(arr[0]), "nrm": crc(arr[1]), "uv": crc(arr[2]), "uv2": crc(arr[3]) if arr[3] else "-", "prelit": crc(arr[4]), "tri": crc(arr[5])}); n += 1
        elif tag == 16:
            mat = struct.unpack_from("<II3fI6fIIII6fIfII", d, p)
        elif tag == 8:
            st = struct.unpack_from("<8B12I", d, p)
            geo, mguest, mi, ic, sector, bc = struct.unpack_from("<6I", d, p + 68)
            if sector or not SECTORS_ONLY:
                draws.append((st, geo, mi, ic, mat, struct.unpack_from("<16f", d, p + 92)))
            mat = None
    return assets, draws

def raster(assets, i):
    if i == 0xffffffff: return ("none",)
    a = assets.get(i); return a[1:] if a else ("MISSING %d" % i,)

def describe(assets, dr):
    st, geo, mi, ic, mat, world = dr
    g = assets.get(geo)
    f = {}
    names = "zTest zWrite cull vertexAlpha srcBlend dstBlend fog date alpha1 test1 frameMask texture filter addressU addressV fogColor materialColour alphaFix r0 r1".split()
    for k, v in zip(names, st):
        if k != "texture": f["state." + k] = "%x" % v
    f["base raster"] = raster(assets, st[11])
    f["geometry"] = g[1] if g else "MISSING"
    if g:
        for k, v in g[2].items(): f["geometry." + k] = v
    f["materialIndex/indexCount"] = (mi, ic)
    if mat:
        f["material.colour"] = "%08x" % mat[1]
        f["material.surface"] = tuple(round(x, 4) for x in mat[2:5])
        f["material.effects"] = mat[5]
        f["material.uv"] = tuple(round(x, 5) for x in mat[6:12])
        f["dual raster"] = raster(assets, mat[12])
        f["dual blend"] = (mat[13], mat[14]); f["dual sampler"] = "%x" % mat[15]
        f["material.dualUv"] = tuple(round(x, 5) for x in mat[16:22])
        f["env raster"] = raster(assets, mat[22]); f["env"] = (round(mat[23], 4), "%x" % mat[24], "%x" % mat[25])
    else:
        f["material"] = "none"
    return f

aa, da = parse(sys.argv[1]); ab, db = parse(sys.argv[2])
print("mesh draws: %s %d, %s %d" % (sys.argv[1], len(da), sys.argv[2], len(db)))
diffs = {}
for i in range(max(len(da), len(db))):
    if i >= len(da) or i >= len(db): print("draw %d only in one" % i); continue
    fa, fb = describe(aa, da[i]), describe(ab, db[i])
    for k in sorted(set(fa) | set(fb)):
        if fa.get(k) != fb.get(k):
            diffs.setdefault(k, []).append(i)
            print("draw %d geom %s: %s\n   A %s\n   B %s" % (i, fa.get("geometry"), k, fa.get(k), fb.get(k)))
print("fields differing (draw count):", {k: len(v) for k, v in diffs.items()})
