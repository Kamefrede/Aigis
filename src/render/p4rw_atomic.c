/* The GL-free reading of atomics, sectors, skins and lights (p4rw_atomic.h). */
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "p4gl_quadblend.h"
#include "p4rw_atomic.h"
#include "p4gl.h"
#include "p4rw_raster.h"
#include "packet/p4pkt.h"

void p4rw_atomic_sphere(const void *atomic, float sphere[4])
{
    extern void *func_004912b0(void *atomic); /* RpAtomicGetWorldBoundingSphere */

    func_004912b0((void *)(uintptr_t)atomic);
    memcpy(sphere, (const uint8_t *)atomic + P4_ATOMIC_WORLD_SPHERE, 4 * sizeof *sphere);
}

void p4rw_view_geometry(P4GeomView *v, const void *geometry, const void *morph)
{
    memset(v, 0, sizeof *v);
    v->numVertices = i32_at(geometry, P4_GEOM_NUMVERTICES);
    v->numTriangles = i32_at(geometry, P4_GEOM_NUMTRIANGLES);
    v->numMaterials = i32_at(geometry, P4_GEOM_NUMMATERIALS);
    v->triangles = ptr_at(geometry, P4_GEOM_TRIANGLES);
    v->prelit = ptr_at(geometry, P4_GEOM_PRELIT);
    v->uv = ptr_at(geometry, P4_GEOM_TEXCOORDS);
    v->uv2 = ptr_at(geometry, P4_GEOM_TEXCOORDS + 4);
    v->verts = ptr_at(morph, P4_MORPH_VERTS);
    v->normals = ptr_at(morph, P4_MORPH_NORMALS);
    v->flags = i32_at(geometry, P4_GEOM_FLAGS);
    v->locked = u16_at(geometry, P4_GEOM_LOCKED);
    v->lockedAddr = (uint16_t *)(uintptr_t)((const uint8_t *)geometry + P4_GEOM_LOCKED);
    v->matBase = ptr_at(geometry, P4_GEOM_MATERIALS);
    v->meshHeader = ptr_at(geometry, P4_GEOM_MESH);
    v->matStride = sizeof(uint32_t);
}

/* RwEngineInstance (the engine's globals block): curCamera at +0, curWorld at +4. A world sector is drawn inside its world's camera update, so curWorld is the world the
 * sector belongs to. RpWorld.flags follows the 8-byte RwObject; rpWORLDNORMALS is 0x10 and rpWORLDLIGHT 0x20. */
#define P4_RW_GLOBALS 0x00960070u
#define P4_RW_CURWORLD 4
#define P4_WORLD_FLAGS 8
#define P4_WORLD_LIT 0x30u

static uint32_t current_world_flags(void)
{
    const uint32_t world = *(const uint32_t *)P4_G2H(P4_RW_GLOBALS + P4_RW_CURWORLD);

    return world != 0 ? *(const uint32_t *)((const uint8_t *)P4_G2H(world) + P4_WORLD_FLAGS) : 0u;
}

int p4rw_view_sector(P4GeomView *v, const void *sector)
{
    const uint8_t *mesh = ptr_at(sector, P4_SECTOR_MESH);

    memset(v, 0, sizeof *v);
    v->numVertices = u16_at(sector, P4_SECTOR_NUMVERTICES);
    v->numTriangles = u16_at(sector, P4_SECTOR_NUMTRIANGLES);
    v->verts = ptr_at(sector, P4_SECTOR_VERTICES);
    v->normals = ptr_at(sector, P4_SECTOR_NORMALS);
    v->uv = ptr_at(sector, P4_SECTOR_TEXCOORDS);
    v->uv2 = ptr_at(sector, P4_SECTOR_TEXCOORDS + 4);
    v->prelit = ptr_at(sector, P4_SECTOR_PRELIT);
    if (mesh == NULL || v->numVertices <= 0 || v->verts == NULL) {
        return 0;
    }
    if (v->normals != NULL && (current_world_flags() & P4_WORLD_LIT) == P4_WORLD_LIT) {
        /* A world with rpWORLDLIGHT and normals is lit by RenderWare with the lights flagged rpLIGHTLIGHTWORLD, which add to the prelit colours as for a lit
         * geometry. The end of The Answer is fought on such worlds (field 244): drawn from the prelit colours alone the arena's floor came out pale instead of
         * in the scene's red light. */
        v->flags = P4_WORLD_LIT;
    }
    v->mesh = mesh;
    v->triangles = mesh;
    v->numMaterials = u16_at(mesh, P4_MESHHEADER_NUMMESHES);
    v->matBase = mesh + P4_MESHHEADER_SIZE + i32_at(mesh, P4_MESHHEADER_FIRSTMESH);
    v->matStride = P4_MESH_SIZE;
    v->matOff = P4_MESH_MATERIAL;
    return v->numMaterials > 0;
}

const void *p4rw_view_material(const P4GeomView *v, uint32_t b)
{
    if (v->matBase == NULL) {
        return NULL;
    }
    return ptr_at(v->matBase, v->matStride * b + v->matOff);
}

#define NO_BUCKET 0xffffu

static uint32_t mesh_count(const P4GeomView *v)
{
    return v->meshHeader != NULL && v->matBase != NULL ? u16_at(v->meshHeader, P4_MESHHEADER_NUMMESHES) : 0u;
}

static const uint8_t *mesh_at(const void *header, uint32_t k)
{
    return (const uint8_t *)header + P4_MESHHEADER_SIZE + i32_at(header, P4_MESHHEADER_FIRSTMESH) + (size_t)k * P4_MESH_SIZE;
}

/* The bucket of a mesh of the geometry: the first entry of its material that no mesh has taken, searched from `start` on, else one that a mesh has, else
 * NO_BUCKET. */
static uint32_t mesh_bucket(const P4GeomView *v, const uint8_t *mesh, const uint8_t *taken, uint32_t start)
{
    const void *material = ptr_at(mesh, P4_MESH_MATERIAL);
    const uint32_t materials = (uint32_t)v->numMaterials;
    uint32_t shared = NO_BUCKET;

    for (uint32_t i = 0; i < materials; i++) {
        const uint32_t b = (start + i) % materials;

        if (p4rw_view_material(v, b) != material) continue;
        if (!taken[b]) return b;
        shared = b;
    }
    return shared;
}

void p4rw_draw_order(const P4GeomView *v, uint16_t *order)
{
    static uint8_t placed[P4_ATOMIC_MAX_MATERIALS + 1];
    const uint32_t materials = (uint32_t)v->numMaterials, meshes = mesh_count(v);
    uint32_t count = 0, next = 0; /* the lists mostly agree: the search starts after the last material found */

    memset(placed, 0, materials + 1u);
    for (uint32_t k = 0; k < meshes; k++) {
        const uint32_t b = mesh_bucket(v, mesh_at(v->meshHeader, k), placed, next);

        if (b == NO_BUCKET || placed[b]) continue;
        placed[b] = 1;
        order[count++] = (uint16_t)b;
        next = b + 1u;
    }
    for (uint32_t b = 0; b <= materials; b++) {
        if (!placed[b]) order[count++] = (uint16_t)b;
    }
}

const void *p4rw_skin_of(const void *geometry)
{
    uint32_t off = *(const uint32_t *)P4_G2H(P4_SKIN_PLUGIN_GEOM_ADDR);

    return off != 0 ? ptr_at(geometry, off) : NULL;
}

const void *p4rw_hierarchy_of(const void *atomic)
{
    uint32_t off = *(const uint32_t *)P4_G2H(P4_SKIN_PLUGIN_ATOMIC_ADDR);

    return off != 0 ? ptr_at(atomic, off) : NULL;
}

/* The lights of the scene: the game's ambient light and up to two directional lights (kwlnGetAmbientLight and the two directional lights, added to the world
 * by the field loader). RpLight: type 3 at +0, subtype at +1 (1 directional, 2 ambient), flags at +2 (bit 0 lights atomics, bit 1 lights world sectors),
 * parent frame at +4, colour (r, g, b) floats at +24. A directional light shines along its frame's at vector. */
/* Persona 3 has no K_Clump_GetLight*: its field lights are the kwln renderer's own (kwln.c: the ambient light, the directional light, and the
 * secondary directional light that the character lighting of k_sceneDraw.c colours); the gatherer below sorts them by subtype. */
extern uint8_t *kwlnGetAmbientLight(void);
extern uint8_t *kwlnGetDirectionalLight(void);
extern uint8_t *kwlnGetSecondaryLight(void);

P4Lights p4rw_lights;

void p4rw_gather_lights(int world)
{
    uint8_t *(*const get[3])(void) = { kwlnGetAmbientLight, kwlnGetDirectionalLight, kwlnGetSecondaryLight };
    int i;

    memset(&p4rw_lights, 0, sizeof p4rw_lights);
    for (i = 0; i < 3; i++) {
        const uint8_t *light = get[i]();
        float c[3];

        if (light == NULL || light[0] != 3 || (light[2] & (world ? 2 : 1)) == 0) {
            continue;
        }
        {
            /* A light counts only while it is linked into the world's light list (RpWorldAddLight / RpWorldRemoveLight leave the
             * light's own link pointers stale after a removal): its neighbours must point back at its link. */
            uint32_t link = P4_H2G(light) + 52u;
            uint32_t nx;
            uint32_t pv;
            uint32_t back;
            uint32_t fwd;

            memcpy(&nx, light + 52, 4);
            memcpy(&pv, light + 56, 4);
            if (nx == 0 || pv == 0) {
                continue;
            }
            memcpy(&back, (const uint8_t *)P4_G2H(nx) + 4, 4);
            memcpy(&fwd, (const uint8_t *)P4_G2H(pv), 4);
            if (back != link || fwd != link) {
                continue;
            }
        }
        memcpy(c, light + 24, sizeof c);
        if (light[1] == 2) {
            p4rw_lights.amb[0] += c[0];
            p4rw_lights.amb[1] += c[1];
            p4rw_lights.amb[2] += c[2];
        } else if (light[1] == 1 && p4rw_lights.numDir < 2) {
            const void *frame = ptr_at(light, 4);
            float at[3];

            if (frame == NULL) {
                continue;
            }
            memcpy(at, (const uint8_t *)frame + P4_FRAME_LTM + 32, sizeof at);
            memcpy(p4rw_lights.at[p4rw_lights.numDir], at, sizeof at);
            memcpy(p4rw_lights.col[p4rw_lights.numDir], c, sizeof c);
            p4rw_lights.numDir++;
        }
    }
}

/* RpMatFX material data (RpMatFXMaterialGetEffects 0x00469030 and the slot-search family at 0x0039a0xx): the record is the pointer at
 * material + the plugin offset the retail registration stored at 0x007CE738. Its effect kind is the word at +0x80 (1 bump, 2 env map,
 * 3 bump env, 4 dual texture, 5 UV transform, 6 dual UV transform) and two 0x40-byte slots hold the effect data, each tagged by an effect
 * type word at +0x20. The UV transform slot (type 5) holds the base RwMatrix pointer at +0 and the dual one at +4: the game's UVAnim
 * interpolators (mdlSetAnimControlTime, rpuvanim.c) rewrite those matrices every frame, which is how retail blinks, scrolls the TV
 * portal and moves the arena backdrops. The GS pipe applies a texture matrix to the vertex UVs before it draws:
 * u' = u * right.x + v * up.x + pos.x, v' = u * right.y + v * up.y + pos.y. */

const uint8_t *p4rw_matfx_record(const void *mat)
{
    const uint32_t off = *(const uint32_t *)P4_G2H(P4_MATFX_PLUGIN_ADDR);

    return mat != NULL && off != 0 ? ptr_at(mat, off) : NULL;
}

/* The material's base UV transform as the three columns of a mat3 (applied to (u, v, 1)); identity when it has none. */
void p4rw_matfx_uv(const void *mat, float uv[3][2])
{
    const uint8_t *rec = p4rw_matfx_record(mat);
    int slot;

    uv[0][0] = 1.0f; uv[0][1] = 0.0f;
    uv[1][0] = 0.0f; uv[1][1] = 1.0f;
    uv[2][0] = 0.0f; uv[2][1] = 0.0f;
    if (rec == NULL) {
        return;
    }
    {
        const int32_t effects = i32_at(rec, P4_MATFX_EFFECTS);

        if (effects != P4_MATFX_UVTRANSFORM && effects != P4_MATFX_DUALUVTRANSFORM) {
            return;
        }
    }
    for (slot = 0; slot < 2; slot++) {
        const uint8_t *entry = rec + (size_t)slot * P4_MATFX_SLOT_SIZE;

        if (i32_at(entry, P4_MATFX_SLOT_TYPE) == P4_MATFX_UVTRANSFORM) {
            const uint8_t *m = ptr_at(entry, 0);

            if (m == NULL) {
                return;
            }
            uv[0][0] = f32_at(m, 0);   uv[0][1] = f32_at(m, 4);
            uv[1][0] = f32_at(m, 16);  uv[1][1] = f32_at(m, 20);
            uv[2][0] = f32_at(m, 48);  uv[2][1] = f32_at(m, 52);
            return;
        }
    }
}

/* The dual-texture effect of RpMatFX (effect kinds 4 and 6): the material draws its triangles a second time with another texture, over the first. The slot
 * tagged type 4 holds the RwTexture at +0 and the RwBlendFunction pair at +4 and +8 (the game's walls use SRCALPHA / INVSRCALPHA); kind 6 keeps the second
 * texture's own UV transform in the UV-transform slot at +4. The retail pipe emits it as a second batch of the same triangles (GS draws 2674 and 2689 of
 * the Dojima living room): the shared 128x128 wall-shadow texture over every wall. uv holds that transform as the three columns of a mat3. */


int p4rw_matfx_dual(const void *mat, const void **texture, uint32_t *src, uint32_t *dst, float uv[3][2])
{
    const uint8_t *rec = p4rw_matfx_record(mat);
    int32_t effects;
    int slot;
    int found = 0;

    if (rec == NULL) {
        return 0;
    }
    effects = i32_at(rec, P4_MATFX_EFFECTS);
    if (effects != P4_MATFX_DUALTEXTURE && effects != P4_MATFX_DUALUVTRANSFORM) {
        return 0;
    }
    uv[0][0] = 1.0f; uv[0][1] = 0.0f;
    uv[1][0] = 0.0f; uv[1][1] = 1.0f;
    uv[2][0] = 0.0f; uv[2][1] = 0.0f;
    for (slot = 0; slot < 2; slot++) {
        const uint8_t *entry = rec + (size_t)slot * P4_MATFX_SLOT_SIZE;
        const int32_t type = i32_at(entry, P4_MATFX_SLOT_TYPE);

        if (type == P4_MATFX_DUALTEXTURE) {
            *texture = ptr_at(entry, 0);
            *src = (uint32_t)i32_at(entry, 4);
            *dst = (uint32_t)i32_at(entry, 8);
            found = *texture != NULL;
        } else if (type == P4_MATFX_UVTRANSFORM && effects == P4_MATFX_DUALUVTRANSFORM) {
            const uint8_t *m = ptr_at(entry, 4);

            if (m != NULL) {
                uv[0][0] = f32_at(m, 0);  uv[0][1] = f32_at(m, 4);
                uv[1][0] = f32_at(m, 16); uv[1][1] = f32_at(m, 20);
                uv[2][0] = f32_at(m, 48); uv[2][1] = f32_at(m, 52);
            }
        }
    }
    return found;
}

/* The environment-map effect of RpMatFX (effect kind 2): the material draws its triangles a second time with the environment texture, added to the frame
 * (ALPHA (Cs - 0) * FIX + Cd, FIX 0x80), no alpha test, fog to black, the texture looked up by the camera-space normal and tinted by the first pass's colour times the effect's coefficient (p4gl_envcolor.h). The
 * record's slot tagged type 2 holds the frame at +0 (none here: the game sets none), the texture at +4, the coefficient at +8, and the GS ALPHA register and FIX the pipe uses at +0x28
 * and +0x2C. The pass matters less for its colour than for its depth: it has no alpha test, so it writes depth over every pixel of the triangles, which the first
 * pass does not when its fragments fail the test under AFAIL FB_ONLY / RGB_ONLY. The rainy-morning umbrella canopies (GEQUAL 0x5f over alpha 0x39, RGB_ONLY, coefficient
 * 0.1; GS draws 10568 and 10588 of the 04/28 road) are drawn that way, and the walls drawn after them painted over them without it. */

int p4rw_matfx_env(const void *mat, const void **texture, float *coefficient)
{
    const uint8_t *rec = p4rw_matfx_record(mat);
    int slot;

    if (rec == NULL || i32_at(rec, P4_MATFX_EFFECTS) != P4_MATFX_ENVMAP) {
        return P4_ENV_NONE;
    }
    for (slot = 0; slot < 2; slot++) {
        const uint8_t *entry = rec + (size_t)slot * P4_MATFX_SLOT_SIZE;

        if (i32_at(entry, P4_MATFX_SLOT_TYPE) == P4_MATFX_ENVMAP) {
            *texture = ptr_at(entry, 4);
            *coefficient = f32_at(entry, 8);
            const uint32_t alpha = (uint32_t)i32_at(entry, P4_MATFX_ENV_ALPHA) & 0xFFu;

            if (*texture == NULL) {
                return P4_ENV_NONE;
            }
            if (alpha == P4_GS_ALPHA_ADD_BY_FRAME) {
                return P4_ENV_ADDS_BY_FRAME;
            }
            return alpha == P4_GS_ALPHA_ADD_FIX && i32_at(entry, P4_MATFX_ENV_FIX) == 0x80 ? P4_ENV_ADDS : P4_ENV_NONE;
        }
    }
    return P4_ENV_NONE;
}

/* An atomic's pipeline decides what is drawn, whatever effect its materials name. RpSkin's generic pipeline draws the base texture alone; RpSkin has others for
 * skins with effects (0x11013 and 0x11014). The trees behind the Tartarus gate are skins on the generic one whose material carries their own image as a dual
 * texture: added, it left them white. */
int p4rw_draws_effect_passes(const void *atomic)
{
    if (*(const uint8_t *)atomic != P4_OBJECT_ATOMIC) {
        return 1;
    }
    const void *pipeline = ptr_at(atomic, P4_ATOMIC_PIPELINE);
    return pipeline == NULL || i32_at(pipeline, P4_PIPELINE_ID) != P4_PIPELINE_SKIN_GENERIC;
}

uint32_t p4rw_raster_guest_of(const void *texture)
{
    const void *raster = texture != NULL ? ptr_at(texture, P4_TEXTURE_RASTER) : NULL;
    return raster != NULL ? P4_H2G(raster) : 0u;
}

/* RpSkyTextureSetMipmapK (overrides/004d8320.c): TEX1.K of the texture's raster, in 1/16. The game calls it when it loads a room that is a world, with a K
 * from the texel density of the room's triangles (func_004bcbf0). Returns the texture, or NULL for one without a raster. */
void *p4rw_texture_set_mip_k(void *texture, float k)
{
    const uint32_t raster = p4rw_raster_guest_of(texture);

    if (raster == 0u) {
        return NULL;
    }
    P4RwSlot *slot = p4rw_slot_find((const P4RwRaster *)P4_G2H(raster));
    const int32_t sixteenths = (int32_t)(16.0f * k);
    if (slot != NULL) {
        slot->mipK = (int16_t)(sixteenths < -2048 ? -2048 : sixteenths > 2047 ? 2047 : sixteenths);
    }
    return texture;
}

/* The raster a mesh samples. The GS takes the mip level from the depth alone, log2(depth) + K, not from the size on the screen. The disc's textures all
 * have K = -4 and at most 5 levels past the first: at a near plane of 100 the level is already 2.6, and it is past 5 from a depth of 512 on. So a mesh gets
 * the last level, unless the near plane's level is closer to the first. It is in a room that is a world: there the game sets K to -11 and less. */
uint32_t p4rw_mesh_raster(const void *texture)
{
    const uint32_t raster = p4rw_raster_guest_of(texture);

    if (raster == 0u || ((uint32_t)i32_at(texture, P4_TEXTURE_SAMPLER) & 255u) < P4_FILTER_MIPNEAREST) {
        return raster;
    }
    const P4RwSlot *slot = p4rw_slot_find((const P4RwRaster *)P4_G2H(raster));
    const void *camera = p4gl_camera_current();
    if (slot == NULL || slot->lastLevel == 0u || camera == NULL || i32_at(camera, P4_CAMERA_PROJECTION) != P4_CAMERA_PERSPECTIVE) {
        return raster;
    }
    const float nearLevel = log2f(f32_at(camera, P4_CAMERA_NEAR)) + (float)slot->mipK / 16.0f;
    return nearLevel >= 0.5f * (float)slot->lastLevelNumber ? slot->lastLevel : raster;
}

void p4rw_env_rows(const void *atomic, const void *camera, float rows[2][3])
{
    extern void *func_004c2fb0(void *dst, const void *src); /* RwMatrixOrthoNormalize */
    const void *frame = *(const uint8_t *)atomic == P4_OBJECT_ATOMIC ? ptr_at(atomic, P4_ATOMIC_PARENT) : NULL;
    const float *view = (const float *)((const uint8_t *)ptr_at(camera, P4_CAMERA_PARENT) + P4_FRAME_LTM);
    const float *ltm = frame != NULL ? (const float *)((const uint8_t *)frame + P4_FRAME_LTM) : NULL;
    float cofactor[3][3], unit[16] __attribute__((aligned(16)));
    float determinant = 0.0f;

    for (int r = 0; r < 2; r++) memcpy(rows[r], view + 4 * r, sizeof rows[r]);
    if (ltm == NULL || ((uint32_t)i32_at(ltm, P4_MATRIX_FLAGS) & P4_MATRIX_ORTHONORMAL) == P4_MATRIX_ORTHONORMAL) return;
    for (int i = 0; i < 3; i++) {
        const float *a = ltm + 4 * ((i + 1) % 3), *b = ltm + 4 * ((i + 2) % 3);
        for (int k = 0; k < 3; k++) cofactor[i][k] = a[(k + 1) % 3] * b[(k + 2) % 3] - a[(k + 2) % 3] * b[(k + 1) % 3];
    }
    for (int k = 0; k < 3; k++) determinant += ltm[k] * cofactor[0][k];
    if (determinant == 0.0f) return; /* flat: no world normal leads back to the model's */
    memcpy(unit, ltm, sizeof unit);
    func_004c2fb0(unit, unit);
    for (int r = 0; r < 2; r++) {
        float model[3]; /* the row in the model's axes, as the orthonormal matrix turns them */
        for (int i = 0; i < 3; i++) model[i] = unit[4 * i] * view[4 * r] + unit[4 * i + 1] * view[4 * r + 1] + unit[4 * i + 2] * view[4 * r + 2];
        for (int k = 0; k < 3; k++) rows[r][k] = (cofactor[0][k] * model[0] + cofactor[1][k] * model[1] + cofactor[2][k] * model[2]) / determinant;
    }
}

/* The blend state a mesh leaves for the Im2D draws after it. mat NULL is drawn opaque white. */
void p4rw_mesh_drawn(const void *mat, int effectPasses)
{
    const void *texture;
    uint32_t src, dst;
    float uv[3][2], coefficient;
    const int secondPass = mat != NULL && effectPasses &&
                           (p4rw_matfx_dual(mat, &texture, &src, &dst, uv) || p4rw_matfx_env(mat, &texture, &coefficient) != P4_ENV_NONE);

    p4gl_blend_left(p4gl_mesh_leaves_blend(mat != NULL ? ((const uint8_t *)mat)[P4_MATERIAL_COLOR + 3] : 255u, secondPass));
}

void p4rw_packet_material(const void *mat, int effectPasses, const void *atomic)
{
    P4PktMaterial m;
    const uint8_t *rec = p4rw_matfx_record(mat);
    const void *dual = NULL;
    const void *env = NULL;
    const float identity[3][2] = {{1.0f, 0.0f}, {0.0f, 1.0f}, {0.0f, 0.0f}};

    memset(&m, 0, sizeof m);
    m.material = mat != NULL ? P4_H2G(mat) : 0u;
    m.surface[0] = 1.0f;
    m.surface[2] = 1.0f;
    if (mat != NULL) {
        memcpy(&m.colour, (const uint8_t *)mat + P4_MATERIAL_COLOR, 4);
        memcpy(m.surface, (const uint8_t *)mat + 12, sizeof m.surface);
    }
    m.effects = rec != NULL ? (uint32_t)i32_at(rec, P4_MATFX_EFFECTS) : 0u;
    p4rw_matfx_uv(mat, m.uv);
    memcpy(m.dualUv, identity, sizeof m.dualUv);
    if (!effectPasses || !p4rw_matfx_dual(mat, &dual, &m.dualSrcBlend, &m.dualDstBlend, m.dualUv)) dual = NULL;
    if (effectPasses && rec != NULL && m.effects == P4_MATFX_ENVMAP) {
        (void)p4rw_matfx_env(mat, &env, &m.envCoefficient);
        p4rw_env_rows(atomic, p4gl_camera_current(), m.envRows);
        for (int slot = 0; slot < 2; slot++) {
            const uint8_t *entry = rec + (size_t)slot * P4_MATFX_SLOT_SIZE;
            if (i32_at(entry, P4_MATFX_SLOT_TYPE) != P4_MATFX_ENVMAP) continue;
            m.envAlpha = (uint32_t)i32_at(entry, P4_MATFX_ENV_ALPHA);
            m.envFix = (uint32_t)i32_at(entry, P4_MATFX_ENV_FIX);
        }
    }
    m.dualSampler = dual != NULL ? (uint32_t)i32_at(dual, P4_TEXTURE_SAMPLER) : 0u;
    m.dualTexture = p4rw_mesh_raster(dual);
    m.envTexture = p4rw_mesh_raster(env);
    p4pkt_material(&m);
}

/* The triangles of a geometry, each with its material bucket (a matIndex outside the list goes to the trailing bucket, drawn
 * untextured and white). Triangles whose vertex indices fall outside numVertices are dropped. Returns the count, or -1. */
static int32_t gather_triangles_geometry(const P4GeomView *g, P4Tri **out)
{
    int32_t n = 0;
    int32_t t;
    P4Tri *tris = malloc((size_t)g->numTriangles * sizeof *tris);

    if (tris == NULL) {
        return -1;
    }
    for (t = 0; t < g->numTriangles; t++) {
        const uint8_t *tri = (const uint8_t *)g->triangles + (size_t)t * P4_TRIANGLE_SIZE;
        uint16_t a;
        uint16_t bv;
        uint16_t c;
        int16_t mat;

        memcpy(&a, tri, 2);
        memcpy(&bv, tri + 2, 2);
        memcpy(&c, tri + 4, 2);
        memcpy(&mat, tri + P4_TRIANGLE_MAT, 2);
        if (a >= g->numVertices || bv >= g->numVertices || c >= g->numVertices) {
            continue;
        }
        tris[n].idx[0] = a;
        tris[n].idx[1] = bv;
        tris[n].idx[2] = c;
        tris[n].bucket = (mat >= 0 && mat < g->numMaterials) ? (uint32_t)mat : (uint32_t)g->numMaterials;
        n++;
    }
    *out = tris;
    return n;
}

/* Adds a mesh's triangles to tris from n on and returns the new count: a list, a strip (its odd triangles flip their winding; the strippers join strips with
 * repeated indices, so a triangle with two equal indices is dropped) or a fan. */
static int32_t add_mesh(const P4GeomView *g, uint32_t flags, const uint8_t *mesh, uint32_t bucket, P4Tri *tris, int32_t n)
{
    const uint8_t *ix = ptr_at(mesh, P4_MESH_INDICES);
    const int32_t ni = i32_at(mesh, P4_MESH_NUMINDICES);

    if (ix == NULL) return n;
    for (int32_t i = 0; i + 2 < ni; i += (flags & (P4_MESHHEADER_TRISTRIP | P4_MESHHEADER_TRIFAN)) ? 1 : 3) {
        uint16_t w[3];

        if (flags & P4_MESHHEADER_TRIFAN) {
            memcpy(&w[0], ix, 2);
            memcpy(&w[1], ix + 2u * (size_t)(i + 1), 4);
        } else {
            memcpy(w, ix + 2u * (size_t)i, 6);
        }
        const int flip = (flags & P4_MESHHEADER_TRISTRIP) && (i & 1);
        const uint32_t a = w[0], b = w[flip ? 2 : 1], c = w[flip ? 1 : 2], vertices = (uint32_t)g->numVertices;

        if (a == b || b == c || a == c || a >= vertices || b >= vertices || c >= vertices) continue;
        tris[n++] = (P4Tri){{a, b, c}, bucket};
    }
    return n;
}

static P4Tri *new_triangles(const void *header, uint32_t meshes)
{
    size_t cap = 1;

    for (uint32_t k = 0; k < meshes; k++) {
        const int32_t ni = i32_at(mesh_at(header, k), P4_MESH_NUMINDICES);

        if (ni > 2) cap += (size_t)ni;
    }
    return malloc(cap * sizeof(P4Tri));
}

/* The bucket of a sector is the mesh number. */
static int32_t gather_triangles_sector(const P4GeomView *g, P4Tri **out)
{
    const uint32_t flags = (uint32_t)i32_at(g->mesh, P4_MESHHEADER_FLAGS);
    int32_t n = 0;

    *out = new_triangles(g->mesh, (uint32_t)g->numMaterials);
    if (*out == NULL) return -1;
    for (uint32_t k = 0; k < (uint32_t)g->numMaterials; k++) n = add_mesh(g, flags, mesh_at(g->mesh, k), k, *out, n);
    return n;
}

/* Whether the geometry's meshes can be drawn from: each has indices of triangles and a material of the list. Fills in each mesh's bucket. */
static int geometry_mesh_buckets(const P4GeomView *g, uint32_t meshes, uint16_t *bucket)
{
    static uint8_t taken[P4_ATOMIC_MAX_MATERIALS + 1];
    uint32_t next = 0;

    if ((uint32_t)i32_at(g->meshHeader, P4_MESHHEADER_FLAGS) & P4_MESHHEADER_NOT_TRIANGLES) return 0;
    memset(taken, 0, (size_t)g->numMaterials + 1u);
    for (uint32_t k = 0; k < meshes; k++) {
        const uint8_t *mesh = mesh_at(g->meshHeader, k);
        const uint32_t b = mesh_bucket(g, mesh, taken, next);

        if (b == NO_BUCKET || ptr_at(mesh, P4_MESH_INDICES) == NULL) return 0;
        taken[b] = 1;
        bucket[k] = (uint16_t)b;
        next = b + 1u;
    }
    return 1;
}

/* A geometry's triangles as the PS2 draws them: along the strips of its meshes. RenderWare cuts a strip into batches of the vertex unit, each of which
 * repeats the last two vertices of the one before, so the order holds across them. Of two faces at one depth the later one shows, and RpGeometry.triangles
 * has another order: a lamp of the dorm has two copies of a plate, and the list drew the wrong one last. The buckets come out in the material list's order,
 * which the GXM half draws ranges of (gxm_buckets_in_order). A geometry without meshes to draw from, as one whose triangles are locked, uses the list. */
static int32_t gather_triangles_meshes(const P4GeomView *g, P4Tri **out)
{
    const uint32_t meshes = mesh_count(g);
    uint16_t *bucket = malloc((meshes + 1u) * sizeof *bucket);
    int32_t n = 0;

    if (bucket == NULL) return -1;
    if (meshes == 0 || !geometry_mesh_buckets(g, meshes, bucket)) {
        free(bucket);
        return gather_triangles_geometry(g, out);
    }
    *out = new_triangles(g->meshHeader, meshes);
    if (*out == NULL) {
        free(bucket);
        return -1;
    }
    const uint32_t flags = (uint32_t)i32_at(g->meshHeader, P4_MESHHEADER_FLAGS);
    for (uint32_t b = 0; b < (uint32_t)g->numMaterials; b++) {
        for (uint32_t k = 0; k < meshes; k++) {
            if (bucket[k] == b) n = add_mesh(g, flags, mesh_at(g->meshHeader, k), b, *out, n);
        }
    }
    free(bucket);
    return n;
}

int32_t p4rw_gather_triangles(const P4GeomView *g, P4Tri **out)
{
    return g->mesh != NULL ? gather_triangles_sector(g, out) : gather_triangles_meshes(g, out);
}
