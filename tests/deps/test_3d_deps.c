/* Link and run check for the vendored 3D third-party stack (T6-DEP-01, ADR-0019, ADR-0022):
 * cgltf 1.15 (C17 implementation with LnvAllocator size-prefix memory hooks + budget cap + no stdio)
 * and, via test_3d_deps_cpp.cpp, C++17 cgltf header compilation + Windows D3D12MA 3.3.1 smoke check.
 * SPDX-License-Identifier: MIT */
#include "lunivect/core/alloc.h"

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define CGLTF_IMPLEMENTATION
#if defined(__clang__)
#  pragma clang diagnostic push
#  pragma clang diagnostic ignored "-Weverything"
#elif defined(__GNUC__)
#  pragma GCC diagnostic push
#  pragma GCC diagnostic ignored "-Wconversion"
#  pragma GCC diagnostic ignored "-Wshadow"
#  pragma GCC diagnostic ignored "-Wcast-qual"
#  pragma GCC diagnostic ignored "-Wpedantic"
#  pragma GCC diagnostic ignored "-Wunused-function"
#  pragma GCC diagnostic ignored "-Wunused-parameter"
#elif defined(_MSC_VER)
#  pragma warning(push, 0)
#endif
#include <cgltf.h>
#if defined(__clang__)
#  pragma clang diagnostic pop
#elif defined(__GNUC__)
#  pragma GCC diagnostic pop
#elif defined(_MSC_VER)
#  pragma warning(pop)
#endif

extern int lnv_test_3d_deps_cpp_smoke(void);

/* 16-byte aligned size-prefix header matching ADR-0022 §2.3 (pairs lnv_alloc / lnv_free exactly). */
typedef struct CgltfAllocHdr_ {
    size_t total_size;
    size_t magic;
} CgltfAllocHdr_;

typedef struct CgltfMemCtx_ {
    const LnvAllocator *alloc;
    size_t used_bytes;
    size_t budget_bytes;
    size_t alloc_count;
} CgltfMemCtx_;

static void *cgltf_alloc_hook_(void *user, cgltf_size size)
{
    CgltfMemCtx_ *m = (CgltfMemCtx_ *)user;
    size_t hdr_sz = (sizeof(CgltfAllocHdr_) + 15u) & ~(size_t)15u;
    size_t req = (size_t)size;
    size_t total;
    unsigned char *raw;
    CgltfAllocHdr_ *hdr;
    if (req == 0u) req = 1u;
    if (req > SIZE_MAX - hdr_sz) return NULL;
    total = hdr_sz + req;
    if (m->budget_bytes != 0u && (total > m->budget_bytes || m->used_bytes > m->budget_bytes - total)) {
        return NULL;
    }
    raw = (unsigned char *)lnv_alloc(m->alloc, total, 16u);
    if (raw == NULL) return NULL;
    hdr = (CgltfAllocHdr_ *)raw;
    hdr->total_size = total;
    hdr->magic = 0x43474C54u;
    m->used_bytes += total;
    m->alloc_count++;
    return raw + hdr_sz;
}

static void cgltf_free_hook_(void *user, void *ptr)
{
    CgltfMemCtx_ *m = (CgltfMemCtx_ *)user;
    size_t hdr_sz = (sizeof(CgltfAllocHdr_) + 15u) & ~(size_t)15u;
    unsigned char *raw;
    CgltfAllocHdr_ *hdr;
    size_t total;
    if (ptr == NULL) return;
    raw = ((unsigned char *)ptr) - hdr_sz;
    hdr = (CgltfAllocHdr_ *)raw;
    if (hdr->magic != 0x43474C54u) return;
    total = hdr->total_size;
    hdr->magic = 0u;
    m->used_bytes -= total;
    lnv_free(m->alloc, raw, total, 16u);
}

static cgltf_result cgltf_deny_file_read_(const struct cgltf_memory_options *mem, const struct cgltf_file_options *file,
                                          const char *path, cgltf_size *size, void **data)
{
    (void)mem;
    (void)file;
    (void)path;
    (void)size;
    (void)data;
    return cgltf_result_io_error;
}

static void cgltf_deny_file_release_(const struct cgltf_memory_options *mem, const struct cgltf_file_options *file,
                                     void *data)
{
    (void)mem;
    (void)file;
    (void)data;
}

static int test_cgltf_smoke_(void)
{
    static const char sample_gltf[] =
        "{\"asset\":{\"version\":\"2.0\"},"
        "\"scene\":0,"
        "\"scenes\":[{\"name\":\"Main\",\"nodes\":[0]}],"
        "\"nodes\":[{\"name\":\"Root\",\"translation\":[1.0,2.0,3.0]}]}";
    LnvTrackingAllocator ta;
    LnvAllocStats st;
    CgltfMemCtx_ mem;
    cgltf_options opts;
    cgltf_data *data = NULL;
    cgltf_result r;

    if (lnv_tracking_allocator_init(&ta, NULL) != LNV_OK) return 1;

    /* 1. Valid minimal glTF 2.0 parse + validate with exact tracking-allocator accounting. */
    memset(&mem, 0, sizeof(mem));
    mem.alloc = &ta.iface;
    mem.budget_bytes = 1024u * 1024u;
    memset(&opts, 0, sizeof(opts));
    opts.type = cgltf_file_type_gltf;
    opts.memory.alloc_func = cgltf_alloc_hook_;
    opts.memory.free_func = cgltf_free_hook_;
    opts.memory.user_data = &mem;
    opts.file.read = cgltf_deny_file_read_;
    opts.file.release = cgltf_deny_file_release_;

    r = cgltf_parse(&opts, sample_gltf, sizeof(sample_gltf) - 1u, &data);
    if (r != cgltf_result_success || data == NULL) {
        printf("deps.3d: cgltf_parse failed (%d)\n", (int)r);
        lnv_tracking_allocator_destroy(&ta);
        return 1;
    }
    if (cgltf_validate(data) != cgltf_result_success) {
        printf("deps.3d: cgltf_validate failed\n");
        cgltf_free(data);
        lnv_tracking_allocator_destroy(&ta);
        return 1;
    }
    if (data->nodes_count != 1u || data->nodes[0].name == NULL || strcmp(data->nodes[0].name, "Root") != 0 ||
        !data->nodes[0].has_translation || data->nodes[0].translation[1] != 2.0f) {
        printf("deps.3d: cgltf parsed unexpected node contents\n");
        cgltf_free(data);
        lnv_tracking_allocator_destroy(&ta);
        return 1;
    }
    cgltf_free(data);
    data = NULL;

    lnv_tracking_allocator_stats(&ta, &st);
    if (mem.used_bytes != 0u || st.live_bytes != 0u || mem.alloc_count == 0u) {
        printf("deps.3d: cgltf leak or zero allocs (used=%zu, live=%llu, count=%zu)\n", mem.used_bytes,
               (unsigned long long)st.live_bytes, mem.alloc_count);
        lnv_tracking_allocator_destroy(&ta);
        return 1;
    }

    /* 2. Tight budget cap must trigger out_of_memory cleanly with zero leaks. */
    memset(&mem, 0, sizeof(mem));
    mem.alloc = &ta.iface;
    mem.budget_bytes = 64u;
    r = cgltf_parse(&opts, sample_gltf, sizeof(sample_gltf) - 1u, &data);
    if (r != cgltf_result_out_of_memory || data != NULL) {
        printf("deps.3d: cgltf budget cap expected OOM, got %d\n", (int)r);
        if (data != NULL) cgltf_free(data);
        lnv_tracking_allocator_destroy(&ta);
        return 1;
    }
    lnv_tracking_allocator_stats(&ta, &st);
    if (mem.used_bytes != 0u || st.live_bytes != 0u) {
        printf("deps.3d: cgltf OOM leaked bytes (used=%zu, live=%llu)\n", mem.used_bytes,
               (unsigned long long)st.live_bytes);
        lnv_tracking_allocator_destroy(&ta);
        return 1;
    }
    lnv_tracking_allocator_destroy(&ta);
    printf("deps.3d: cgltf 1.15 ok\n");
    return 0;
}

int main(void)
{
    if (test_cgltf_smoke_() != 0) return 1;
    if (lnv_test_3d_deps_cpp_smoke() != 0) return 1;
    return 0;
}
