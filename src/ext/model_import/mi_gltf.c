/*
 * Lunivect Ext::ModelImport - glTF 2.0 (.gltf/.glb) importer built on cgltf v1.15.
 * SPDX-License-Identifier: MIT
 */
#include "mi_internal.h"

#define CGLTF_IMPLEMENTATION
#include "cgltf.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

typedef struct MiCgltfMemCtx_ {
    const LnvAllocator *alloc;
    uint64_t live_bytes;
    uint64_t budget_bytes;
} MiCgltfMemCtx_;

typedef struct MiCgltfFileCtx_ {
    const LnvAllocator *alloc;
    const LnvFileSystem *fs;
    const char *base_dir;
    bool allow_external;
    uint64_t ext_read_bytes;
    uint64_t ext_budget_bytes;
} MiCgltfFileCtx_;

typedef struct MiCgltfHeader_ {
    size_t req_size;
    size_t pad;
} MiCgltfHeader_;

static void *mi_cgltf_alloc_(void *user, cgltf_size size)
{
    MiCgltfMemCtx_ *m = (MiCgltfMemCtx_ *)user;
    size_t total = 0u;
    MiCgltfHeader_ *hdr;
    if (m == NULL || size == 0u) return NULL;
    if (lnv_add_overflow_size((size_t)size, sizeof(MiCgltfHeader_), &total)) return NULL;
    if (m->live_bytes + (uint64_t)total > m->budget_bytes) return NULL;
    hdr = (MiCgltfHeader_ *)lnv_alloc(m->alloc, total, 16u);
    if (hdr == NULL) return NULL;
    hdr->req_size = (size_t)size;
    hdr->pad = 0u;
    m->live_bytes += (uint64_t)total;
    return (void *)(hdr + 1);
}

static void mi_cgltf_free_(void *user, void *ptr)
{
    MiCgltfMemCtx_ *m = (MiCgltfMemCtx_ *)user;
    MiCgltfHeader_ *hdr;
    size_t total;
    if (ptr == NULL || m == NULL) return;
    hdr = ((MiCgltfHeader_ *)ptr) - 1;
    total = hdr->req_size + sizeof(MiCgltfHeader_);
    if (m->live_bytes >= (uint64_t)total) m->live_bytes -= (uint64_t)total;
    lnv_free(m->alloc, hdr, total, 16u);
}

static cgltf_result mi_cgltf_file_read_(const struct cgltf_memory_options *memory_options,
                                         const struct cgltf_file_options *file_options,
                                         const char *path,
                                         cgltf_size *size,
                                         void **data)
{
    MiCgltfFileCtx_ *fc = (MiCgltfFileCtx_ *)(file_options != NULL ? file_options->user_data : NULL);
    char norm[1024];
    void *buf = NULL;
    size_t sz = 0u;
    LnvResult r;
    (void)memory_options;
    if (fc == NULL || !fc->allow_external || fc->fs == NULL || path == NULL || size == NULL || data == NULL) {
        return cgltf_result_file_not_found;
    }
    if (lnv_mi_sanitize_uri_path_(fc->base_dir, path, norm, sizeof(norm)) != LNV_OK) {
        return cgltf_result_file_not_found;
    }
    if (fc->ext_read_bytes >= fc->ext_budget_bytes) return cgltf_result_out_of_memory;
    r = lnv_mi_read_sandbox_file_(fc->fs, norm, fc->ext_budget_bytes - fc->ext_read_bytes,
                                  fc->alloc, &buf, &sz);
    if (r != LNV_OK) {
        return (r == LNV_ERR_OUT_OF_MEMORY || r == LNV_ERR_LIMIT_EXCEEDED) ?
            cgltf_result_out_of_memory : cgltf_result_file_not_found;
    }
    /* Re-wrap through mi_cgltf_alloc_ so cgltf_free / release pairs cleanly. */
    {
        void *wrapped = mi_cgltf_alloc_(memory_options->user_data, sz > 0u ? sz : 1u);
        if (wrapped == NULL) {
            if (buf != NULL) lnv_free(fc->alloc, buf, sz, 16u);
            return cgltf_result_out_of_memory;
        }
        if (sz > 0u && buf != NULL) memcpy(wrapped, buf, sz);
        if (buf != NULL) lnv_free(fc->alloc, buf, sz, 16u);
        fc->ext_read_bytes += (uint64_t)sz;
        *size = sz;
        *data = wrapped;
    }
    return cgltf_result_success;
}

static void mi_cgltf_file_release_(const struct cgltf_memory_options *memory_options,
                                   const struct cgltf_file_options *file_options,
                                   void *data)
{
    (void)file_options;
    mi_cgltf_free_(memory_options->user_data, data);
}

static LnvResult mi_cgltf_res_to_lnv_(cgltf_result cr)
{
    switch (cr) {
    case cgltf_result_success:          return LNV_OK;
    case cgltf_result_out_of_memory:    return LNV_ERR_OUT_OF_MEMORY;
    case cgltf_result_file_not_found:   return LNV_ERR_NOT_FOUND;
    case cgltf_result_io_error:         return LNV_ERR_IO;
    case cgltf_result_invalid_gltf:
    case cgltf_result_invalid_json:
    case cgltf_result_data_too_short:
    default:                            return LNV_ERR_INVALID_DATA;
    }
}

static bool mi_gltf_ext_supported_(const char *ext)
{
    if (ext == NULL) return false;
    return strcmp(ext, "KHR_materials_unlit") == 0 ||
           strcmp(ext, "KHR_texture_transform") == 0 ||
           strcmp(ext, "KHR_lights_punctual") == 0;
}

static LnvResult mi_gltf_check_limits_(const cgltf_data *data, const LnvMiResolvedOpts_ *opts)
{
    uint64_t total_verts = 0u, total_indices = 0u;
    cgltf_size i, j;

    if (data == NULL) return LNV_ERR_INVALID_DATA;
    for (i = 0u; i < data->extensions_required_count; ++i) {
        if (!mi_gltf_ext_supported_(data->extensions_required[i])) {
            return LNV_ERR_UNSUPPORTED;
        }
    }
    if (data->nodes_count > opts->max_nodes) return LNV_ERR_LIMIT_EXCEEDED;
    if (data->meshes_count > opts->max_meshes) return LNV_ERR_LIMIT_EXCEEDED;
    if (data->materials_count > opts->max_materials) return LNV_ERR_LIMIT_EXCEEDED;
    if (data->textures_count > opts->max_textures || data->images_count > opts->max_textures) {
        return LNV_ERR_LIMIT_EXCEEDED;
    }
    if (data->skins_count > LNV_MI_MAX_SKINS_) return LNV_ERR_LIMIT_EXCEEDED;
    if (data->animations_count > LNV_MI_MAX_CLIPS_) return LNV_ERR_LIMIT_EXCEEDED;

    /* Node depth + cycle check. */
    for (i = 0u; i < data->nodes_count; ++i) {
        const cgltf_node *cur = &data->nodes[i];
        uint32_t depth = 1u;
        while (cur->parent != NULL) {
            cur = cur->parent;
            depth++;
            if (depth > opts->max_nodes + 1u) return LNV_ERR_INVALID_DATA; /* cycle */
            if (depth > opts->max_depth) return LNV_ERR_LIMIT_EXCEEDED;
        }
    }

    for (i = 0u; i < data->meshes_count; ++i) {
        const cgltf_mesh *m = &data->meshes[i];
        if (m->primitives_count > LNV_MI_MAX_PRIMITIVES_) return LNV_ERR_LIMIT_EXCEEDED;
        for (j = 0u; j < m->primitives_count; ++j) {
            const cgltf_primitive *p = &m->primitives[j];
            cgltf_size a;
            uint32_t vcnt = 0u;
            if (p->targets_count > LNV_MI_MAX_MORPHS_) return LNV_ERR_LIMIT_EXCEEDED;
            for (a = 0u; a < p->attributes_count; ++a) {
                if (p->attributes[a].type == cgltf_attribute_type_position && p->attributes[a].data != NULL) {
                    vcnt = (uint32_t)p->attributes[a].data->count;
                    break;
                }
            }
            total_verts += (uint64_t)vcnt;
            if (p->indices != NULL) {
                total_indices += (uint64_t)p->indices->count;
            } else {
                total_indices += (uint64_t)vcnt;
            }
            if (total_verts > opts->max_vertices || total_indices > opts->max_indices) {
                return LNV_ERR_LIMIT_EXCEEDED;
            }
        }
    }

    for (i = 0u; i < data->skins_count; ++i) {
        if (data->skins[i].joints_count > LNV_MI_MAX_JOINTS_) return LNV_ERR_LIMIT_EXCEEDED;
    }
    for (i = 0u; i < data->animations_count; ++i) {
        if (data->animations[i].channels_count > LNV_MI_MAX_CHANNELS_) return LNV_ERR_LIMIT_EXCEEDED;
    }
    return LNV_OK;
}

static LnvResult mi_gltf_load_image_(LnvMiTracker_ *tr, const cgltf_image *img, bool srgb,
                                     const LnvFileSystem *ext_fs, const char *base_dir,
                                     LnvGpuTexture *out_tex)
{
    if (out_tex != NULL) out_tex->id = 0u;
    if (img == NULL) return LNV_OK;
    if (img->buffer_view != NULL && img->buffer_view->buffer != NULL && img->buffer_view->buffer->data != NULL) {
        const uint8_t *ptr = (const uint8_t *)img->buffer_view->buffer->data + img->buffer_view->offset;
        return lnv_mi_upload_image_bytes_(tr, ptr, (size_t)img->buffer_view->size, srgb, out_tex);
    }
    if (img->uri != NULL) {
        if (strncmp(img->uri, "data:", 5) == 0) {
            const char *comma = strchr(img->uri, ',');
            void *decoded = NULL;
            size_t b64_len;
            cgltf_options tmp_opts;
            MiCgltfMemCtx_ mctx;
            cgltf_result cr;
            LnvResult r;
            if (comma == NULL || strstr(img->uri, ";base64,") == NULL) return LNV_ERR_INVALID_DATA;
            b64_len = strlen(comma + 1);
            if (b64_len == 0u || b64_len > LNV_MI_MAX_EXT_BYTES_) return LNV_ERR_LIMIT_EXCEEDED;
            memset(&tmp_opts, 0, sizeof(tmp_opts));
            mctx.alloc = tr->alloc;
            mctx.live_bytes = 0u;
            mctx.budget_bytes = tr->opts.max_memory_budget_bytes;
            tmp_opts.memory.alloc_func = mi_cgltf_alloc_;
            tmp_opts.memory.free_func = mi_cgltf_free_;
            tmp_opts.memory.user_data = &mctx;
            {
                size_t out_sz = (b64_len / 4u) * 3u;
                cr = cgltf_load_buffer_base64(&tmp_opts, out_sz, comma + 1, &decoded);
                if (cr != cgltf_result_success) return mi_cgltf_res_to_lnv_(cr);
                r = lnv_mi_upload_image_bytes_(tr, decoded, out_sz, srgb, out_tex);
                mi_cgltf_free_(&mctx, decoded);
                return r;
            }
        }
        if (tr->opts.allow_external_files && ext_fs != NULL) {
            char norm[1024];
            void *file_bytes = NULL;
            size_t file_sz = 0u;
            LnvResult r = lnv_mi_sanitize_uri_path_(base_dir, img->uri, norm, sizeof(norm));
            if (r != LNV_OK) return r;
            r = lnv_mi_read_sandbox_file_(ext_fs, norm, tr->opts.max_file_bytes, tr->alloc, &file_bytes, &file_sz);
            if (r != LNV_OK) return r;
            r = lnv_mi_upload_image_bytes_(tr, file_bytes, file_sz, srgb, out_tex);
            if (file_bytes != NULL) lnv_free(tr->alloc, file_bytes, file_sz, 16u);
            return r;
        }
        return LNV_ERR_NOT_FOUND;
    }
    return LNV_OK;
}

static LnvR3dUvTransform mi_gltf_tex_xform_(const cgltf_texture_view *tv)
{
    LnvR3dUvTransform xt;
    memset(&xt, 0, sizeof(xt));
    xt.scale = lnv_vec2(1.0f, 1.0f);
    if (tv != NULL && tv->has_transform) {
        xt.offset = lnv_vec2(tv->transform.offset[0], tv->transform.offset[1]);
        xt.scale = lnv_vec2(tv->transform.scale[0], tv->transform.scale[1]);
        xt.rotation = tv->transform.rotation;
    }
    return xt;
}

static void mi_gltf_decompose_mat4_(const float m[16], LnvS3dTransform *out_trs)
{
    LnvVec3 c0 = lnv_vec3(m[0], m[1], m[2]);
    LnvVec3 c1 = lnv_vec3(m[4], m[5], m[6]);
    LnvVec3 c2 = lnv_vec3(m[8], m[9], m[10]);
    float sx = sqrtf(lnv_vec3_dot(c0, c0));
    float sy = sqrtf(lnv_vec3_dot(c1, c1));
    float sz = sqrtf(lnv_vec3_dot(c2, c2));
    float r00, r01, r02, r10, r11, r12, r20, r21, r22, tr;
    *out_trs = lnv_s3d_transform_init();
    out_trs->translation = lnv_vec3(m[12], m[13], m[14]);
    out_trs->scale = lnv_vec3(sx > 1e-6f ? sx : 1.0f, sy > 1e-6f ? sy : 1.0f, sz > 1e-6f ? sz : 1.0f);
    r00 = sx > 1e-6f ? m[0] / sx : 1.0f; r10 = sx > 1e-6f ? m[1] / sx : 0.0f; r20 = sx > 1e-6f ? m[2] / sx : 0.0f;
    r01 = sy > 1e-6f ? m[4] / sy : 0.0f; r11 = sy > 1e-6f ? m[5] / sy : 1.0f; r21 = sy > 1e-6f ? m[6] / sy : 0.0f;
    r02 = sz > 1e-6f ? m[8] / sz : 0.0f; r12 = sz > 1e-6f ? m[9] / sz : 0.0f; r22 = sz > 1e-6f ? m[10] / sz : 1.0f;
    tr = r00 + r11 + r22;
    if (tr > 0.0f) {
        float s = sqrtf(tr + 1.0f) * 2.0f;
        out_trs->rotation.w = 0.25f * s;
        out_trs->rotation.x = (r21 - r12) / s;
        out_trs->rotation.y = (r02 - r20) / s;
        out_trs->rotation.z = (r10 - r01) / s;
    } else if (r00 > r11 && r00 > r22) {
        float s = sqrtf(1.0f + r00 - r11 - r22) * 2.0f;
        out_trs->rotation.w = (r21 - r12) / s;
        out_trs->rotation.x = 0.25f * s;
        out_trs->rotation.y = (r01 + r10) / s;
        out_trs->rotation.z = (r02 + r20) / s;
    } else if (r11 > r22) {
        float s = sqrtf(1.0f + r11 - r00 - r22) * 2.0f;
        out_trs->rotation.w = (r02 - r20) / s;
        out_trs->rotation.x = (r01 + r10) / s;
        out_trs->rotation.y = 0.25f * s;
        out_trs->rotation.z = (r12 + r21) / s;
    } else {
        float s = sqrtf(1.0f + r22 - r00 - r11) * 2.0f;
        out_trs->rotation.w = (r10 - r01) / s;
        out_trs->rotation.x = (r02 + r20) / s;
        out_trs->rotation.y = (r12 + r21) / s;
        out_trs->rotation.z = 0.25f * s;
    }
}

static LnvResult mi_gltf_build_mesh_(LnvMiTracker_ *tr, const cgltf_mesh *cm,
                                     const LnvR3dMaterial *mats, cgltf_size mat_count,
                                     LnvR3dMesh *out_mesh, LnvR3dMaterial *out_sub_mats,
                                     uint32_t *out_sub_count)
{
    uint32_t total_v = 0u, total_i = 0u;
    uint32_t sub_cnt = (uint32_t)cm->primitives_count;
    cgltf_size pi;
    LnvVec3 *pos = NULL, *nrm = NULL;
    LnvVec4 *tan = NULL;
    LnvVec2 *uv0 = NULL, *uv1 = NULL;
    uint16_t *joints = NULL;
    float *weights = NULL;
    uint32_t *indices = NULL;
    LnvR3dSubmesh *subs = NULL;
    LnvR3dMorphTargetData morphs[LNV_MI_MAX_MORPHS_];
    LnvVec3 *morph_pos[LNV_MI_MAX_MORPHS_];
    uint32_t max_morphs = 0u;
    bool has_skin = false, has_tan = false, has_nrm = false;
    uint32_t v_cursor = 0u, i_cursor = 0u, mi;
    LnvR3dMeshDesc md = lnv_r3d_mesh_desc_init();
    LnvResult r = LNV_OK;

    memset(morphs, 0, sizeof(morphs));
    memset(morph_pos, 0, sizeof(morph_pos));
    *out_sub_count = 0u;
    if (sub_cnt == 0u) return LNV_ERR_INVALID_DATA;

    for (pi = 0u; pi < cm->primitives_count; ++pi) {
        const cgltf_primitive *p = &cm->primitives[pi];
        cgltf_size a;
        uint32_t vcnt = 0u, icnt;
        if (p->targets_count > max_morphs) max_morphs = (uint32_t)p->targets_count;
        for (a = 0u; a < p->attributes_count; ++a) {
            if (p->attributes[a].type == cgltf_attribute_type_position && p->attributes[a].data != NULL) {
                vcnt = (uint32_t)p->attributes[a].data->count;
            } else if (p->attributes[a].type == cgltf_attribute_type_normal) {
                has_nrm = true;
            } else if (p->attributes[a].type == cgltf_attribute_type_tangent) {
                has_tan = true;
            } else if (p->attributes[a].type == cgltf_attribute_type_joints) {
                has_skin = true;
            }
        }
        if (vcnt == 0u) return LNV_ERR_INVALID_DATA;
        icnt = p->indices != NULL ? (uint32_t)p->indices->count : vcnt;
        total_v += vcnt;
        total_i += icnt;
    }

    pos = (LnvVec3 *)lnv_alloc(tr->alloc, (size_t)total_v * sizeof(LnvVec3), LNV_ALIGNOF(LnvVec3));
    nrm = (LnvVec3 *)lnv_alloc(tr->alloc, (size_t)total_v * sizeof(LnvVec3), LNV_ALIGNOF(LnvVec3));
    uv0 = (LnvVec2 *)lnv_alloc(tr->alloc, (size_t)total_v * sizeof(LnvVec2), LNV_ALIGNOF(LnvVec2));
    uv1 = (LnvVec2 *)lnv_alloc(tr->alloc, (size_t)total_v * sizeof(LnvVec2), LNV_ALIGNOF(LnvVec2));
    indices = (uint32_t *)lnv_alloc(tr->alloc, (size_t)total_i * sizeof(uint32_t), LNV_ALIGNOF(uint32_t));
    subs = (LnvR3dSubmesh *)lnv_alloc(tr->alloc, (size_t)sub_cnt * sizeof(LnvR3dSubmesh), LNV_ALIGNOF(LnvR3dSubmesh));
    if (has_tan) tan = (LnvVec4 *)lnv_alloc(tr->alloc, (size_t)total_v * sizeof(LnvVec4), LNV_ALIGNOF(LnvVec4));
    if (has_skin) {
        joints = (uint16_t *)lnv_alloc(tr->alloc, (size_t)total_v * 4u * sizeof(uint16_t), 4u);
        weights = (float *)lnv_alloc(tr->alloc, (size_t)total_v * 4u * sizeof(float), 4u);
    }
    if (!pos || !nrm || !uv0 || !uv1 || !indices || !subs ||
        (has_tan && !tan) || (has_skin && (!joints || !weights))) {
        r = LNV_ERR_OUT_OF_MEMORY;
        goto cleanup;
    }
    memset(nrm, 0, (size_t)total_v * sizeof(LnvVec3));
    memset(uv0, 0, (size_t)total_v * sizeof(LnvVec2));
    memset(uv1, 0, (size_t)total_v * sizeof(LnvVec2));
    if (tan) memset(tan, 0, (size_t)total_v * sizeof(LnvVec4));
    if (joints) memset(joints, 0, (size_t)total_v * 4u * sizeof(uint16_t));
    if (weights) memset(weights, 0, (size_t)total_v * 4u * sizeof(float));

    for (mi = 0u; mi < max_morphs; ++mi) {
        morph_pos[mi] = (LnvVec3 *)lnv_alloc(tr->alloc, (size_t)total_v * sizeof(LnvVec3), LNV_ALIGNOF(LnvVec3));
        if (!morph_pos[mi]) {
            r = LNV_ERR_OUT_OF_MEMORY;
            goto cleanup;
        }
        memset(morph_pos[mi], 0, (size_t)total_v * sizeof(LnvVec3));
        morphs[mi].position_deltas = morph_pos[mi];
    }

    for (pi = 0u; pi < cm->primitives_count; ++pi) {
        const cgltf_primitive *p = &cm->primitives[pi];
        cgltf_size a, k;
        uint32_t vcnt = 0u, icnt = 0u;
        bool prim_has_nrm = false;
        const cgltf_accessor *acc_pos = NULL, *acc_nrm = NULL, *acc_tan = NULL;
        const cgltf_accessor *acc_uv0 = NULL, *acc_uv1 = NULL, *acc_jnt = NULL, *acc_wt = NULL;
        LnvR3dSubmesh sub;
        memset(&sub, 0, sizeof(sub));

        for (a = 0u; a < p->attributes_count; ++a) {
            const cgltf_attribute *at = &p->attributes[a];
            if (at->type == cgltf_attribute_type_position) acc_pos = at->data;
            else if (at->type == cgltf_attribute_type_normal) acc_nrm = at->data;
            else if (at->type == cgltf_attribute_type_tangent) acc_tan = at->data;
            else if (at->type == cgltf_attribute_type_texcoord && at->index == 0) acc_uv0 = at->data;
            else if (at->type == cgltf_attribute_type_texcoord && at->index == 1) acc_uv1 = at->data;
            else if (at->type == cgltf_attribute_type_joints && at->index == 0) acc_jnt = at->data;
            else if (at->type == cgltf_attribute_type_weights && at->index == 0) acc_wt = at->data;
        }
        if (acc_pos == NULL) { r = LNV_ERR_INVALID_DATA; goto cleanup; }
        vcnt = (uint32_t)acc_pos->count;
        for (k = 0u; k < vcnt; ++k) {
            float tmp4[4] = {0};
            uint32_t tmpu[4] = {0};
            cgltf_accessor_read_float(acc_pos, k, tmp4, 3u);
            pos[v_cursor + k] = lnv_vec3(tmp4[0], tmp4[1], tmp4[2]);
            if (acc_nrm != NULL) {
                prim_has_nrm = true;
                cgltf_accessor_read_float(acc_nrm, k, tmp4, 3u);
                nrm[v_cursor + k] = lnv_vec3(tmp4[0], tmp4[1], tmp4[2]);
            }
            if (tan != NULL && acc_tan != NULL) {
                cgltf_accessor_read_float(acc_tan, k, tmp4, 4u);
                tan[v_cursor + k].x = tmp4[0]; tan[v_cursor + k].y = tmp4[1];
                tan[v_cursor + k].z = tmp4[2]; tan[v_cursor + k].w = tmp4[3];
            }
            if (acc_uv0 != NULL) {
                cgltf_accessor_read_float(acc_uv0, k, tmp4, 2u);
                uv0[v_cursor + k] = lnv_vec2(tmp4[0], tmp4[1]);
            }
            if (acc_uv1 != NULL) {
                cgltf_accessor_read_float(acc_uv1, k, tmp4, 2u);
                uv1[v_cursor + k] = lnv_vec2(tmp4[0], tmp4[1]);
            }
            if (joints != NULL && acc_jnt != NULL) {
                cgltf_accessor_read_uint(acc_jnt, k, tmpu, 4u);
                joints[(v_cursor + k) * 4u + 0u] = (uint16_t)tmpu[0];
                joints[(v_cursor + k) * 4u + 1u] = (uint16_t)tmpu[1];
                joints[(v_cursor + k) * 4u + 2u] = (uint16_t)tmpu[2];
                joints[(v_cursor + k) * 4u + 3u] = (uint16_t)tmpu[3];
            }
            if (weights != NULL && acc_wt != NULL) {
                cgltf_accessor_read_float(acc_wt, k, &weights[(v_cursor + k) * 4u], 4u);
            }
        }
        for (mi = 0u; mi < p->targets_count; ++mi) {
            const cgltf_morph_target *mt = &p->targets[mi];
            for (a = 0u; a < mt->attributes_count; ++a) {
                if (mt->attributes[a].type == cgltf_attribute_type_position && mt->attributes[a].data != NULL) {
                    cgltf_size mc = mt->attributes[a].data->count < vcnt ? mt->attributes[a].data->count : vcnt;
                    for (k = 0u; k < mc; ++k) {
                        float dp[3] = {0};
                        cgltf_accessor_read_float(mt->attributes[a].data, k, dp, 3u);
                        morph_pos[mi][v_cursor + k] = lnv_vec3(dp[0], dp[1], dp[2]);
                    }
                }
            }
        }

        if (p->indices != NULL) {
            icnt = (uint32_t)p->indices->count;
            for (k = 0u; k < icnt; ++k) {
                cgltf_uint idx = (cgltf_uint)cgltf_accessor_read_index(p->indices, k);
                if (idx >= vcnt) { r = LNV_ERR_INVALID_DATA; goto cleanup; }
                indices[i_cursor + k] = v_cursor + (uint32_t)idx;
            }
        } else {
            icnt = vcnt;
            for (k = 0u; k < icnt; ++k) indices[i_cursor + k] = v_cursor + (uint32_t)k;
        }
        (void)prim_has_nrm;

        sub.index_offset = i_cursor;
        sub.index_count = icnt;
        sub.vertex_offset = 0;
        sub.topology = (p->type == cgltf_primitive_type_lines) ? LNV_GPU_TOPOLOGY_LINE_LIST :
                       (p->type == cgltf_primitive_type_points) ? LNV_GPU_TOPOLOGY_POINT_LIST :
                                                                  LNV_GPU_TOPOLOGY_TRIANGLE_LIST;
        sub.bounds.min = lnv_vec3(1.0f, 1.0f, 1.0f);
        sub.bounds.max = lnv_vec3(-1.0f, -1.0f, -1.0f);
        subs[pi] = sub;

        if (p->material != NULL && mats != NULL && mat_count > 0u) {
            /* Material index resolved by caller if needed; default 0. */
            (void)mat_count;
            out_sub_mats[pi] = mats[0];
        } else if (mats != NULL && mat_count > 0u) {
            out_sub_mats[pi] = mats[0];
        }

        v_cursor += vcnt;
        i_cursor += icnt;
    }

    if (!has_nrm && tr->opts.generate_missing_normals) {
        lnv_mi_compute_flat_normals_(pos, total_v, indices, total_i, nrm);
    }

    md.vertex_count = total_v;
    md.positions = pos;
    md.normals = nrm;
    md.tangents = tan;
    md.uv0 = uv0;
    md.uv1 = uv1;
    md.joints = joints;
    md.weights = weights;
    md.index_format = LNV_R3D_INDEX_UINT32;
    md.indices = indices;
    md.index_count = total_i;
    md.submeshes = subs;
    md.submesh_count = sub_cnt;
    md.morph_targets = max_morphs > 0u ? morphs : NULL;
    md.morph_target_count = max_morphs;
    md.flags = tr->opts.retain_mesh_cpu_copy ? LNV_R3D_MESH_RETAIN_CPU_COPY : 0u;

    r = lnv_r3d_mesh_create(tr->r3d, &md, out_mesh);
    if (r == LNV_OK) {
        r = lnv_mi_push_mesh_(tr, *out_mesh);
        if (r != LNV_OK) lnv_r3d_mesh_destroy(tr->r3d, *out_mesh);
        else {
            tr->vertices_total += total_v;
            tr->triangles_total += total_i / 3u;
            *out_sub_count = sub_cnt;
        }
    }

cleanup:
    for (mi = 0u; mi < max_morphs; ++mi) {
        if (morph_pos[mi]) lnv_free(tr->alloc, morph_pos[mi], (size_t)total_v * sizeof(LnvVec3), LNV_ALIGNOF(LnvVec3));
    }
    if (subs) lnv_free(tr->alloc, subs, (size_t)sub_cnt * sizeof(LnvR3dSubmesh), LNV_ALIGNOF(LnvR3dSubmesh));
    if (indices) lnv_free(tr->alloc, indices, (size_t)total_i * sizeof(uint32_t), LNV_ALIGNOF(uint32_t));
    if (weights) lnv_free(tr->alloc, weights, (size_t)total_v * 4u * sizeof(float), 4u);
    if (joints) lnv_free(tr->alloc, joints, (size_t)total_v * 4u * sizeof(uint16_t), 4u);
    if (tan) lnv_free(tr->alloc, tan, (size_t)total_v * sizeof(LnvVec4), LNV_ALIGNOF(LnvVec4));
    if (uv1) lnv_free(tr->alloc, uv1, (size_t)total_v * sizeof(LnvVec2), LNV_ALIGNOF(LnvVec2));
    if (uv0) lnv_free(tr->alloc, uv0, (size_t)total_v * sizeof(LnvVec2), LNV_ALIGNOF(LnvVec2));
    if (nrm) lnv_free(tr->alloc, nrm, (size_t)total_v * sizeof(LnvVec3), LNV_ALIGNOF(LnvVec3));
    if (pos) lnv_free(tr->alloc, pos, (size_t)total_v * sizeof(LnvVec3), LNV_ALIGNOF(LnvVec3));
    return r;
}

static size_t mi_gltf_idx_(const void *base, const void *elem, size_t stride)
{
    return (size_t)(((const uint8_t *)elem - (const uint8_t *)base) / stride);
}

LnvResult lnv_model_import_gltf_memory(LnvScene3D *scene, const void *data, size_t byte_len,
                                       const LnvFileSystem *external_fs, const char *base_dir,
                                       const LnvModelImportOptions *opts,
                                       LnvS3dAsset *out_asset, LnvModelImportStats *out_stats)
{
    LnvMiResolvedOpts_ ropts;
    LnvMiTracker_ tr;
    MiCgltfMemCtx_ mctx;
    MiCgltfFileCtx_ fctx;
    cgltf_options copts;
    cgltf_data *cdata = NULL;
    cgltf_result cr;
    LnvResult r;
    LnvGpuTexture *img_texs = NULL;
    LnvR3dMaterial *mats = NULL;
    LnvR3dMesh *meshes = NULL;
    LnvS3dNode *nodes = NULL;
    LnvS3dSkin *skins = NULL;
    LnvR3dMaterial default_mat = {0};
    bool has_default_mat = false;
    cgltf_size i;

    if (out_asset != NULL) out_asset->id = 0u;
    if (scene == NULL || data == NULL || byte_len == 0u || out_asset == NULL) return LNV_ERR_INVALID_ARGUMENT;
    r = lnv_mi_resolve_opts_(opts, &ropts);
    if (r != LNV_OK) return r;
    if ((uint64_t)byte_len > ropts.max_file_bytes) return LNV_ERR_LIMIT_EXCEEDED;

    r = lnv_mi_tracker_init_(&tr, scene, &ropts);
    if (r != LNV_OK) return r;

    memset(&mctx, 0, sizeof(mctx));
    mctx.alloc = tr.alloc;
    mctx.budget_bytes = ropts.max_memory_budget_bytes;

    memset(&fctx, 0, sizeof(fctx));
    fctx.alloc = tr.alloc;
    fctx.fs = external_fs;
    fctx.base_dir = base_dir;
    fctx.allow_external = ropts.allow_external_files;
    fctx.ext_budget_bytes = LNV_MI_MAX_EXT_BYTES_;

    memset(&copts, 0, sizeof(copts));
    copts.memory.alloc_func = mi_cgltf_alloc_;
    copts.memory.free_func = mi_cgltf_free_;
    copts.memory.user_data = &mctx;
    copts.file.read = mi_cgltf_file_read_;
    copts.file.release = mi_cgltf_file_release_;
    copts.file.user_data = &fctx;

    cr = cgltf_parse(&copts, data, byte_len, &cdata);
    if (cr != cgltf_result_success) {
        r = mi_cgltf_res_to_lnv_(cr);
        lnv_mi_tracker_rollback_(&tr);
        return r;
    }

    r = mi_gltf_check_limits_(cdata, &ropts);
    if (r != LNV_OK) goto fail;

    cr = cgltf_validate(cdata);
    if (cr != cgltf_result_success) { r = LNV_ERR_INVALID_DATA; goto fail; }

    cr = cgltf_load_buffers(&copts, cdata, "");
    if (cr != cgltf_result_success) { r = mi_cgltf_res_to_lnv_(cr); goto fail; }

    if (cdata->images_count > 0u) {
        img_texs = (LnvGpuTexture *)lnv_alloc(tr.alloc, cdata->images_count * sizeof(LnvGpuTexture),
                                              LNV_ALIGNOF(LnvGpuTexture));
        if (!img_texs) { r = LNV_ERR_OUT_OF_MEMORY; goto fail; }
        memset(img_texs, 0, cdata->images_count * sizeof(LnvGpuTexture));
        for (i = 0u; i < cdata->images_count; ++i) {
            r = mi_gltf_load_image_(&tr, &cdata->images[i], true, external_fs, base_dir, &img_texs[i]);
            if (r != LNV_OK) goto fail;
        }
    }

    if (cdata->materials_count > 0u) {
        mats = (LnvR3dMaterial *)lnv_alloc(tr.alloc, cdata->materials_count * sizeof(LnvR3dMaterial),
                                           LNV_ALIGNOF(LnvR3dMaterial));
        if (!mats) { r = LNV_ERR_OUT_OF_MEMORY; goto fail; }
        memset(mats, 0, cdata->materials_count * sizeof(LnvR3dMaterial));
        for (i = 0u; i < cdata->materials_count; ++i) {
            const cgltf_material *cm = &cdata->materials[i];
            LnvR3dMaterialDesc md = lnv_r3d_material_desc_init();
            md.kind = cm->unlit ? LNV_R3D_MATERIAL_UNLIT : LNV_R3D_MATERIAL_PBR;
            md.double_sided = cm->double_sided != 0;
            md.alpha_mode = (cm->alpha_mode == cgltf_alpha_mode_mask) ? LNV_R3D_ALPHA_MASK :
                            (cm->alpha_mode == cgltf_alpha_mode_blend) ? LNV_R3D_ALPHA_BLEND : LNV_R3D_ALPHA_OPAQUE;
            md.alpha_cutoff = cm->alpha_cutoff;
            md.emissive_factor = lnv_vec3(cm->emissive_factor[0], cm->emissive_factor[1], cm->emissive_factor[2]);
            if (cm->has_pbr_metallic_roughness) {
                const cgltf_pbr_metallic_roughness *p = &cm->pbr_metallic_roughness;
                md.base_color_factor.r = p->base_color_factor[0];
                md.base_color_factor.g = p->base_color_factor[1];
                md.base_color_factor.b = p->base_color_factor[2];
                md.base_color_factor.a = p->base_color_factor[3];
                md.metallic_factor = p->metallic_factor;
                md.roughness_factor = p->roughness_factor;
                if (p->base_color_texture.texture && p->base_color_texture.texture->image && img_texs) {
                    size_t ii = mi_gltf_idx_(cdata->images, p->base_color_texture.texture->image, sizeof(cgltf_image));
                    md.base_color_tex.texture = img_texs[ii];
                    md.base_color_tex.transform = mi_gltf_tex_xform_(&p->base_color_texture);
                }
            }
            if (cm->normal_texture.texture && cm->normal_texture.texture->image && img_texs) {
                size_t ii = mi_gltf_idx_(cdata->images, cm->normal_texture.texture->image, sizeof(cgltf_image));
                md.normal_tex.texture = img_texs[ii];
                md.normal_scale = cm->normal_texture.scale;
                md.normal_tex.transform = mi_gltf_tex_xform_(&cm->normal_texture);
            }
            r = lnv_r3d_material_create(tr.r3d, &md, &mats[i]);
            if (r != LNV_OK) goto fail;
            r = lnv_mi_push_material_(&tr, mats[i]);
            if (r != LNV_OK) { lnv_r3d_material_destroy(tr.r3d, mats[i]); goto fail; }
        }
    } else {
        LnvR3dMaterialDesc md = lnv_r3d_material_desc_init();
        r = lnv_r3d_material_create(tr.r3d, &md, &default_mat);
        if (r != LNV_OK) goto fail;
        r = lnv_mi_push_material_(&tr, default_mat);
        if (r != LNV_OK) { lnv_r3d_material_destroy(tr.r3d, default_mat); goto fail; }
        has_default_mat = true;
    }

    if (cdata->meshes_count > 0u) {
        meshes = (LnvR3dMesh *)lnv_alloc(tr.alloc, cdata->meshes_count * sizeof(LnvR3dMesh), LNV_ALIGNOF(LnvR3dMesh));
        if (!meshes) { r = LNV_ERR_OUT_OF_MEMORY; goto fail; }
        memset(meshes, 0, cdata->meshes_count * sizeof(LnvR3dMesh));
        for (i = 0u; i < cdata->meshes_count; ++i) {
            const cgltf_mesh *cm = &cdata->meshes[i];
            LnvR3dMaterial sub_mats[LNV_MI_MAX_PRIMITIVES_];
            uint32_t sub_cnt = 0u;
            cgltf_size pi;
            const LnvR3dMaterial *mat_pool = mats ? mats : (has_default_mat ? &default_mat : NULL);
            cgltf_size mat_pool_cnt = mats ? cdata->materials_count : (has_default_mat ? 1u : 0u);
            r = mi_gltf_build_mesh_(&tr, cm, mat_pool, mat_pool_cnt, &meshes[i], sub_mats, &sub_cnt);
            if (r != LNV_OK) goto fail;
            for (pi = 0u; pi < cm->primitives_count; ++pi) {
                if (cm->primitives[pi].material && mats) {
                    size_t mi = mi_gltf_idx_(cdata->materials, cm->primitives[pi].material, sizeof(cgltf_material));
                    if (mi < cdata->materials_count) sub_mats[pi] = mats[mi];
                }
            }
        }
    }

    r = lnv_s3d_node_create(scene, ropts.parent_node, "gltf_root", &tr.root_node);
    if (r != LNV_OK) goto fail;

    if (cdata->nodes_count > 0u) {
        nodes = (LnvS3dNode *)lnv_alloc(tr.alloc, cdata->nodes_count * sizeof(LnvS3dNode), LNV_ALIGNOF(LnvS3dNode));
        if (!nodes) { r = LNV_ERR_OUT_OF_MEMORY; goto fail; }
        memset(nodes, 0, cdata->nodes_count * sizeof(LnvS3dNode));
        /* First pass: create all nodes under root so parent order never matters, then reparent. */
        for (i = 0u; i < cdata->nodes_count; ++i) {
            r = lnv_s3d_node_create(scene, tr.root_node, cdata->nodes[i].name, &nodes[i]);
            if (r != LNV_OK) goto fail;
            r = lnv_mi_push_node_(&tr, nodes[i]);
            if (r != LNV_OK) { lnv_s3d_node_destroy(scene, nodes[i]); goto fail; }
        }
        for (i = 0u; i < cdata->nodes_count; ++i) {
            const cgltf_node *cn = &cdata->nodes[i];
            if (cn->parent != NULL) {
                size_t pi = mi_gltf_idx_(cdata->nodes, cn->parent, sizeof(cgltf_node));
                r = lnv_s3d_node_set_parent(scene, nodes[i], nodes[pi]);
                if (r != LNV_OK) goto fail;
            }
            if (cn->has_matrix) {
                LnvS3dTransform trs;
                mi_gltf_decompose_mat4_(cn->matrix, &trs);
                r = lnv_s3d_node_set_trs(scene, nodes[i], &trs);
            } else {
                LnvS3dTransform trs = lnv_s3d_transform_init();
                if (cn->has_translation) trs.translation = lnv_vec3(cn->translation[0], cn->translation[1], cn->translation[2]);
                if (cn->has_rotation) {
                    trs.rotation.x = cn->rotation[0]; trs.rotation.y = cn->rotation[1];
                    trs.rotation.z = cn->rotation[2]; trs.rotation.w = cn->rotation[3];
                }
                if (cn->has_scale) trs.scale = lnv_vec3(cn->scale[0], cn->scale[1], cn->scale[2]);
                r = lnv_s3d_node_set_trs(scene, nodes[i], &trs);
            }
            if (r != LNV_OK) goto fail;

            if (cn->mesh != NULL && meshes != NULL) {
                size_t mi = mi_gltf_idx_(cdata->meshes, cn->mesh, sizeof(cgltf_mesh));
                LnvR3dMaterial sub_mats[LNV_MI_MAX_PRIMITIVES_];
                uint32_t pm_cnt = (uint32_t)cn->mesh->primitives_count;
                cgltf_size pi;
                for (pi = 0u; pi < cn->mesh->primitives_count; ++pi) {
                    if (cn->mesh->primitives[pi].material && mats) {
                        size_t mati = mi_gltf_idx_(cdata->materials, cn->mesh->primitives[pi].material, sizeof(cgltf_material));
                        sub_mats[pi] = mats[mati];
                    } else {
                        sub_mats[pi] = mats ? mats[0] : default_mat;
                    }
                }
                r = lnv_s3d_node_set_mesh(scene, nodes[i], meshes[mi], sub_mats, pm_cnt);
                if (r != LNV_OK) goto fail;
            }
            if (cn->camera != NULL) {
                LnvR3dCamera cam = lnv_r3d_camera_init();
                if (cn->camera->type == cgltf_camera_type_orthographic) {
                    cam.projection = LNV_R3D_PROJ_ORTHOGRAPHIC;
                    cam.ortho_width = cn->camera->data.orthographic.xmag * 2.0f;
                    cam.ortho_height = cn->camera->data.orthographic.ymag * 2.0f;
                    cam.z_near = cn->camera->data.orthographic.znear;
                    cam.z_far = cn->camera->data.orthographic.zfar;
                } else {
                    cam.projection = LNV_R3D_PROJ_PERSPECTIVE;
                    cam.fov_y_rad = cn->camera->data.perspective.yfov;
                    cam.aspect = cn->camera->data.perspective.aspect_ratio;
                    cam.z_near = cn->camera->data.perspective.znear;
                    cam.z_far = cn->camera->data.perspective.has_zfar ? cn->camera->data.perspective.zfar : 0.0f;
                }
                r = lnv_s3d_node_set_camera(scene, nodes[i], &cam);
                if (r != LNV_OK) goto fail;
            }
            if (cn->light != NULL) {
                LnvR3dLight lt = lnv_r3d_light_init();
                lt.color = lnv_vec3(cn->light->color[0], cn->light->color[1], cn->light->color[2]);
                lt.intensity = cn->light->intensity;
                lt.range = cn->light->range;
                lt.kind = (cn->light->type == cgltf_light_type_point) ? LNV_R3D_LIGHT_POINT :
                          (cn->light->type == cgltf_light_type_spot)  ? LNV_R3D_LIGHT_SPOT :
                                                                        LNV_R3D_LIGHT_DIRECTIONAL;
                lt.inner_cone_rad = cn->light->spot_inner_cone_angle;
                lt.outer_cone_rad = cn->light->spot_outer_cone_angle;
                r = lnv_s3d_node_set_light(scene, nodes[i], &lt);
                if (r != LNV_OK) goto fail;
            }
        }
    }

    if (cdata->skins_count > 0u && nodes != NULL) {
        skins = (LnvS3dSkin *)lnv_alloc(tr.alloc, cdata->skins_count * sizeof(LnvS3dSkin), LNV_ALIGNOF(LnvS3dSkin));
        if (!skins) { r = LNV_ERR_OUT_OF_MEMORY; goto fail; }
        for (i = 0u; i < cdata->skins_count; ++i) {
            const cgltf_skin *cs = &cdata->skins[i];
            LnvS3dNode jnodes[LNV_MI_MAX_JOINTS_];
            LnvMat4 ibms[LNV_MI_MAX_JOINTS_];
            LnvS3dSkinDesc sd = lnv_s3d_skin_desc_init();
            cgltf_size ji;
            for (ji = 0u; ji < cs->joints_count; ++ji) {
                size_t ni = mi_gltf_idx_(cdata->nodes, cs->joints[ji], sizeof(cgltf_node));
                jnodes[ji] = nodes[ni];
                if (cs->inverse_bind_matrices != NULL) {
                    cgltf_accessor_read_float(cs->inverse_bind_matrices, ji, ibms[ji].m, 16u);
                } else {
                    ibms[ji] = lnv_mat4_identity();
                }
            }
            sd.joints = jnodes;
            sd.inverse_bind_matrices = ibms;
            sd.joint_count = (uint32_t)cs->joints_count;
            if (cs->skeleton != NULL) {
                size_t si = mi_gltf_idx_(cdata->nodes, cs->skeleton, sizeof(cgltf_node));
                sd.skeleton_root = nodes[si];
            }
            r = lnv_s3d_skin_create(scene, &sd, &skins[i]);
            if (r != LNV_OK) goto fail;
            r = lnv_mi_push_skin_(&tr, skins[i]);
            if (r != LNV_OK) { lnv_s3d_skin_destroy(scene, skins[i]); goto fail; }
        }
        for (i = 0u; i < cdata->nodes_count; ++i) {
            if (cdata->nodes[i].skin != NULL) {
                size_t si = mi_gltf_idx_(cdata->skins, cdata->nodes[i].skin, sizeof(cgltf_skin));
                r = lnv_s3d_node_set_skin(scene, nodes[i], skins[si]);
                if (r != LNV_OK) goto fail;
            }
        }
    }

    for (i = 0u; i < cdata->animations_count; ++i) {
        const cgltf_animation *ca = &cdata->animations[i];
        LnvS3dAnimChannelDesc *chs = NULL;
        uint32_t ch_cnt = 0u;
        cgltf_size ci;
        float **ch_bufs = NULL;
        size_t *ch_sizes = NULL;
        LnvS3dClip clip = {0};
        LnvS3dClipDesc cd = lnv_s3d_clip_desc_init();
        if (ca->channels_count == 0u) continue;
        chs = (LnvS3dAnimChannelDesc *)lnv_alloc(tr.alloc, ca->channels_count * sizeof(LnvS3dAnimChannelDesc),
                                                 LNV_ALIGNOF(LnvS3dAnimChannelDesc));
        ch_bufs = (float **)lnv_alloc(tr.alloc, ca->channels_count * 2u * sizeof(float *), LNV_ALIGNOF(float *));
        ch_sizes = (size_t *)lnv_alloc(tr.alloc, ca->channels_count * 2u * sizeof(size_t), LNV_ALIGNOF(size_t));
        if (!chs || !ch_bufs || !ch_sizes) {
            if (ch_sizes) lnv_free(tr.alloc, ch_sizes, ca->channels_count * 2u * sizeof(size_t), LNV_ALIGNOF(size_t));
            if (ch_bufs) lnv_free(tr.alloc, ch_bufs, ca->channels_count * 2u * sizeof(float *), LNV_ALIGNOF(float *));
            if (chs) lnv_free(tr.alloc, chs, ca->channels_count * sizeof(LnvS3dAnimChannelDesc), LNV_ALIGNOF(LnvS3dAnimChannelDesc));
            r = LNV_ERR_OUT_OF_MEMORY;
            goto fail;
        }
        memset(chs, 0, ca->channels_count * sizeof(LnvS3dAnimChannelDesc));
        memset(ch_bufs, 0, ca->channels_count * 2u * sizeof(float *));
        memset(ch_sizes, 0, ca->channels_count * 2u * sizeof(size_t));

        for (ci = 0u; ci < ca->channels_count; ++ci) {
            const cgltf_animation_channel *cch = &ca->channels[ci];
            const cgltf_animation_sampler *smp = cch->sampler;
            uint32_t kcnt, comp, mult;
            cgltf_size k;
            float *ts = NULL, *vs = NULL;
            size_t ni;
            if (!cch->target_node || !smp || !smp->input || !smp->output || !nodes) continue;
            if (cch->target_path == cgltf_animation_path_type_invalid) continue;
            ni = mi_gltf_idx_(cdata->nodes, cch->target_node, sizeof(cgltf_node));
            kcnt = (uint32_t)smp->input->count;
            if (kcnt == 0u) continue;
            comp = (cch->target_path == cgltf_animation_path_type_rotation) ? 4u :
                   (cch->target_path == cgltf_animation_path_type_weights) ?
                       (uint32_t)(smp->output->count / (smp->input->count *
                           (smp->interpolation == cgltf_interpolation_type_cubic_spline ? 3u : 1u))) : 3u;
            if (comp == 0u || (cch->target_path == cgltf_animation_path_type_weights && comp > LNV_MI_MAX_MORPHS_)) {
                continue;
            }
            mult = (smp->interpolation == cgltf_interpolation_type_cubic_spline) ? 3u : 1u;
            ts = (float *)lnv_alloc(tr.alloc, (size_t)kcnt * sizeof(float), 4u);
            vs = (float *)lnv_alloc(tr.alloc, (size_t)kcnt * comp * mult * sizeof(float), 4u);
            if (!ts || !vs) {
                if (ts) lnv_free(tr.alloc, ts, (size_t)kcnt * sizeof(float), 4u);
                if (vs) lnv_free(tr.alloc, vs, (size_t)kcnt * comp * mult * sizeof(float), 4u);
                r = LNV_ERR_OUT_OF_MEMORY;
                break;
            }
            for (k = 0u; k < kcnt; ++k) {
                float ts_val[4] = {0};
                cgltf_accessor_read_float(smp->input, (cgltf_size)k, ts_val, 1u);
                ts[k] = ts_val[0];
            }
            if (cch->target_path == cgltf_animation_path_type_weights) {
                cgltf_accessor_unpack_floats(smp->output, vs, (cgltf_size)kcnt * comp * mult);
            } else {
                for (k = 0u; k < (cgltf_size)kcnt * mult; ++k) {
                    cgltf_accessor_read_float(smp->output, k, &vs[k * comp], comp);
                }
            }
            ch_bufs[ch_cnt * 2u + 0u] = ts;
            ch_sizes[ch_cnt * 2u + 0u] = (size_t)kcnt * sizeof(float);
            ch_bufs[ch_cnt * 2u + 1u] = vs;
            ch_sizes[ch_cnt * 2u + 1u] = (size_t)kcnt * comp * mult * sizeof(float);

            chs[ch_cnt].target_node = nodes[ni];
            chs[ch_cnt].path = (cch->target_path == cgltf_animation_path_type_rotation) ? LNV_S3D_ANIM_ROTATION :
                               (cch->target_path == cgltf_animation_path_type_scale) ? LNV_S3D_ANIM_SCALE :
                               (cch->target_path == cgltf_animation_path_type_weights) ? LNV_S3D_ANIM_WEIGHTS :
                                                                                         LNV_S3D_ANIM_TRANSLATION;
            chs[ch_cnt].interpolation = (smp->interpolation == cgltf_interpolation_type_step) ? LNV_S3D_INTERP_STEP :
                                        (smp->interpolation == cgltf_interpolation_type_cubic_spline) ? LNV_S3D_INTERP_CUBICSPLINE :
                                                                                                        LNV_S3D_INTERP_LINEAR;
            chs[ch_cnt].times_sec = ts;
            chs[ch_cnt].values = vs;
            chs[ch_cnt].keyframe_count = kcnt;
            chs[ch_cnt].morph_count = (cch->target_path == cgltf_animation_path_type_weights) ? comp : 0u;
            ch_cnt++;
        }
        if (r == LNV_OK && ch_cnt > 0u) {
            cd.name = ca->name;
            cd.channels = chs;
            cd.channel_count = ch_cnt;
            r = lnv_s3d_clip_create(scene, &cd, &clip);
            if (r == LNV_OK) {
                r = lnv_mi_push_clip_(&tr, clip);
                if (r != LNV_OK) lnv_s3d_clip_destroy(scene, clip);
            }
        }
        for (ci = 0u; ci < ca->channels_count * 2u; ++ci) {
            if (ch_bufs[ci] != NULL) lnv_free(tr.alloc, ch_bufs[ci], ch_sizes[ci], 4u);
        }
        lnv_free(tr.alloc, ch_sizes, ca->channels_count * 2u * sizeof(size_t), LNV_ALIGNOF(size_t));
        lnv_free(tr.alloc, ch_bufs, ca->channels_count * 2u * sizeof(float *), LNV_ALIGNOF(float *));
        lnv_free(tr.alloc, chs, ca->channels_count * sizeof(LnvS3dAnimChannelDesc), LNV_ALIGNOF(LnvS3dAnimChannelDesc));
        if (r != LNV_OK) goto fail;
    }

    if (skins) lnv_free(tr.alloc, skins, cdata->skins_count * sizeof(LnvS3dSkin), LNV_ALIGNOF(LnvS3dSkin));
    if (nodes) lnv_free(tr.alloc, nodes, cdata->nodes_count * sizeof(LnvS3dNode), LNV_ALIGNOF(LnvS3dNode));
    if (meshes) lnv_free(tr.alloc, meshes, cdata->meshes_count * sizeof(LnvR3dMesh), LNV_ALIGNOF(LnvR3dMesh));
    if (mats) lnv_free(tr.alloc, mats, cdata->materials_count * sizeof(LnvR3dMaterial), LNV_ALIGNOF(LnvR3dMaterial));
    if (img_texs) lnv_free(tr.alloc, img_texs, cdata->images_count * sizeof(LnvGpuTexture), LNV_ALIGNOF(LnvGpuTexture));
    cgltf_free(cdata);
    return lnv_mi_tracker_finalize_(&tr, out_asset, out_stats);

fail:
    if (skins) lnv_free(tr.alloc, skins, cdata->skins_count * sizeof(LnvS3dSkin), LNV_ALIGNOF(LnvS3dSkin));
    if (nodes) lnv_free(tr.alloc, nodes, cdata->nodes_count * sizeof(LnvS3dNode), LNV_ALIGNOF(LnvS3dNode));
    if (meshes) lnv_free(tr.alloc, meshes, cdata->meshes_count * sizeof(LnvR3dMesh), LNV_ALIGNOF(LnvR3dMesh));
    if (mats) lnv_free(tr.alloc, mats, cdata->materials_count * sizeof(LnvR3dMaterial), LNV_ALIGNOF(LnvR3dMaterial));
    if (img_texs) lnv_free(tr.alloc, img_texs, cdata->images_count * sizeof(LnvGpuTexture), LNV_ALIGNOF(LnvGpuTexture));
    if (cdata) cgltf_free(cdata);
    lnv_mi_tracker_rollback_(&tr);
    return r;
}

LnvResult lnv_model_import_gltf_fs(LnvScene3D *scene, const LnvFileSystem *fs, const char *path,
                                   const LnvModelImportOptions *opts,
                                   LnvS3dAsset *out_asset, LnvModelImportStats *out_stats)
{
    LnvMiResolvedOpts_ ropts;
    void *data = NULL;
    size_t sz = 0u;
    const LnvAllocator *alloc;
    LnvResult r;
    char base_dir[1024];
    const char *slash;

    if (out_asset != NULL) out_asset->id = 0u;
    if (scene == NULL || fs == NULL || path == NULL || out_asset == NULL) return LNV_ERR_INVALID_ARGUMENT;
    r = lnv_mi_resolve_opts_(opts, &ropts);
    if (r != LNV_OK) return r;

    alloc = lnv_s3d_get_allocator_(scene);
    r = lnv_mi_read_sandbox_file_(fs, path, ropts.max_file_bytes, alloc, &data, &sz);
    if (r != LNV_OK) return r;

    base_dir[0] = '\0';
    slash = strrchr(path, '/');
    if (slash == NULL) slash = strrchr(path, '\\');
    if (slash != NULL && (size_t)(slash - path) < sizeof(base_dir)) {
        size_t bl = (size_t)(slash - path);
        memcpy(base_dir, path, bl);
        base_dir[bl] = '\0';
    }
    r = lnv_model_import_gltf_memory(scene, data, sz, fs, base_dir, opts, out_asset, out_stats);
    if (data != NULL) lnv_free(alloc, data, sz, 16u);
    return r;
}

LnvResult lnv_mi_fuzz_validate_gltf_(const void *data, size_t byte_len)
{
    LnvMiResolvedOpts_ ropts;
    MiCgltfMemCtx_ mctx;
    MiCgltfFileCtx_ fctx;
    cgltf_options copts;
    cgltf_data *cdata = NULL;
    cgltf_result cr;
    LnvResult r;
    if (data == NULL || byte_len == 0u) return LNV_ERR_INVALID_ARGUMENT;
    lnv_mi_resolve_opts_(NULL, &ropts);
    if ((uint64_t)byte_len > ropts.max_file_bytes) return LNV_ERR_LIMIT_EXCEEDED;

    memset(&mctx, 0, sizeof(mctx));
    mctx.alloc = lnv_default_allocator();
    mctx.budget_bytes = ropts.max_memory_budget_bytes;

    memset(&fctx, 0, sizeof(fctx));
    fctx.alloc = mctx.alloc;
    fctx.allow_external = false;

    memset(&copts, 0, sizeof(copts));
    copts.memory.alloc_func = mi_cgltf_alloc_;
    copts.memory.free_func = mi_cgltf_free_;
    copts.memory.user_data = &mctx;
    copts.file.read = mi_cgltf_file_read_;
    copts.file.release = mi_cgltf_file_release_;
    copts.file.user_data = &fctx;

    cr = cgltf_parse(&copts, data, byte_len, &cdata);
    if (cr != cgltf_result_success) return mi_cgltf_res_to_lnv_(cr);
    r = mi_gltf_check_limits_(cdata, &ropts);
    if (r == LNV_OK && cgltf_validate(cdata) != cgltf_result_success) r = LNV_ERR_INVALID_DATA;
    cgltf_free(cdata);
    return r;
}
