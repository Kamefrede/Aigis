/* The packet stream between the renderer's front half (reads RW and game structures, no graphics API) and its back half (GXM on the
 * Vita). A capture file is these
 * records, little-endian: P4PktChunk {tag, size} then size bytes of payload. Assets are defined once (P4PKT_RASTER, P4PKT_GEOMETRY) and
 * referenced by index; an index of P4PKT_NONE means none. */
#ifndef P4PKT_H
#define P4PKT_H

#include <stddef.h>
#include <stdint.h>

#define P4PKT_MAGIC 0x50334650u /* "PF3P" */
#define P4PKT_VERSION 6u
#define P4PKT_NONE 0xffffffffu

/* Records sit on 4-byte boundaries. A plain uint64_t field lets the compiler assume 8 and emit an aligned NEON store, which faults on the
 * Vita's CPU (Vita3K and x86 let it pass). Every 64-bit field in a record is this type. */
typedef uint64_t P4PktU64 __attribute__((aligned(4)));

enum P4PktTag {
    P4PKT_FILE = 1,      /* P4PktFile */
    P4PKT_FRAME_BEGIN,   /* P4PktFrameBegin */
    P4PKT_TARGET_BEGIN,  /* P4PktTarget */
    P4PKT_TARGET_END,    /* P4PktTarget */
    P4PKT_CLEAR,         /* P4PktClear */
    P4PKT_CAMERA,        /* P4PktCamera */
    P4PKT_LIGHTS,        /* P4PktLights: the scene's lights, emitted when they change, before the draw they light */
    P4PKT_DRAW_MESH,     /* P4PktDrawMesh */
    P4PKT_DRAW_IM2D,     /* P4PktDrawIm */
    P4PKT_DRAW_IM3D,     /* P4PktDrawIm */
    P4PKT_DRAW_PTANK,    /* reserved: PTank reaches the back half through Im3D today */
    P4PKT_PRESENT,       /* P4PktPresent */
    P4PKT_RASTER,        /* P4PktRaster, pixels, palette */
    P4PKT_GEOMETRY,      /* P4PktGeometry, then its arrays in the order of the fields */
    P4PKT_FRAME_END,     /* P4PktFrameEnd: the front half's own cost */
    P4PKT_MATERIAL,      /* P4PktMaterial: the material of the P4PKT_DRAW_MESH that follows it */
    P4PKT_RELEASE,       /* P4PktRelease: no key holds the asset any more; no later record references its index (version 5) */
    P4PKT_TAG_COUNT
};

typedef struct { uint32_t tag, size; } P4PktChunk;

typedef struct { uint32_t magic, version, flip, canvasWidth, canvasHeight; } P4PktFile;
typedef struct { uint32_t index; } P4PktRelease;

/* The draw state every draw carries, as the GL backend draws with it: 68 bytes. A mesh draw's texture and sampler are its material's,
 * a PTank draw's blend, test, depth, texture and colour are the PTank's own. Version 3 replaced reserved[0] and reserved[1] with
 * materialColour and alphaFix, and cull now holds the mode the draw used (1 none, 2 back, 3 front; was 0 when unset). */
typedef struct {
    uint8_t zTest, zWrite;
    uint8_t cull; /* rwCULLMODE: 1 none, 2 back, 3 front */
    uint8_t vertexAlpha;
    uint8_t srcBlend, dstBlend, fog, date;
    uint32_t alpha1;    /* GS ALPHA_1 as RpSky holds it, or the PTank's own ALPHA (low word); 0 (Cs) is blending off */
    uint32_t test1;     /* GS TEST_1 */
    uint32_t frameMask; /* FBMSK */
    uint32_t texture;   /* raster asset index, P4PKT_NONE when the draw samples no texture */
    uint32_t filter;    /* RwTextureFilterMode the texture was bound with */
    uint32_t addressU, addressV; /* RwTextureAddressMode the texture was bound with, after the camera-texture and CLAMP_1 overrides */
    uint32_t fogColor;
    uint32_t materialColour; /* RwRGBA multiplying texel and vertex colour (mesh: RpMaterial colour; Im3D: the draw's; else ffffffff) */
    uint32_t alphaFix;  /* GS ALPHA FIX: bits 32-39 of the PTank's own ALPHA, else bits 24-31 of the RpSky ALPHA_1 word */
    float sphere[4];    /* mesh: the atomic's world bounding sphere, centre and radius (p4viewcut.h); radius 0: a world sector, a skinned mesh or an older capture */
    uint32_t reserved;
} P4PktState;

typedef struct { uint32_t renderStates[24]; uint32_t alpha1, test1, frameMask; } P4PktFrameBegin;
typedef struct { uint32_t raster; /* raster asset index, P4PKT_NONE for the main target */ uint32_t camera; } P4PktTarget;
typedef struct { uint32_t flags, colour; float depth; } P4PktClear;
typedef struct {
    uint32_t camera; /* guest address, an identity only */
    uint32_t projection; /* RwCameraProjection: 1 perspective, 2 parallel */
    float frameLtm[16]; /* the camera frame's RwMatrix as RW holds it (right, up, at, pos rows; the fourth word of each is not a float) */
    float viewWindow[2], viewOffset[2];
    float nearPlane, farPlane, fogPlane;
} P4PktCamera;

typedef struct {
    P4PktState state;
    uint32_t geometry, material; /* asset index; guest address of the RpMaterial (identity) */
    uint32_t materialIndex, indexCount; /* version 4: the geometry's material (its triangles with this matIndex, or the sector's mesh), not a range of the GL cache; indexCount is 3 per triangle, informational */
    uint32_t sector, boneCount;
    float world[16]; /* the atomic frame's RwMatrix as RW holds it; the identity for a world sector or a skinned mesh (world-space vertices) */
    /* then boneCount RwMatrix (64 bytes each): the hierarchy's node matrices; bone i is the geometry's skinToBone[i] times node[i] */
} P4PktDrawMesh;

typedef struct {
    P4PktState state;
    uint32_t primitive, vertexCount, vertexSize, indexCount, indexSize;
    /* then vertexCount * vertexSize bytes of vertices and indexCount * indexSize bytes of indices, padded to 4 */
} P4PktDrawIm;

typedef struct { uint32_t flip; } P4PktPresent;

/* The lights RW lights atomics with (p4gl_atomic.c gather_lights): the summed ambient light and up to two directional lights, each
 * shining along its frame's at vector (world space). */
typedef struct {
    float ambient[3];
    uint32_t directionalCount;
    float at[2][3];
    float colour[2][3];
} P4PktLights;

/* The RpMaterial and RpMatFX data of one mesh draw. UV transforms are the three columns of a mat3 applied to (u, v, 1), the identity
 * when the material has none. The dual pass draws the same triangles again with dualTexture, the second UV set and its transform,
 * blended with RW blend functions; the environment pass adds envTexture looked up by the world normal along envRows. A texture of P4PKT_NONE
 * means the pass is off. */
typedef struct {
    uint32_t material;    /* guest address of the RpMaterial, an identity only */
    uint32_t colour;      /* RwRGBA as RW holds it */
    float surface[3];     /* ambient, specular, diffuse */
    uint32_t effects;     /* the RpMatFX effect kind (0 none, 2 env map, 4 dual, 5 UV transform, 6 dual UV transform) */
    float uv[3][2];
    uint32_t dualTexture; /* raster asset index */
    uint32_t dualSrcBlend, dualDstBlend;
    uint32_t dualSampler; /* the dual texture's RwTexture filter and addressing (filter | U << 8 | V << 12), as draw_dual_pass binds it */
    float dualUv[3][2];
    uint32_t envTexture;  /* raster asset index */
    float envCoefficient;
    uint32_t envAlpha, envFix; /* the GS ALPHA and FIX the effect asks for: additive ones, 0x68 with FIX 0x80 and 0x58 (times the frame's alpha) */
    float envRows[2][3];  /* version 6: what the environment pass looks the world normal up along (p4rw_env_rows) */
} P4PktMaterial;

typedef struct {
    uint32_t guest; /* the raster's guest address when first seen, an identity only */
    int32_t width, height;
    int32_t depth; /* bits per pixel of the pixel layout, from the format (RwRaster.depth can be 0) */
    int32_t stride;
    uint32_t type, format, flags;
    uint32_t pixelBytes, paletteBytes;
    uint8_t digest[32];
} P4PktRaster;

typedef struct {
    uint32_t vertexCount, triangleCount, materialCount, flags, sector;
    uint32_t positionBytes, normalBytes, uvBytes, uv2Bytes, prelitBytes, triangleBytes;
    uint32_t boneCount, skinToBoneBytes, boneIndexBytes, boneWeightBytes; /* RpSkin: 64 B per bone, 4 index bytes and 4 floats per vertex */
    uint8_t digest[32];
} P4PktGeometry;

/* The front half's cost on the captured frame, split: all of it, and the part spent on first-sight assets (digest and copy), which
 * a frame whose assets were all seen before does not pay. */
typedef struct { uint32_t records, draws, bytes, assets; P4PktU64 ns, instructions, assetNs, assetInstructions; } P4PktFrameEnd;

/* The front half. Every call is a no-op unless p4pkt_begin made a stream current. */
typedef struct {
    const void *verts, *normals, *uv, *uv2, *prelit;
    const void *triangles;         /* the geometry's key */
    const struct P4GeomView *view; /* what p4rw_gather_triangles reads the triangles from */
    const void *skinToBone, *boneIndices, *boneWeights; /* NULL unless skinned */
    int32_t numVertices, numTriangles, numMaterials, flags, numBones;
    int sector;
} P4PktGeomSource;

int p4pkt_active(void);
/* The stream records the flip being captured (GL build: P4PC_FRAME_CAPTURE) or traced (packet build: P4PC_SINK_FLIP). */
int p4pkt_rec_traced(void);
/* The buffer a stream is written into, lent by the caller from p4pkt_begin to p4pkt_end. The recorder grows it with realloc, so the
 * caller's struct always holds the live pointer, even after a stream dropped for want of memory. */
typedef struct { uint8_t *data; size_t cap; } P4PktBuffer;
void p4pkt_begin(P4PktBuffer *into, uint32_t flip, uint32_t canvasWidth, uint32_t canvasHeight);
const uint8_t *p4pkt_end(size_t *size);
void p4pkt_target_begin(uint32_t rasterGuest, uint32_t cameraGuest);
void p4pkt_target_end(uint32_t rasterGuest, uint32_t cameraGuest);
void p4pkt_clear(uint32_t flags, uint32_t colour, float depth);
void p4pkt_camera(const P4PktCamera *camera);
/* world: an RwMatrix or NULL for the identity. nodes: boneCount RwMatrix, the hierarchy of a skinned mesh, or NULL. */
/* state: the draw's state with texture as a raster guest address (0 for none), or NULL for the render states as they stand
 * (p4pkt_state_now). */
void p4pkt_state_now(P4PktState *state);
void p4pkt_draw_mesh(const P4PktState *state, const P4PktGeomSource *geom, uint32_t materialGuest, uint32_t materialIndex, uint32_t indexCount, const void *world, const void *nodes, uint32_t boneCount);
void p4pkt_draw_im(const P4PktState *state, uint32_t tag, uint32_t primitive, const void *vertices, uint32_t vertexCount, uint32_t vertexSize, const void *indices, uint32_t indexCount, uint32_t indexSize);
void p4pkt_present(uint32_t flip);
void p4pkt_lights(const P4PktLights *lights);
/* material: as recorded, except dualTexture and envTexture hold raster guest addresses (0 for none). */
void p4pkt_material(const P4PktMaterial *material);
/* The game changed an asset in place: a raster unlocked (or destroyed), a geometry locked. Bumps the key's generation, so the next draw
 * that uses it sends the asset again (the packet build keeps assets across streams). Keys: the raster, the geometry's triangles. */
void p4pkt_raster_changed(const void *raster);
void p4pkt_geometry_changed(const void *triangles);
/* The game destroyed the raster (RASTERDESTROY): its asset is released once no other key holds it. */
void p4pkt_raster_released(const void *raster);

#endif
