/* Where the original's vertex units cut an atomic's triangles before the GS sees them. A colour goes straight across the screen between a
 * triangle's corners there, so where the triangle was cut shows. An atomic whose world bounding sphere lies wholly within the near and far
 * planes and the GS's 4096 pixels is drawn whole, also past the picture's edge; any other has every triangle cut at the near and far planes
 * and 5 pixels outside the picture. In 640x448 that is 325 and 229 pixels from the middle. A 16:9 picture is the same 640 pixels over a wider
 * view, so its edge is its own, |x| = w in clip space, as the 4:3 one's. */
#ifndef P4VIEWCUT_H
#define P4VIEWCUT_H

/* A point of clip space is within plane k when reach * w + side * pos[axis] >= 0; `whole` is the reach the sphere is held against. */
enum { P4_VIEW_NEAR, P4_VIEW_FAR, P4_VIEW_PLANES = 6 };
#define P4_VIEW_NEAR_BIT (1u << P4_VIEW_NEAR)
#define P4_VIEW_ALL_BITS ((1u << P4_VIEW_PLANES) - 1u)
typedef struct {
    int axis;
    float side, reach, whole;
} P4ViewPlane;
static const P4ViewPlane kP4ViewPlane[P4_VIEW_PLANES] = {
    {2, 1.0f, 1.0f, 1.0f},
    {2, -1.0f, 1.0f, 1.0f},
    {1, 1.0f, 229.0f / 224.0f, 1823.94f / 224.0f},
    {1, -1.0f, 229.0f / 224.0f, 1823.94f / 224.0f},
    {0, 1.0f, 325.0f / 320.0f, 1727.94f / 320.0f},
    {0, -1.0f, 325.0f / 320.0f, 1727.94f / 320.0f},
};

/* The plane over positions that the clip matrix's rows take to clip space: x, y, z and what is added. */
static inline void p4_view_plane(const float rows[16], const P4ViewPlane *p, float reach, float plane[4])
{
    for (int i = 0; i < 4; i++) plane[i] = reach * rows[12 + i] + p->side * rows[p->axis * 4 + i];
}

/* The planes an atomic's triangles are cut at, a bit each: its world bounding sphere (centre, radius) seen through world to clip rows. A
 * radius of 0 is no sphere (a world sector, a skinned mesh), cut at the near plane alone. */
static inline unsigned p4_view_cut(const float sphere[4], const float rows[16])
{
    const float r = sphere[3];
    if (!(r > 0.0f)) return P4_VIEW_NEAR_BIT;
    for (int k = 0; k < P4_VIEW_PLANES; k++) {
        float n[4];
        p4_view_plane(rows, &kP4ViewPlane[k], kP4ViewPlane[k].whole, n);
        const float within = n[0] * sphere[0] + n[1] * sphere[1] + n[2] * sphere[2] + n[3];
        if (within < 0.0f || within * within < r * r * (n[0] * n[0] + n[1] * n[1] + n[2] * n[2])) return P4_VIEW_ALL_BITS;
    }
    return P4_VIEW_NEAR_BIT;
}

#endif
