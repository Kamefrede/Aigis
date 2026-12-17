#!/usr/bin/env python3
"""Host tests for tools/gen_port.py's local-size guards (Izanagi bc80f7d2ea, b0576513c3, 238f2eb9d2, 6acc30a5e9).

Synthetic source text only: no decomp checkout. Run from the repo root:
  python3 tools/p3/tests/gen_port_local_checks_test.py
"""
import pathlib
import sys
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "tools"))
import gen_port  # noqa: E402


class LocalGuardTest(unittest.TestCase):
    def test_vec3_out_writers(self):
        short = ("void f(u8 *unit)\n{\n    struct { f32 a[2]; f32 centre[2]; } frame;\n    f32 ok[3];\n"
                 "    btlUnitGetAttachedSphereCenter(unit, frame.centre);\n"
                 "    btlUnitGetSphereWorldCenter(unit, ok);\n"
                 "    btlUnitGetGridSphereCenterTowardTarget(unit, unit, &frame.a[0]);\n}\n")
        found = gen_port.vec3_out_overflows(short)
        self.assertEqual([(f[1], f[2]) for f in found], [("btlUnitGetAttachedSphereCenter", "frame.centre"),
                                                         ("btlUnitGetGridSphereCenterTowardTarget", "&frame.a[0]")])
        other = ("extern void btlUnitGetAttachedSphereCenter(u8 *context, f32 *value);\n"
                 "void g(u8 *u)\n{\n    f32 c[2];\n    c[0] = 0.0f;\n}\n"
                 "void h(u8 *u)\n{\n    f32 c[4];\n    btlUnitGetAttachedSphereCenter(u, c);\n}\n")
        self.assertEqual(gen_port.vec3_out_overflows(other), [])

    def test_local_overlays(self):
        types = gen_port.collect_sized_types(
            "typedef struct {\n    f32 value[3];\n} Vec3F;\ntypedef union {\n    Vec3F v;\n    s64 a;\n} Wide;\n", {})
        self.assertEqual(types["Vec3F"], (12, 4))
        self.assertEqual(types["Wide"][0], 16)
        short = ("void f(void)\n{\n    s64 small;\n    f32 ok[3];\n    ((Vec3F *)&small)->value[2] = 1.0f;\n"
                 "    ((Vec3F *)&ok)->value[2] = 1.0f;\n    mdlEffectSetChildPositionVec(0, (f32 *)((void*)&small));\n"
                 "    mdlEffectGetPosition(0, ok);\n    *(f32 *)&small = 1.0f;\n    x = ((f32 *)&small)[2];\n}\n")
        found = gen_port.local_overlay_overflows(short, types)
        self.assertEqual(sorted((f[1], f[3]) for f in found),
                         [("small", "Vec3F"), ("small", "f32[2]"), ("small", "mdlEffectSetChildPositionVec")])

    def test_local_writers(self):
        short = ("void f(u8 *model, RwMatrix *m)\n{\n    u8 half[0x30];\n    u8 whole[0x40];\n    f32 pair[2];\n"
                 "    f32 quat[4];\n    RwV3d v;\n    mdlCopyIndexedMatrix(model, 0, half);\n"
                 "    mdlCopyIndexedMatrix(model, 0, whole);\n    btlTargetBlendVectors(quat, pair, &v);\n"
                 "    btlTargetBlendVectors(quat, &v, &v);\n    RtQuatTransformVectors(&v, &v, 2, quat);\n"
                 "    RtQuatTransformVectors(&v, &v, 1, quat);\n    RwMatrixMultiply(m, half, whole);\n}\n")
        found = gen_port.local_writer_overflows(short)
        self.assertEqual([(f[2], f[3], f[4], f[5], f[6]) for f in found],
                         [("mdlCopyIndexedMatrix", 2, "half", 48, 64),
                          ("btlTargetBlendVectors", 1, "pair", 8, 12),
                          ("RtQuatTransformVectors", 0, "v", 12, 24),
                          ("RtQuatTransformVectors", 1, "v", 12, 24),
                          ("RwMatrixMultiply", 1, "half", 48, 64)])

    def test_anonymous_struct_and_block_ops(self):
        text = ("void f(u8 *model)\n{\n    struct { f32 a[4]; f32 b[2]; } s;\n    f32 scratch[2];\n"
                "    memcpy(&s, model, 32);\n    memset(scratch, 0, 16);\n"
                "    memset(&s, 0, 24);\n    mdlCopyIndexedMatrix(model, 0, s);\n}\n")
        found = [(f[2], f[4], f[5], f[6]) for f in gen_port.local_writer_overflows(text)]
        self.assertIn(("memcpy", "s", 24, 32), found)
        self.assertIn(("memset", "scratch", 8, 16), found)
        self.assertIn(("mdlCopyIndexedMatrix", "s", 24, 64), found)
        self.assertNotIn(("memset", "s", 24, 24), found)


if __name__ == "__main__":
    unittest.main()
