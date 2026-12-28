/* What both renderer builds read of RenderWare's atomics and world sectors, with no graphics API: the geometry view, the skin and
 * HAnim plugins, and the scene's lights. The GL build (p4gl_atomic.c) and the packet build (front/draw_packet.c) share it. */
#ifndef P4RW_ATOMIC_H
#define P4RW_ATOMIC_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "p4pc/gmem.h"

/* RwObject.type of an atomic (rpATOMIC in decomp/include/rw/sky2/rpworld.h). */
#define P4_OBJECT_ATOMIC 1u

/* Retail layout offsets (decomp/include/rw/sky2/rpworld.h, rwcore.h, rwplcore.h). */
#define P4_ATOMIC_PARENT 4         /* RwObject.parent: the RwFrame */
#define P4_CAMERA_PARENT 4         /* RwObject.parent: the RwFrame */
#define P4_MATRIX_FLAGS 12         /* RwMatrix.flags */
#define P4_MATRIX_ORTHONORMAL 3u   /* rwMATRIXTYPEORTHONORMAL */
#define P4_ATOMIC_GEOMETRY 24      /* RpAtomic.geometry */
#define P4_ATOMIC_WORLD_SPHERE 44  /* RpAtomic.worldBoundingSphere (RwSphere) */
#define P4_ATOMIC_PIPELINE 108     /* RpAtomic.pipeline (RxPipeline *), NULL for the default */
#define P4_PIPELINE_ID 48          /* RxPipeline.pluginData: the id it was registered with */
#define P4_PIPELINE_SKIN_GENERIC 0x11002
#define P4_FRAME_LTM 80            /* RwFrame.ltm (RwMatrix) */
#define P4_GEOM_FLAGS 8           /* RpGeometry.flags: rpGEOMETRYLIGHT 0x20, rpGEOMETRYNORMALS 0x10 */
#define P4_GEOM_LOCKED 12          /* RpGeometry.lockedSinceLastInst (u16) */
#define P4_GEOM_NUMTRIANGLES 16    /* RpGeometry.numTriangles */
#define P4_GEOM_NUMVERTICES 20     /* RpGeometry.numVertices */
#define P4_GEOM_MATERIALS 32       /* RpGeometry.matList.materials (RpMaterial **) */
#define P4_GEOM_NUMMATERIALS 36    /* RpGeometry.matList.numMaterials */
#define P4_GEOM_TRIANGLES 44       /* RpGeometry.triangles (RpTriangle *) */
#define P4_GEOM_PRELIT 48          /* RpGeometry.preLitLum (RwRGBA *) */
#define P4_GEOM_TEXCOORDS 52       /* RpGeometry.texCoords[0] (RwTexCoords *) */
#define P4_GEOM_MESH 84            /* RpGeometry.mesh (RpMeshHeader *) */
#define P4_GEOM_MORPHTARGET 92     /* RpGeometry.morphTarget[0] (RpMorphTarget *) */
#define P4_MORPH_VERTS 20          /* RpMorphTarget.verts (RwV3d *) */
#define P4_MORPH_NORMALS 24        /* RpMorphTarget.normals (RwV3d *) */
#define P4_MATERIAL_TEXTURE 0      /* RpMaterial.texture (RwTexture *) */
#define P4_MATERIAL_COLOR 4        /* RpMaterial.color (RwRGBA) */
#define P4_TEXTURE_RASTER 0        /* RwTexture.raster (RwRaster *) */
#define P4_TEXTURE_SAMPLER 80      /* RwTexture.filterAddressing */
#define P4_FILTER_MIPNEAREST 3u    /* RwTextureFilterMode: the first of the four that read mip levels */
#define P4_CAMERA_PROJECTION 20    /* RwCamera.projectionType */
#define P4_CAMERA_PERSPECTIVE 1
#define P4_CAMERA_NEAR 128         /* RwCamera.nearPlane */
#define P4_TRIANGLE_SIZE 8         /* RpTriangle: vertIndex[3] u16, matIndex i16 */
#define P4_TRIANGLE_MAT 6
#define P4_ATOMIC_MAX_MATERIALS 4096

/* Retail structs are read at byte offsets through memcpy: the offsets are not all aligned to the host type,
 * and a pointer field is a 4-byte guest address that P4_G2H turns into a host pointer. */
static inline const void *ptr_at(const void *base, size_t off)
{
    uint32_t value;

    memcpy(&value, (const uint8_t *)base + off, sizeof value);
    return P4_G2H(value);
}

static inline int32_t i32_at(const void *base, size_t off)
{
    int32_t value;

    memcpy(&value, (const uint8_t *)base + off, sizeof value);
    return value;
}

static inline uint16_t u16_at(const void *base, size_t off)
{
    uint16_t value;

    memcpy(&value, (const uint8_t *)base + off, sizeof value);
    return value;
}

static inline float f32_at(const void *base, size_t off)
{
    float value;

    memcpy(&value, (const uint8_t *)base + off, sizeof value);
    return value;
}

/* What the cache and the draw read of an RpGeometry (with its morph target 0) or of an RpWorldSector. A world sector holds the same
 * arrays (vertices, normals, texCoords[0], preLitLum) but no triangle list worth bucketing by material: its RpMeshHeader groups the
 * strips (rpMESHHEADERTRISTRIP) or lists per material, and the RpMesh entries carry the RpMaterial. */
typedef struct P4GeomView {
    int32_t numVertices;
    int32_t numTriangles;
    int32_t numMaterials;  /* RpGeometry.matList.numMaterials, or the number of meshes of a sector */
    const void *triangles; /* RpGeometry.triangles; for a sector the mesh header, the cache key */
    const void *mesh;      /* the sector's RpMeshHeader, NULL for a geometry */
    const void *meshHeader; /* a geometry's RpMeshHeader, whose strips are what is drawn; NULL while its triangles are locked, and for a sector */
    const void *prelit;
    const void *uv;
    const void *uv2;
    const void *verts;
    const void *normals;
    int32_t flags;
    uint32_t locked;
    uint16_t *lockedAddr; /* RpGeometry.lockedSinceLastInst of a geometry (NULL for a sector), cleared once the cache entry has taken the vertices */
    const void *matBase; /* material k is the guest pointer at matBase + matStride * k + matOff */
    size_t matStride;
    size_t matOff;
} P4GeomView;

#define P4_SECTOR_TYPE_ATOMIC 0xFF /* RpWorldSector.type = -1 (a leaf), the first byte of the object */
#define P4_SECTOR_VERTICES 8
#define P4_SECTOR_NORMALS 12
#define P4_SECTOR_TEXCOORDS 16
#define P4_SECTOR_PRELIT 48
#define P4_SECTOR_MESH 120
#define P4_SECTOR_NUMVERTICES 130
#define P4_SECTOR_NUMTRIANGLES 132
#define P4_MESHHEADER_FLAGS 0
#define P4_MESHHEADER_NUMMESHES 4
#define P4_MESHHEADER_FIRSTMESH 12
#define P4_MESHHEADER_SIZE 16
#define P4_MESH_INDICES 0
#define P4_MESH_NUMINDICES 4
#define P4_MESH_MATERIAL 8
#define P4_MESH_SIZE 12
#define P4_MESHHEADER_TRISTRIP 1
#define P4_MESHHEADER_TRIFAN 2
#define P4_MESHHEADER_NOT_TRIANGLES 0x11C /* line lists, polylines, points, and meshes without indices */

/* CPU skinning (the skin plugin 0x116 and the HAnim hierarchy). The skin of a geometry is the pointer at
 * geometry + the plugin offset the retail registration stored at 0x0095DE18; the hierarchy of an atomic is
 * the pointer at atomic + the offset at 0x0095DE14. RpSkin: +0 numBones, +0x0C the skin-to-bone matrices
 * (RwMatrix, 64 bytes each), +0x14 the vertex bone index words (four bytes), +0x18 the vertex weights (four
 * floats; the sky preparation, func_0048a4b0, put a matrix-cache offset in the low ten bits of each, which is an
 * error of about 1e-4). RpHAnimHierarchy: +4 numNodes, +8 the node matrices (world space: the game sets the
 * update-LTMs flag and not the local-space one). A bone index is a node index. A vertex is the weighted sum of
 * pos * skinToBone[i] * node[i] (row vectors), so the skinned geometry is in world space and is drawn with an
 * identity object matrix. */
#define P4_SKIN_PLUGIN_GEOM_ADDR 0x0095DE18u
#define P4_SKIN_PLUGIN_ATOMIC_ADDR 0x0095DE14u
#define P4_SKIN_NUMBONES 0
#define P4_SKIN_MATRICES 0x0C
#define P4_SKIN_INDICES 0x14
#define P4_SKIN_WEIGHTS 0x18
#define P4_HANIM_NUMNODES 4
#define P4_HANIM_MATRICES 8
#define P4_MAX_BONES 256

typedef struct P4Lights {
    float amb[3];
    int numDir;
    float at[2][3];
    float col[2][3];
} P4Lights;

extern P4Lights p4rw_lights;

void p4rw_view_geometry(P4GeomView *v, const void *geometry, const void *morph);

/* An atomic's world bounding sphere, centre and radius, as RpAtomicGetWorldBoundingSphere brings it up to date. */
void p4rw_atomic_sphere(const void *atomic, float sphere[4]);
/* Returns 0 when the sector has no vertices or no mesh header to draw from. */
int p4rw_view_sector(P4GeomView *v, const void *sector);
const void *p4rw_view_material(const P4GeomView *v, uint32_t b);
/* The order in which the PS2 draws the numMaterials + 1 buckets: that of the meshes in the geometry's mesh header, which is not always the material
 * list's. RenderWare's mesh sort puts the transparent materials last: the school doors' reflection is the first material and the last mesh, blended
 * over the glass behind it. A bucket without a mesh comes after the others. */
void p4rw_draw_order(const P4GeomView *v, uint16_t *order);
const void *p4rw_skin_of(const void *geometry);
const void *p4rw_hierarchy_of(const void *atomic);
/* Fills p4rw_lights: the summed ambient light and up to two directional lights linked into the world, of the lights
 * that light atomics (world 0) or world sectors (1). */
void p4rw_gather_lights(int world);

/* RpMatFX (p4rw_atomic.c has the record's layout): the plugin offset's address, the record's words, the effect kinds. */
#define P4_MATFX_PLUGIN_ADDR 0x007CE738u
#define P4_MATFX_SLOT_SIZE 0x40
#define P4_MATFX_SLOT_TYPE 0x20
#define P4_MATFX_EFFECTS 0x80
#define P4_MATFX_UVTRANSFORM 5
#define P4_MATFX_DUALUVTRANSFORM 6
#define P4_MATFX_DUALTEXTURE 4
#define P4_MATFX_ENVMAP 2
#define P4_MATFX_ENV_ALPHA 0x28
#define P4_MATFX_ENV_FIX 0x2C
#define P4_GS_ALPHA_ADD_FIX 0x68u
#define P4_GS_ALPHA_ADD_BY_FRAME 0x58u /* Cs * Ad + Cd: a material that keeps its gloss in the frame's alpha */

enum { P4_ENV_NONE = 0, P4_ENV_ADDS, P4_ENV_ADDS_BY_FRAME }; /* p4rw_matfx_env */

const uint8_t *p4rw_matfx_record(const void *mat);
void p4rw_matfx_uv(const void *mat, float uv[3][2]);
int p4rw_matfx_dual(const void *mat, const void **texture, uint32_t *src, uint32_t *dst, float uv[3][2]);
int p4rw_matfx_env(const void *mat, const void **texture, float *coefficient);
void p4rw_mesh_drawn(const void *mat, int effectPasses);
/* Whether the pipeline of an atomic or world sector draws the passes of its materials' effects (p4rw_matfx_dual, p4rw_matfx_env). */
int p4rw_draws_effect_passes(const void *atomic);
/* The rows along which the environment pass looks a world normal up (P4GL_ENV_UV): the camera frame's right and up rows, with the scale of the atomic's
 * own LTM taken out as retail does (0x0046B060 orthonormalises that matrix, so a scale inside the bones stays). The atomic's frame is up to date. */
void p4rw_env_rows(const void *atomic, const void *camera, float rows[2][3]);
/* The guest address of an RwTexture's raster, 0 for none. */
uint32_t p4rw_raster_guest_of(const void *texture);
uint32_t p4rw_mesh_raster(const void *texture);
void *p4rw_texture_set_mip_k(void *texture, float k);
/* Records the material's P4PKT_MATERIAL packet (colour, surface, matfx) for the next mesh draw. effectPasses: p4rw_draws_effect_passes of the atomic. */
void p4rw_packet_material(const void *mat, int effectPasses, const void *atomic);

typedef struct {
    uint32_t idx[3];
    uint32_t bucket;
} P4Tri;

/* The triangles of a geometry (by material) or a sector (by mesh) in the order the PS2 draws them within a bucket, malloc'd into *out (the caller frees it). Returns the count, or -1. */
int32_t p4rw_gather_triangles(const P4GeomView *g, P4Tri **out);

#endif
