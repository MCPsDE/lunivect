/*
 * Lunivect Render3D - internal declarations shared across src/render3d translation units.
 * SPDX-License-Identifier: MIT
 */
#ifndef LUNIVECT_RENDER3D_INTERNAL_H
#define LUNIVECT_RENDER3D_INTERNAL_H

#include "lunivect/render3d.h"
#include "lunivect/core/containers.h"
#include "lunivect/core/memory.h"
#include "lunivect/core/overflow.h"

#include <float.h>
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define LNV_R3D_MAX_VERTICES_HARD     8000000u
#define LNV_R3D_MAX_INDICES_HARD      24000000u
#define LNV_R3D_MAX_SUBMESHES_HARD    1024u
#define LNV_R3D_MAX_DRAW_ITEMS_HARD   262144u
#define LNV_R3D_DEFAULT_MAX_DRAWS     65536u
#define LNV_R3D_INST_BATCH_MAX        128u /* 128 * 80 B = 10,240 B <= 16,384 B GLES3 UBO ceiling */
#define LNV_R3D_STANDARD_Z_FAR_CLAMP  10000.0f
#define LNV_R3D_PI_F                  3.14159265358979323846f

/* Packed interleaved vertex layout (60 bytes, 5 attributes: locations 0..4). */
typedef struct LnvR3dVertex_ {
    float pos[3];     /* location 0: FLOAT3 */
    float normal[3];  /* location 1: FLOAT3 */
    float tangent[4]; /* location 2: FLOAT4 (xyz + w handedness) */
    float uv01[4];    /* location 3: FLOAT4 (xy = uv0, zw = uv1) */
    uint8_t color[4]; /* location 4: UNORM8X4 */
} LnvR3dVertex_;

/* GPU uniform buffer layouts (must match src/render3d/shaders/r3d_core.hlsl). */
typedef struct LnvR3dFrameUbo_ {
    float view_proj_col[16];
    float camera_pos_time[4];
    float ambient_sky[4];
    float ambient_ground[4];
    float fog_params0[4];
    float fog_params1[4];
} LnvR3dFrameUbo_;

typedef struct LnvR3dLightUbo_ {
    float lights[256 * 4]; /* 64 lights * 4 float4s = 4,096 B */
} LnvR3dLightUbo_;

typedef struct LnvR3dMaterialUbo_ {
    float base_color[4];
    float mr_params[4];
    float emissive_alpha[4];
    float flags[4];
    float uv_select0[4];
    float uv_select1[4];
    float uv_xform[10 * 4]; /* 5 slots * 2 float4s */
} LnvR3dMaterialUbo_;

typedef struct LnvR3dInstanceGpu_ {
    float world_col[16];
    float tint[4];
} LnvR3dInstanceGpu_;

typedef struct LnvR3dInstanceUbo_ {
    LnvR3dInstanceGpu_ inst[LNV_R3D_INST_BATCH_MAX];
} LnvR3dInstanceUbo_;

typedef struct LnvR3dPostUbo_ {
    float post0[4];
    float post1[4];
    float post_tint[4];
    float post_uv[4];
} LnvR3dPostUbo_;

/* Frustum: 6 normalized inward-facing planes (ax + by + cz + d >= 0 is inside). */
typedef struct LnvR3dFrustum_ {
    float planes[6][4];
} LnvR3dFrustum_;

/* Mesh payload in LnvHandleTable (tag 0x91). */
typedef struct LnvR3dMesh_ {
    LnvGpuBuffer vb;
    LnvGpuBuffer ib;
    LnvR3dIndexFormat index_format;
    uint32_t vertex_count;
    uint32_t index_count;
    LnvR3dSubmesh *submeshes;
    uint32_t submesh_count;
    LnvR3dBounds bounds;
    LnvR3dMeshFlags flags;
    uint64_t gpu_generation;
    bool rebased_indices; /* true when vertex_offset was folded into indices on !DRAW_BASE_VERTEX */
    /* Optional CPU shadow copy when LNV_R3D_MESH_RETAIN_CPU_COPY is set (RFC-0024 OQ-4). */
    LnvR3dVertex_ *cpu_vertices;
    size_t cpu_vertices_bytes;
    void *cpu_indices;
    size_t cpu_indices_bytes;
    char debug_name[LNV_GPU_DEBUG_NAME_MAX];
} LnvR3dMesh_;

/* Material payload in LnvHandleTable (tag 0x92). */
typedef struct LnvR3dMaterial_ {
    LnvR3dMaterialKind kind;
    LnvR3dAlphaMode alpha_mode;
    bool double_sided;
    bool cast_shadows;
    bool receive_shadows;
    LnvGpuTexture textures[5]; /* 0=base, 1=mr, 2=normal, 3=occ, 4=emissive (borrowed) */
    LnvGpuSampler samplers[5]; /* borrowed */
    LnvR3dMaterialUbo_ ubo;
    char debug_name[LNV_GPU_DEBUG_NAME_MAX];
} LnvR3dMaterial_;

/* Cached graphics pipeline entry. */
typedef struct LnvR3dPipeKey_ {
    LnvGpuTopology topology;
    LnvR3dAlphaMode alpha_mode;
    uint32_t double_sided;
    uint32_t sample_count;
    LnvGpuFormat color_format;
    LnvGpuFormat depth_format;
    uint32_t reverse_z;
} LnvR3dPipeKey_;

typedef struct LnvR3dPipeEntry_ {
    LnvR3dPipeKey_ key;
    LnvGpuPipeline pipe;
} LnvR3dPipeEntry_;

typedef struct LnvR3dPostPipeKey_ {
    LnvGpuFormat color_format;
    uint32_t alpha_blend; /* 0 = opaque replace, 1 = alpha-over (LOAD mode) */
} LnvR3dPostPipeKey_;

typedef struct LnvR3dPostPipeEntry_ {
    LnvR3dPostPipeKey_ key;
    LnvGpuPipeline pipe;
} LnvR3dPostPipeEntry_;

/* Recorded draw item inside LnvR3dFrame (steady-state reusable array). */
typedef struct LnvR3dDrawItem_ {
    uint64_t mesh_id;
    uint64_t mat_id;
    uint32_t submesh_index;
    uint32_t inst_offset; /* index into frame->instances */
    uint32_t inst_count;
    float view_depth;     /* camera-space distance along -Z for front-to-back / back-to-front sorting */
    uint8_t is_blend;
} LnvR3dDrawItem_;

struct LnvR3dFrame {
    LnvRender3D *r3d;
    bool active;
    LnvResult sticky_error;
    LnvR3dTarget target;
    LnvR3dCamera camera;
    uint32_t target_w;
    uint32_t target_h;
    LnvGpuFormat target_format;
    bool target_is_srgb;
    bool target_is_float;
    uint32_t vp_x;
    uint32_t vp_y;
    uint32_t vp_w;
    uint32_t vp_h;
    uint32_t msaa_samples;
    LnvMat4 view_proj;
    LnvVec3 camera_world_pos;
    LnvVec3 camera_forward;
    LnvR3dFrustum_ frustum;
    LnvR3dLight lights[LNV_R3D_MAX_FORWARD_LIGHTS];
    uint32_t light_count;
    LnvVec items;     /* LnvR3dDrawItem_ */
    LnvVec instances; /* LnvR3dInstanceGpu_ */
    LnvVec order;     /* uint32_t indices into items */
    uint32_t culled_count;
};

struct LnvRender3D {
    LnvGpuDevice *device;
    LnvContext *ctx;
    const LnvAllocator *allocator;
    LnvGpuCaps gpu_caps;
    LnvR3dCaps caps;
    LnvR3dDesc desc;
    LnvR3dStats last_stats;
    uint64_t gpu_generation;
    uint32_t max_draw_items;

    /* Handle tables */
    LnvHandleTable meshes;    /* LnvR3dMesh_, tag 0x91 */
    LnvHandleTable materials; /* LnvR3dMaterial_, tag 0x92 */

    /* Built-in shaders & defaults */
    LnvGpuShader vs_main;
    LnvGpuShader ps_pbr;
    LnvGpuShader vs_fullscreen;
    LnvGpuShader ps_tonemap;
    LnvGpuTexture default_white;
    LnvGpuTexture default_normal;
    LnvGpuTexture default_black;
    LnvGpuSampler default_sampler;
    LnvGpuSampler clamp_sampler;

    /* Cached offscreen scene targets (rebuilt only on size / MSAA / format change) */
    uint32_t rt_w;
    uint32_t rt_h;
    uint32_t rt_msaa;
    LnvGpuTexture hdr_color;      /* 1x resolved HDR/SDR color texture (SAMPLED | RENDER_TARGET) */
    LnvGpuTexture hdr_msaa_color; /* MSAA color attachment when rt_msaa > 1 */
    LnvGpuTexture depth_tex;      /* depth attachment matching rt_msaa */

    /* Pipeline caches */
    LnvVec pbr_pipes;  /* LnvR3dPipeEntry_ */
    LnvVec post_pipes; /* LnvR3dPostPipeEntry_ */

    /* Single embedded reusable frame (steady-state zero heap allocation) */
    struct LnvR3dFrame frame;
};

/* ---- Internal math helpers (r3d_math.c) ------------------------------------------------------ */
bool lnv_r3d_mat4_is_finite_(const LnvMat4 *m);
bool lnv_r3d_vec3_is_finite_(LnvVec3 v);
LnvMat4 lnv_r3d_proj_matrix_(const LnvR3dCamera *cam, float aspect, bool reverse_z);
void lnv_r3d_extract_frustum_(const LnvMat4 *vp, bool reverse_z, LnvR3dFrustum_ *out);
LnvR3dBounds lnv_r3d_transform_bounds_(LnvR3dBounds local, const LnvMat4 *world);
bool lnv_r3d_frustum_intersects_bounds_(const LnvR3dFrustum_ *frustum, LnvR3dBounds b);
LnvVec3 lnv_r3d_camera_pos_from_view_(const LnvMat4 *view);
LnvVec3 lnv_r3d_camera_forward_from_view_(const LnvMat4 *view);
void lnv_r3d_pack_skin_joints_3x4_(const LnvMat4 *joints, uint32_t count, float *out_floats);

/* ---- Internal core helpers (r3d_core.c) ------------------------------------------------------ */
LnvResult lnv_r3d_ensure_targets_(LnvRender3D *r3d, uint32_t w, uint32_t h, uint32_t msaa);
LnvResult lnv_r3d_get_pbr_pipeline_(LnvRender3D *r3d, const LnvR3dPipeKey_ *key, LnvGpuPipeline *out_pipe);
LnvResult lnv_r3d_get_post_pipeline_(LnvRender3D *r3d, const LnvR3dPostPipeKey_ *key, LnvGpuPipeline *out_pipe);
LnvResult lnv_r3d_recover_if_needed_(LnvRender3D *r3d);

/* ---- Internal mesh/material helpers (r3d_mesh_mat.c) ----------------------------------------- */
void lnv_r3d_mesh_free_payload_(LnvRender3D *r3d, LnvR3dMesh_ *m);
LnvResult lnv_r3d_mesh_reupload_retained_(LnvRender3D *r3d, uint64_t new_gen);

#endif /* LUNIVECT_RENDER3D_INTERNAL_H */
