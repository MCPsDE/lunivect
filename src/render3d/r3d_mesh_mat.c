/*
 * Lunivect Render3D - LnvR3dMesh and LnvR3dMaterial management (T6-R3D-01, RFC-0024).
 * SPDX-License-Identifier: MIT
 */
#include "r3d_internal.h"

static void r3d_copy_debug_name_(char dst[LNV_GPU_DEBUG_NAME_MAX], const char *src, const char *fallback)
{
    const char *s = (src != NULL && src[0] != '\0') ? src : fallback;
    size_t n = strlen(s);
    if (n >= LNV_GPU_DEBUG_NAME_MAX) n = LNV_GPU_DEBUG_NAME_MAX - 1u;
    memcpy(dst, s, n);
    dst[n] = '\0';
}

static bool r3d_bounds_needs_compute_(LnvR3dBounds b)
{
    if (b.min.x > b.max.x || b.min.y > b.max.y || b.min.z > b.max.z) return true;
    if (b.min.x == 0.0f && b.min.y == 0.0f && b.min.z == 0.0f &&
        b.max.x == 0.0f && b.max.y == 0.0f && b.max.z == 0.0f) {
        return true;
    }
    return false;
}

static void r3d_bounds_expand_(LnvR3dBounds *b, LnvVec3 p)
{
    if (p.x < b->min.x) b->min.x = p.x;
    if (p.y < b->min.y) b->min.y = p.y;
    if (p.z < b->min.z) b->min.z = p.z;
    if (p.x > b->max.x) b->max.x = p.x;
    if (p.y > b->max.y) b->max.y = p.y;
    if (p.z > b->max.z) b->max.z = p.z;
}

static LnvR3dBounds r3d_bounds_empty_(void)
{
    LnvR3dBounds b;
    b.min = lnv_vec3(FLT_MAX, FLT_MAX, FLT_MAX);
    b.max = lnv_vec3(-FLT_MAX, -FLT_MAX, -FLT_MAX);
    return b;
}

static bool r3d_topology_valid_(LnvGpuTopology t)
{
    return t == LNV_GPU_TOPOLOGY_TRIANGLE_LIST ||
           t == LNV_GPU_TOPOLOGY_LINE_LIST ||
           t == LNV_GPU_TOPOLOGY_POINT_LIST;
}

void lnv_r3d_mesh_free_payload_(LnvRender3D *r3d, LnvR3dMesh_ *m)
{
    const LnvAllocator *a = r3d->allocator;
    LnvGpuBuffer zero = {0};
    if (m == NULL) return;
    lnv_gpu_buffer_destroy(r3d->device, m->vb);
    lnv_gpu_buffer_destroy(r3d->device, m->ib);
    m->vb = zero;
    m->ib = zero;
    if (m->submeshes != NULL) {
        lnv_free(a, m->submeshes, (size_t)m->submesh_count * sizeof(LnvR3dSubmesh), LNV_ALIGNOF(LnvR3dSubmesh));
        m->submeshes = NULL;
    }
    if (m->cpu_vertices != NULL) {
        lnv_free(a, m->cpu_vertices, m->cpu_vertices_bytes, LNV_ALIGNOF(LnvR3dVertex_));
        m->cpu_vertices = NULL;
        m->cpu_vertices_bytes = 0u;
    }
    if (m->cpu_indices != NULL) {
        lnv_free(a, m->cpu_indices, m->cpu_indices_bytes, 4u);
        m->cpu_indices = NULL;
        m->cpu_indices_bytes = 0u;
    }
}

LnvResult lnv_r3d_mesh_reupload_retained_(LnvRender3D *r3d, uint64_t new_gen)
{
    uint32_t cursor = 0u;
    uint64_t h = 0u;
    void *payload = NULL;
    while (lnv_handle_table_next(&r3d->meshes, &cursor, &h, &payload)) {
        LnvR3dMesh_ *m = (LnvR3dMesh_ *)payload;
        if ((m->flags & LNV_R3D_MESH_RETAIN_CPU_COPY) != 0u && m->cpu_vertices != NULL) {
            LnvResult r = lnv_gpu_buffer_update(r3d->device, m->vb, 0u, m->cpu_vertices,
                                                (uint64_t)m->cpu_vertices_bytes);
            if (r != LNV_OK) return r;
            if (m->ib.id != 0u && m->cpu_indices != NULL) {
                r = lnv_gpu_buffer_update(r3d->device, m->ib, 0u, m->cpu_indices, (uint64_t)m->cpu_indices_bytes);
                if (r != LNV_OK) return r;
            }
            m->gpu_generation = new_gen;
        }
    }
    return LNV_OK;
}

static LnvResult r3d_mesh_build_(LnvRender3D *r3d, const LnvR3dMeshDesc *desc, LnvR3dMesh_ *out_m, bool is_update)
{
    const LnvAllocator *a = r3d->allocator;
    LnvR3dVertex_ *verts = NULL;
    size_t verts_bytes = 0u;
    void *idx_copy = NULL;
    size_t idx_bytes = 0u;
    size_t idx_elem = 0u;
    LnvR3dSubmesh *subs = NULL;
    uint32_t sub_count = 0u;
    LnvR3dBounds total_bounds = r3d_bounds_empty_();
    LnvGpuBuffer new_vb = {0};
    LnvGpuBuffer new_ib = {0};
    bool need_rebase = false;
    bool has_base_vertex = (r3d->gpu_caps.features & LNV_GPU_FEATURE_DRAW_BASE_VERTEX) != 0u;
    LnvR3dIndexFormat final_idx_fmt;
    uint32_t i, s;
    LnvResult r = LNV_OK;

    if (desc == NULL || desc->size < (uint32_t)sizeof(LnvR3dMeshDesc)) {
        return lnv_context_fail(r3d->ctx, LNV_ERR_INVALID_ARGUMENT, "lnv_r3d_mesh: invalid LnvR3dMeshDesc");
    }
    if (desc->vertex_count == 0u || desc->positions == NULL) {
        return lnv_context_fail(r3d->ctx, LNV_ERR_INVALID_ARGUMENT, "lnv_r3d_mesh: vertex_count >= 1 and positions required");
    }
    if (desc->vertex_count > LNV_R3D_MAX_VERTICES_HARD) {
        return lnv_context_fail(r3d->ctx, LNV_ERR_LIMIT_EXCEEDED, "lnv_r3d_mesh: vertex_count %u exceeds cap %u",
                                desc->vertex_count, LNV_R3D_MAX_VERTICES_HARD);
    }
    if ((desc->flags & ~(LNV_R3D_MESH_DYNAMIC | LNV_R3D_MESH_RETAIN_CPU_COPY)) != 0u) {
        return lnv_context_fail(r3d->ctx, LNV_ERR_INVALID_ARGUMENT, "lnv_r3d_mesh: unknown mesh flags 0x%x",
                                (unsigned)desc->flags);
    }
    if ((desc->joints != NULL) != (desc->weights != NULL)) {
        return lnv_context_fail(r3d->ctx, LNV_ERR_INVALID_ARGUMENT, "lnv_r3d_mesh: joints and weights must pair");
    }
    if (desc->morph_target_count > LNV_R3D_MAX_MORPH_TARGETS) {
        return lnv_context_fail(r3d->ctx, LNV_ERR_LIMIT_EXCEEDED, "lnv_r3d_mesh: morph_target_count > %u",
                                LNV_R3D_MAX_MORPH_TARGETS);
    }
    if (desc->morph_target_count > 0u && desc->morph_targets == NULL) {
        return lnv_context_fail(r3d->ctx, LNV_ERR_INVALID_ARGUMENT, "lnv_r3d_mesh: morph_targets NULL");
    }

    if (desc->index_format == LNV_R3D_INDEX_NONE) {
        if (desc->index_count != 0u || desc->indices != NULL) {
            return lnv_context_fail(r3d->ctx, LNV_ERR_INVALID_ARGUMENT,
                                    "lnv_r3d_mesh: index_count/indices must be 0/NULL when index_format == NONE");
        }
    } else if (desc->index_format == LNV_R3D_INDEX_UINT16 || desc->index_format == LNV_R3D_INDEX_UINT32) {
        if (desc->index_count == 0u || desc->indices == NULL) {
            return lnv_context_fail(r3d->ctx, LNV_ERR_INVALID_ARGUMENT,
                                    "lnv_r3d_mesh: indices and index_count > 0 required for indexed mesh");
        }
        if (desc->index_count > LNV_R3D_MAX_INDICES_HARD) {
            return lnv_context_fail(r3d->ctx, LNV_ERR_LIMIT_EXCEEDED, "lnv_r3d_mesh: index_count %u exceeds cap %u",
                                    desc->index_count, LNV_R3D_MAX_INDICES_HARD);
        }
        idx_elem = (desc->index_format == LNV_R3D_INDEX_UINT16) ? 2u : 4u;
    } else {
        return lnv_context_fail(r3d->ctx, LNV_ERR_INVALID_ARGUMENT, "lnv_r3d_mesh: unknown index_format %u",
                                (unsigned)desc->index_format);
    }

    if (desc->submeshes == NULL) {
        if (desc->submesh_count != 0u) {
            return lnv_context_fail(r3d->ctx, LNV_ERR_INVALID_ARGUMENT, "lnv_r3d_mesh: submeshes NULL with count > 0");
        }
        sub_count = 1u;
    } else {
        if (desc->submesh_count == 0u) {
            return lnv_context_fail(r3d->ctx, LNV_ERR_INVALID_ARGUMENT, "lnv_r3d_mesh: submesh_count must be > 0");
        }
        if (desc->submesh_count > LNV_R3D_MAX_SUBMESHES_HARD) {
            return lnv_context_fail(r3d->ctx, LNV_ERR_LIMIT_EXCEEDED, "lnv_r3d_mesh: submesh_count > %u",
                                    LNV_R3D_MAX_SUBMESHES_HARD);
        }
        sub_count = desc->submesh_count;
    }

    if (lnv_mul_overflow_size((size_t)desc->vertex_count, sizeof(LnvR3dVertex_), &verts_bytes)) {
        return lnv_context_fail(r3d->ctx, LNV_ERR_LIMIT_EXCEEDED, "lnv_r3d_mesh: vertex buffer size overflow");
    }

    /* Validate positions and build packed interleaved vertex array. */
    verts = (LnvR3dVertex_ *)lnv_alloc(a, verts_bytes, LNV_ALIGNOF(LnvR3dVertex_));
    if (verts == NULL) return lnv_context_fail(r3d->ctx, LNV_ERR_OUT_OF_MEMORY, "lnv_r3d_mesh: out of memory");

    for (i = 0u; i < desc->vertex_count; ++i) {
        LnvVec3 p = desc->positions[i];
        LnvVec3 n = desc->normals != NULL ? desc->normals[i] : lnv_vec3(0.0f, 1.0f, 0.0f);
        LnvVec4 t = desc->tangents != NULL ? desc->tangents[i] : lnv_vec4(1.0f, 0.0f, 0.0f, 1.0f);
        LnvVec2 uv0 = desc->uv0 != NULL ? desc->uv0[i] : lnv_vec2(0.0f, 0.0f);
        LnvVec2 uv1 = desc->uv1 != NULL ? desc->uv1[i] : uv0;
        LnvColor8 c = desc->colors != NULL ? desc->colors[i] : lnv_color8(255u, 255u, 255u, 255u);
        if (!lnv_r3d_vec3_is_finite_(p)) {
            r = lnv_context_fail(r3d->ctx, LNV_ERR_INVALID_ARGUMENT, "lnv_r3d_mesh: non-finite vertex position");
            goto fail;
        }
        verts[i].pos[0] = p.x; verts[i].pos[1] = p.y; verts[i].pos[2] = p.z;
        verts[i].normal[0] = n.x; verts[i].normal[1] = n.y; verts[i].normal[2] = n.z;
        verts[i].tangent[0] = t.x; verts[i].tangent[1] = t.y; verts[i].tangent[2] = t.z; verts[i].tangent[3] = t.w;
        verts[i].uv01[0] = uv0.x; verts[i].uv01[1] = uv0.y; verts[i].uv01[2] = uv1.x; verts[i].uv01[3] = uv1.y;
        verts[i].color[0] = c.r; verts[i].color[1] = c.g; verts[i].color[2] = c.b; verts[i].color[3] = c.a;
    }

    if (desc->joints != NULL) {
        size_t jn = (size_t)desc->vertex_count * 4u;
        size_t k;
        for (k = 0u; k < jn; ++k) {
            if (desc->joints[k] >= LNV_R3D_MAX_JOINTS) {
                r = lnv_context_fail(r3d->ctx, LNV_ERR_INVALID_ARGUMENT, "lnv_r3d_mesh: joint index >= %u",
                                     LNV_R3D_MAX_JOINTS);
                goto fail;
            }
        }
    }

    subs = (LnvR3dSubmesh *)lnv_alloc(a, (size_t)sub_count * sizeof(LnvR3dSubmesh), LNV_ALIGNOF(LnvR3dSubmesh));
    if (subs == NULL) {
        r = lnv_context_fail(r3d->ctx, LNV_ERR_OUT_OF_MEMORY, "lnv_r3d_mesh: out of memory");
        goto fail;
    }

    if (desc->submeshes == NULL) {
        memset(&subs[0], 0, sizeof(subs[0]));
        subs[0].index_offset = 0u;
        subs[0].index_count = (desc->index_format != LNV_R3D_INDEX_NONE) ? desc->index_count : desc->vertex_count;
        subs[0].vertex_offset = 0;
        subs[0].topology = LNV_GPU_TOPOLOGY_TRIANGLE_LIST;
        subs[0].bounds = r3d_bounds_empty_();
    } else {
        memcpy(subs, desc->submeshes, (size_t)sub_count * sizeof(LnvR3dSubmesh));
    }

    /* Validate submeshes and compute bounds. */
    final_idx_fmt = desc->index_format;
    for (s = 0u; s < sub_count; ++s) {
        uint64_t end_idx;
        uint32_t limit = (desc->index_format != LNV_R3D_INDEX_NONE) ? desc->index_count : desc->vertex_count;
        if (!r3d_topology_valid_(subs[s].topology)) {
            r = lnv_context_fail(r3d->ctx, LNV_ERR_INVALID_ARGUMENT, "lnv_r3d_mesh: invalid submesh topology %u",
                                 (unsigned)subs[s].topology);
            goto fail;
        }
        if (subs[s].index_count == 0u) {
            r = lnv_context_fail(r3d->ctx, LNV_ERR_INVALID_ARGUMENT, "lnv_r3d_mesh: submesh index_count must be > 0");
            goto fail;
        }
        end_idx = (uint64_t)subs[s].index_offset + (uint64_t)subs[s].index_count;
        if (end_idx > (uint64_t)limit) {
            r = lnv_context_fail(r3d->ctx, LNV_ERR_INVALID_ARGUMENT,
                                 "lnv_r3d_mesh: submesh %u range [%u..%llu) exceeds %u", s, subs[s].index_offset,
                                 (unsigned long long)end_idx, limit);
            goto fail;
        }
        if (desc->index_format == LNV_R3D_INDEX_NONE && subs[s].vertex_offset != 0) {
            r = lnv_context_fail(r3d->ctx, LNV_ERR_INVALID_ARGUMENT,
                                 "lnv_r3d_mesh: vertex_offset must be 0 when index_format == NONE");
            goto fail;
        }
        if (subs[s].vertex_offset != 0 && !has_base_vertex) {
            need_rebase = true;
        }
    }

    if (desc->index_format != LNV_R3D_INDEX_NONE) {
        /* If rebasing is needed on a !DRAW_BASE_VERTEX device, promote to UINT32 if needed. */
        if (need_rebase && desc->index_format == LNV_R3D_INDEX_UINT16 && desc->vertex_count > 65535u) {
            final_idx_fmt = LNV_R3D_INDEX_UINT32;
            idx_elem = 4u;
        }
        if (lnv_mul_overflow_size((size_t)desc->index_count, idx_elem, &idx_bytes)) {
            r = lnv_context_fail(r3d->ctx, LNV_ERR_LIMIT_EXCEEDED, "lnv_r3d_mesh: index buffer size overflow");
            goto fail;
        }
        /* Pad to multiple of 4 bytes (required by GPU buffer_update / D3D12 copy alignment). */
        if ((idx_bytes & 3u) != 0u) idx_bytes += 4u - (idx_bytes & 3u);
        idx_copy = lnv_alloc(a, idx_bytes, 4u);
        if (idx_copy == NULL) {
            r = lnv_context_fail(r3d->ctx, LNV_ERR_OUT_OF_MEMORY, "lnv_r3d_mesh: out of memory");
            goto fail;
        }
        memset(idx_copy, 0, idx_bytes);
        if (final_idx_fmt == desc->index_format) {
            memcpy(idx_copy, desc->indices, (size_t)desc->index_count * idx_elem);
        } else {
            const uint16_t *src16 = (const uint16_t *)desc->indices;
            uint32_t *dst32 = (uint32_t *)idx_copy;
            for (i = 0u; i < desc->index_count; ++i) dst32[i] = src16[i];
        }
    }

    /* Validate index bounds per submesh, rebase if needed, and compute missing submesh bounds. */
    for (s = 0u; s < sub_count; ++s) {
        bool compute_b = r3d_bounds_needs_compute_(subs[s].bounds);
        LnvR3dBounds sb = compute_b ? r3d_bounds_empty_() : subs[s].bounds;
        uint32_t k;
        if (desc->index_format != LNV_R3D_INDEX_NONE) {
            for (k = 0u; k < subs[s].index_count; ++k) {
                uint32_t raw = (desc->index_format == LNV_R3D_INDEX_UINT16)
                                   ? (uint32_t)((const uint16_t *)desc->indices)[subs[s].index_offset + k]
                                   : ((const uint32_t *)desc->indices)[subs[s].index_offset + k];
                int64_t vi = (int64_t)raw + (int64_t)subs[s].vertex_offset;
                if (vi < 0 || (uint64_t)vi >= (uint64_t)desc->vertex_count) {
                    r = lnv_context_fail(r3d->ctx, LNV_ERR_INVALID_ARGUMENT,
                                         "lnv_r3d_mesh: submesh %u index %u resolves out of bounds (%lld >= %u)",
                                         s, k, (long long)vi, desc->vertex_count);
                    goto fail;
                }
                if (need_rebase) {
                    if (final_idx_fmt == LNV_R3D_INDEX_UINT16) {
                        ((uint16_t *)idx_copy)[subs[s].index_offset + k] = (uint16_t)vi;
                    } else {
                        ((uint32_t *)idx_copy)[subs[s].index_offset + k] = (uint32_t)vi;
                    }
                }
                if (compute_b) r3d_bounds_expand_(&sb, desc->positions[(uint32_t)vi]);
            }
            if (need_rebase) subs[s].vertex_offset = 0;
        } else if (compute_b) {
            for (k = 0u; k < subs[s].index_count; ++k) {
                r3d_bounds_expand_(&sb, desc->positions[subs[s].index_offset + k]);
            }
        }
        subs[s].bounds = sb;
        r3d_bounds_expand_(&total_bounds, sb.min);
        r3d_bounds_expand_(&total_bounds, sb.max);
    }

    /* Upload GPU buffers (reuse in-place when updating a same-size dynamic mesh inside an open frame). */
    {
        bool can_inplace = is_update && (lnv_gpu_current_frame(r3d->device) != 0u) &&
                           out_m->vb.id != 0u && out_m->vertex_count == desc->vertex_count &&
                           ((out_m->flags & (LNV_R3D_MESH_DYNAMIC | LNV_R3D_MESH_RETAIN_CPU_COPY)) != 0u) &&
                           ((final_idx_fmt == LNV_R3D_INDEX_NONE && out_m->ib.id == 0u) ||
                            (final_idx_fmt == out_m->index_format && out_m->ib.id != 0u &&
                             out_m->index_count == desc->index_count));
        if (can_inplace) {
            r = lnv_gpu_buffer_update(r3d->device, out_m->vb, 0u, verts, (uint64_t)verts_bytes);
            if (r != LNV_OK) goto fail;
            if (idx_copy != NULL) {
                r = lnv_gpu_buffer_update(r3d->device, out_m->ib, 0u, idx_copy, (uint64_t)idx_bytes);
                if (r != LNV_OK) goto fail;
            }
            new_vb = out_m->vb;
            new_ib = out_m->ib;
        } else {
            LnvGpuBufferDesc bd;
            memset(&bd, 0, sizeof(bd));
            bd.size = (uint32_t)sizeof(bd);
            bd.byte_size = (uint64_t)verts_bytes;
            bd.usage = LNV_GPU_BUFFER_VERTEX | LNV_GPU_BUFFER_COPY_DST;
            bd.memory = LNV_GPU_MEMORY_GPU;
            bd.debug_name = desc->debug_name != NULL ? desc->debug_name : "r3d-mesh-vb";
            r = lnv_gpu_buffer_create(r3d->device, &bd, verts, &new_vb);
            if (r != LNV_OK) goto fail;

            if (idx_copy != NULL) {
                bd.byte_size = (uint64_t)idx_bytes;
                bd.usage = LNV_GPU_BUFFER_INDEX | LNV_GPU_BUFFER_COPY_DST;
                bd.debug_name = desc->debug_name != NULL ? desc->debug_name : "r3d-mesh-ib";
                r = lnv_gpu_buffer_create(r3d->device, &bd, idx_copy, &new_ib);
                if (r != LNV_OK) {
                    lnv_gpu_buffer_destroy(r3d->device, new_vb);
                    goto fail;
                }
            }
            if (is_update) {
                lnv_gpu_buffer_destroy(r3d->device, out_m->vb);
                lnv_gpu_buffer_destroy(r3d->device, out_m->ib);
            }
        }
    }

    /* Commit to payload (freeing previous CPU arrays on update). */
    if (is_update) {
        if (out_m->submeshes != NULL) {
            lnv_free(a, out_m->submeshes, (size_t)out_m->submesh_count * sizeof(LnvR3dSubmesh),
                     LNV_ALIGNOF(LnvR3dSubmesh));
        }
        if (out_m->cpu_vertices != NULL) {
            lnv_free(a, out_m->cpu_vertices, out_m->cpu_vertices_bytes, LNV_ALIGNOF(LnvR3dVertex_));
        }
        if (out_m->cpu_indices != NULL) {
            lnv_free(a, out_m->cpu_indices, out_m->cpu_indices_bytes, 4u);
        }
    }

    out_m->vb = new_vb;
    out_m->ib = new_ib;
    out_m->index_format = final_idx_fmt;
    out_m->vertex_count = desc->vertex_count;
    out_m->index_count = desc->index_count;
    out_m->submeshes = subs;
    out_m->submesh_count = sub_count;
    out_m->bounds = total_bounds;
    out_m->flags = desc->flags;
    out_m->gpu_generation = lnv_gpu_device_generation(r3d->device);
    out_m->rebased_indices = need_rebase;
    r3d_copy_debug_name_(out_m->debug_name, desc->debug_name, "r3d-mesh");

    if ((desc->flags & LNV_R3D_MESH_RETAIN_CPU_COPY) != 0u) {
        out_m->cpu_vertices = verts;
        out_m->cpu_vertices_bytes = verts_bytes;
        out_m->cpu_indices = idx_copy;
        out_m->cpu_indices_bytes = idx_bytes;
    } else {
        lnv_free(a, verts, verts_bytes, LNV_ALIGNOF(LnvR3dVertex_));
        if (idx_copy != NULL) lnv_free(a, idx_copy, idx_bytes, 4u);
        out_m->cpu_vertices = NULL;
        out_m->cpu_vertices_bytes = 0u;
        out_m->cpu_indices = NULL;
        out_m->cpu_indices_bytes = 0u;
    }
    return LNV_OK;

fail:
    if (subs != NULL) lnv_free(a, subs, (size_t)sub_count * sizeof(LnvR3dSubmesh), LNV_ALIGNOF(LnvR3dSubmesh));
    if (idx_copy != NULL) lnv_free(a, idx_copy, idx_bytes, 4u);
    if (verts != NULL) lnv_free(a, verts, verts_bytes, LNV_ALIGNOF(LnvR3dVertex_));
    return r;
}

LnvResult lnv_r3d_mesh_create(LnvRender3D *r3d, const LnvR3dMeshDesc *desc, LnvR3dMesh *out_mesh)
{
    uint64_t handle = 0u;
    void *payload = NULL;
    LnvR3dMesh_ *m;
    LnvResult r;

    if (out_mesh != NULL) out_mesh->id = 0u;
    if (r3d == NULL || out_mesh == NULL) return LNV_ERR_INVALID_ARGUMENT;
    r = lnv_context_check_thread(r3d->ctx);
    if (r != LNV_OK) return r;

    r = lnv_handle_table_create(&r3d->meshes, &handle, &payload);
    if (r != LNV_OK) return r;
    m = (LnvR3dMesh_ *)payload;

    r = r3d_mesh_build_(r3d, desc, m, false);
    if (r != LNV_OK) {
        (void)lnv_handle_table_release(&r3d->meshes, handle);
        return r;
    }
    out_mesh->id = handle;
    return LNV_OK;
}

LnvResult lnv_r3d_mesh_update(LnvRender3D *r3d, LnvR3dMesh mesh, const LnvR3dMeshDesc *desc)
{
    LnvR3dMesh_ *m;
    LnvResult r;
    if (r3d == NULL) return LNV_ERR_INVALID_ARGUMENT;
    r = lnv_context_check_thread(r3d->ctx);
    if (r != LNV_OK) return r;
    m = (LnvR3dMesh_ *)lnv_handle_table_get(&r3d->meshes, mesh.id);
    if (m == NULL) return lnv_context_fail(r3d->ctx, LNV_ERR_STALE_HANDLE, "lnv_r3d_mesh_update: stale mesh handle");
    return r3d_mesh_build_(r3d, desc, m, true);
}

LnvResult lnv_r3d_mesh_bounds(const LnvRender3D *r3d, LnvR3dMesh mesh, LnvR3dBounds *out_bounds)
{
    const LnvR3dMesh_ *m;
    LnvResult r;
    if (r3d == NULL || out_bounds == NULL) return LNV_ERR_INVALID_ARGUMENT;
    r = lnv_context_check_thread(r3d->ctx);
    if (r != LNV_OK) return r;
    m = (const LnvR3dMesh_ *)lnv_handle_table_get(&r3d->meshes, mesh.id);
    if (m == NULL) return lnv_context_fail(r3d->ctx, LNV_ERR_STALE_HANDLE, "lnv_r3d_mesh_bounds: stale mesh handle");
    *out_bounds = m->bounds;
    return LNV_OK;
}

void lnv_r3d_mesh_destroy(LnvRender3D *r3d, LnvR3dMesh mesh)
{
    LnvR3dMesh_ *m;
    if (r3d == NULL || mesh.id == 0u) return;
    if (lnv_context_check_thread(r3d->ctx) != LNV_OK) return;
    m = (LnvR3dMesh_ *)lnv_handle_table_get(&r3d->meshes, mesh.id);
    if (m == NULL) return;
    lnv_r3d_mesh_free_payload_(r3d, m);
    (void)lnv_handle_table_release(&r3d->meshes, mesh.id);
}

/* ==== Materials =============================================================================== */

static void r3d_fill_uv_xform_(const LnvR3dUvTransform *xf, float dst[8])
{
    float sx = (xf->scale.x == 0.0f && xf->scale.y == 0.0f) ? 1.0f : xf->scale.x;
    float sy = (xf->scale.x == 0.0f && xf->scale.y == 0.0f) ? 1.0f : xf->scale.y;
    float c = cosf(xf->rotation);
    float s = sinf(xf->rotation);
    /* KHR_texture_transform: translate(offset) * rotate(rot) * scale(scale) */
    dst[0] = c * sx;
    dst[1] = -s * sy;
    dst[2] = s * sx;
    dst[3] = c * sy;
    dst[4] = xf->offset.x;
    dst[5] = xf->offset.y;
    dst[6] = 0.0f;
    dst[7] = 0.0f;
}

static LnvResult r3d_material_fill_(LnvRender3D *r3d, const LnvR3dMaterialDesc *desc, LnvR3dMaterial_ *m)
{
    const LnvR3dTextureSlot *slots[5];
    uint32_t s;
    LnvResult r;

    if (desc == NULL || desc->size < (uint32_t)sizeof(LnvR3dMaterialDesc)) {
        return lnv_context_fail(r3d->ctx, LNV_ERR_INVALID_ARGUMENT, "lnv_r3d_material: invalid LnvR3dMaterialDesc");
    }
    if (desc->kind == LNV_R3D_MATERIAL_CUSTOM) {
        return lnv_context_fail(r3d->ctx, LNV_ERR_NOT_IMPLEMENTED,
                                "lnv_r3d_material: LNV_R3D_MATERIAL_CUSTOM is implemented in T6-R3D-02 (Phase 6f)");
    }
    if (desc->kind != LNV_R3D_MATERIAL_PBR && desc->kind != LNV_R3D_MATERIAL_UNLIT) {
        return lnv_context_fail(r3d->ctx, LNV_ERR_INVALID_ARGUMENT, "lnv_r3d_material: invalid kind %u",
                                (unsigned)desc->kind);
    }
    if (desc->alpha_mode > LNV_R3D_ALPHA_BLEND) {
        return lnv_context_fail(r3d->ctx, LNV_ERR_INVALID_ARGUMENT, "lnv_r3d_material: invalid alpha_mode %u",
                                (unsigned)desc->alpha_mode);
    }

    slots[0] = &desc->base_color_tex;
    slots[1] = &desc->metallic_roughness_tex;
    slots[2] = &desc->normal_tex;
    slots[3] = &desc->occlusion_tex;
    slots[4] = &desc->emissive_tex;

    for (s = 0u; s < 5u; ++s) {
        if (slots[s]->uv_set > 1u) {
            return lnv_context_fail(r3d->ctx, LNV_ERR_INVALID_ARGUMENT, "lnv_r3d_material: uv_set must be 0 or 1");
        }
        if (slots[s]->texture.id != 0u) {
            LnvGpuTextureDesc td;
            memset(&td, 0, sizeof(td));
            td.size = (uint32_t)sizeof(td);
            r = lnv_gpu_texture_desc(r3d->device, slots[s]->texture, &td);
            if (r != LNV_OK) return r;
            if ((td.usage & LNV_GPU_TEXTURE_SAMPLED) == 0u || td.dimension != LNV_GPU_TEXTURE_DIMENSION_2D) {
                return lnv_context_fail(r3d->ctx, LNV_ERR_INVALID_ARGUMENT,
                                        "lnv_r3d_material: texture slot %u must be a 2D SAMPLED texture", s);
            }
        }
    }

    memset(m, 0, sizeof(*m));
    m->kind = desc->kind;
    m->alpha_mode = desc->alpha_mode;
    m->double_sided = desc->double_sided;
    m->cast_shadows = desc->cast_shadows;
    m->receive_shadows = desc->receive_shadows;
    r3d_copy_debug_name_(m->debug_name, desc->debug_name, "r3d-material");

    for (s = 0u; s < 5u; ++s) {
        m->textures[s] = slots[s]->texture;
        m->samplers[s] = slots[s]->sampler;
        r3d_fill_uv_xform_(&slots[s]->transform, &m->ubo.uv_xform[s * 8u]);
    }

    m->ubo.base_color[0] = desc->base_color_factor.r;
    m->ubo.base_color[1] = desc->base_color_factor.g;
    m->ubo.base_color[2] = desc->base_color_factor.b;
    m->ubo.base_color[3] = desc->base_color_factor.a;

    m->ubo.mr_params[0] = lnv_clampf(desc->metallic_factor, 0.0f, 1.0f);
    m->ubo.mr_params[1] = lnv_clampf(desc->roughness_factor, 0.045f, 1.0f);
    m->ubo.mr_params[2] = desc->normal_scale;
    m->ubo.mr_params[3] = lnv_clampf(desc->occlusion_strength, 0.0f, 1.0f);

    m->ubo.emissive_alpha[0] = desc->emissive_factor.x;
    m->ubo.emissive_alpha[1] = desc->emissive_factor.y;
    m->ubo.emissive_alpha[2] = desc->emissive_factor.z;
    m->ubo.emissive_alpha[3] = lnv_clampf(desc->alpha_cutoff, 0.0f, 1.0f);

    m->ubo.flags[0] = (float)desc->kind;
    m->ubo.flags[1] = (float)desc->alpha_mode;
    m->ubo.flags[2] = (desc->normal_tex.texture.id != 0u) ? 1.0f : 0.0f;
    m->ubo.flags[3] = desc->double_sided ? 1.0f : 0.0f;

    m->ubo.uv_select0[0] = (float)slots[0]->uv_set;
    m->ubo.uv_select0[1] = (float)slots[1]->uv_set;
    m->ubo.uv_select0[2] = (float)slots[2]->uv_set;
    m->ubo.uv_select0[3] = (float)slots[3]->uv_set;
    m->ubo.uv_select1[0] = (float)slots[4]->uv_set;
    m->ubo.uv_select1[1] = desc->receive_shadows ? 1.0f : 0.0f;
    return LNV_OK;
}

LnvResult lnv_r3d_material_create(LnvRender3D *r3d, const LnvR3dMaterialDesc *desc, LnvR3dMaterial *out_mat)
{
    uint64_t handle = 0u;
    void *payload = NULL;
    LnvR3dMaterial_ *m;
    LnvResult r;

    if (out_mat != NULL) out_mat->id = 0u;
    if (r3d == NULL || out_mat == NULL) return LNV_ERR_INVALID_ARGUMENT;
    r = lnv_context_check_thread(r3d->ctx);
    if (r != LNV_OK) return r;

    r = lnv_handle_table_create(&r3d->materials, &handle, &payload);
    if (r != LNV_OK) return r;
    m = (LnvR3dMaterial_ *)payload;

    r = r3d_material_fill_(r3d, desc, m);
    if (r != LNV_OK) {
        (void)lnv_handle_table_release(&r3d->materials, handle);
        return r;
    }
    out_mat->id = handle;
    return LNV_OK;
}

LnvResult lnv_r3d_material_update(LnvRender3D *r3d, LnvR3dMaterial mat, const LnvR3dMaterialDesc *desc)
{
    LnvR3dMaterial_ *m;
    LnvR3dMaterial_ tmp;
    LnvResult r;
    if (r3d == NULL) return LNV_ERR_INVALID_ARGUMENT;
    r = lnv_context_check_thread(r3d->ctx);
    if (r != LNV_OK) return r;
    m = (LnvR3dMaterial_ *)lnv_handle_table_get(&r3d->materials, mat.id);
    if (m == NULL) return lnv_context_fail(r3d->ctx, LNV_ERR_STALE_HANDLE, "lnv_r3d_material_update: stale material handle");
    r = r3d_material_fill_(r3d, desc, &tmp);
    if (r != LNV_OK) return r;
    *m = tmp;
    return LNV_OK;
}

void lnv_r3d_material_destroy(LnvRender3D *r3d, LnvR3dMaterial mat)
{
    if (r3d == NULL || mat.id == 0u) return;
    if (lnv_context_check_thread(r3d->ctx) != LNV_OK) return;
    (void)lnv_handle_table_release(&r3d->materials, mat.id);
}
