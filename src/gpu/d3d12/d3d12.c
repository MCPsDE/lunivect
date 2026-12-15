/*
 * Lunivect GPU - Direct3D 12 backend (T6-GPU-02, ADR-0019).
 * SPDX-License-Identifier: MIT
 *
 * Implements lunivect/backend/gpu.h. Everything reaching this file has been validated by the
 * common layer; this file translates to Direct3D 12 using dynamically loaded d3d12.dll (zero
 * Agility SDK or static d3d12.lib dependency) and D3D12MA (via d3d12_alloc.cpp) backed by
 * LnvAllocator. Valid as both C17 and C++17 (COM calls go through LNV_D12_COM*).
 *
 * Part 2 scope: device/adapter selection (SM 6.0 probe), command queue & per-frame allocators,
 * monotonic fence synchronization, D3D12MA buffers/textures (UPLOAD/READBACK/DEFAULT + staging
 * initial data), 3D subresource resource barriers, Placed RT/DS DiscardResource init, CPU-only
 * RTV/DSV descriptor pools, swapchains (Flip-Discard + waitable + tearing), GPU timestamp queries,
 * copy commands, clear render passes, and DXIL shader containers.
 * Descriptor heaps, root signature derivation/cache, and graphics pipelines land in Part 3;
 * depth/MSAA/cube/compute/indirect, device-loss recovery, and embedding/NV12 land in Part 4.
 */
#include "../common/gpu_internal.h"
#include "d3d12_alloc.h"
#include "lunivect/core/overflow.h"
#include "lunivect/core/time.h"

#ifndef WIN32_LEAN_AND_MEAN
#  define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#  define NOMINMAX
#endif
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>

#include <stdio.h>
#include <string.h>

#if defined(_MSC_VER)
#  pragma comment(lib, "dxgi.lib")
#  pragma comment(lib, "dxguid.lib")
#endif

/* ==== COM helpers usable from both C17 and C++17 ============================================ */
#if defined(__cplusplus)
#  define LNV_D12_COM(o, m, ...) ((o)->m(__VA_ARGS__))
#  define LNV_D12_COM0(o, m) ((o)->m())
#  define LNV_D12_REF(name) (name)
#else
#  define LNV_D12_COM(o, m, ...) ((o)->lpVtbl->m((o), __VA_ARGS__))
#  define LNV_D12_COM0(o, m) ((o)->lpVtbl->m(o))
#  define LNV_D12_REF(name) (&(name))
#endif
#define LNV_D12_RELEASE(o)                     \
    do {                                       \
        if ((o) != NULL) {                     \
            (void)LNV_D12_COM0((o), Release);  \
            (o) = NULL;                        \
        }                                      \
    } while (0)

#define LNV_D12_NATIVE(p) ((LnvGpuNative)(uintptr_t)(p))
#define LNV_D12_PTR(T, n) ((T *)(uintptr_t)(n))
#define LNV_D12_DESC_NONE UINT32_MAX
#define LNV_D12_BARRIER_BATCH 64u
#define LNV_D12_SWAPCHAIN_BUFFERS 3u

/* Struct-returning COM methods use a hidden out-parameter in the Windows SDK C vtable. */
static D3D12_CPU_DESCRIPTOR_HANDLE lnv_d12_heap_cpu_start_(ID3D12DescriptorHeap *h)
{
    D3D12_CPU_DESCRIPTOR_HANDLE out;
#if defined(__cplusplus)
    out = h->GetCPUDescriptorHandleForHeapStart();
#else
    (void)h->lpVtbl->GetCPUDescriptorHandleForHeapStart(h, &out);
#endif
    return out;
}

typedef HRESULT(WINAPI *LnvD12PfnCreateDevice_)(IUnknown *, D3D_FEATURE_LEVEL, REFIID, void **);
typedef HRESULT(WINAPI *LnvD12PfnSerializeRootSig_)(const D3D12_ROOT_SIGNATURE_DESC *, D3D_ROOT_SIGNATURE_VERSION,
                                                    ID3DBlob **, ID3DBlob **);
typedef HRESULT(WINAPI *LnvD12PfnGetDebugInterface_)(REFIID, void **);

/* ==== CPU-only descriptor pool (RTV / DSV) ================================================== */

typedef struct LnvD12CpuDescBlock_ {
    ID3D12DescriptorHeap *heap;
    D3D12_CPU_DESCRIPTOR_HANDLE base;
    uint32_t capacity;
    uint32_t used;
    uint32_t *free_list;
    uint32_t free_count;
} LnvD12CpuDescBlock_;

typedef struct LnvD12CpuDescPool_ {
    D3D12_DESCRIPTOR_HEAP_TYPE type;
    UINT stride;
    uint32_t block_size;
    LnvD12CpuDescBlock_ *blocks;
    uint32_t block_count;
    uint32_t block_cap;
} LnvD12CpuDescPool_;

/* ==== Resource records ====================================================================== */

typedef uint32_t LnvD12BufferKind_;
#define LNV_D12_BUFFER_GPU 0u
#define LNV_D12_BUFFER_UPLOAD 1u
#define LNV_D12_BUFFER_READBACK 2u

typedef struct LnvD12Buffer_ {
    LnvD12BufferKind_ kind;
    ID3D12Resource *resource;
    LnvD12Allocation_ *allocation;
    uint64_t size;
    uint64_t alloc_size;
    D3D12_RESOURCE_STATES state;
    bool state_immutable; /* UPLOAD (GENERIC_READ) and READBACK (COPY_DEST) must never transition */
    void *mapped;         /* UPLOAD: persistently mapped pointer */
    bool init_pending;
    ID3D12Resource *init_res;
    LnvD12Allocation_ *init_alloc;
} LnvD12Buffer_;

typedef struct LnvD12Texture_ {
    ID3D12Resource *resource;
    LnvD12Allocation_ *allocation;
    LnvGpuFormat format;
    DXGI_FORMAT view_format;
    LnvGpuTextureDimension dimension;
    LnvGpuTextureUsage usage;
    uint32_t width, height, mips, layers, sample_count, plane_count;
    D3D12_RESOURCE_STATES inline_state;
    D3D12_RESOURCE_STATES *states; /* &inline_state when subresource_count == 1 */
    uint32_t subresource_count;
    uint32_t rtv_slot;
    D3D12_CPU_DESCRIPTOR_HANDLE rtv;
    uint32_t dsv_slot;
    D3D12_CPU_DESCRIPTOR_HANDLE dsv;
    bool is_swapchain;
    bool needs_rt_ds_init; /* Placed RT/DS requires Clear/Copy/DiscardResource before first load */
    bool init_pending;
    ID3D12Resource *init_res;
    LnvD12Allocation_ *init_alloc;
    uint32_t init_row_pitch;
    uint64_t init_layer_stride;
} LnvD12Texture_;

typedef struct LnvD12Shader_ {
    LnvGpuShaderStage stage;
    void *bytecode;
    size_t bytecode_size;
    uint32_t binding_count;
    LnvGpuBindingDecl bindings[LNV_GPU_MAX_BIND_GROUPS * LNV_GPU_MAX_BINDINGS_PER_GROUP];
    uint32_t workgroup_size[3];
    LnvGpuShaderFlags flags;
} LnvD12Shader_;

typedef struct LnvD12Swapchain_ {
    IDXGISwapChain3 *swapchain;
    HANDLE waitable;
    LnvD12Texture_ backs[LNV_D12_SWAPCHAIN_BUFFERS];
    uint32_t buffer_count;
    uint32_t current_idx;
    DXGI_FORMAT storage_format;
    DXGI_FORMAT view_format;
    LnvGpuFormat format;
    LnvGpuPresentMode mode;
    UINT flags;
    uint32_t width, height;
    bool slot_ready;
} LnvD12Swapchain_;

typedef struct LnvD12InitItem_ {
    bool is_texture;
    void *object;
} LnvD12InitItem_;

typedef struct LnvD12DeferredStaging_ {
    uint64_t frame;
    ID3D12Resource *resource;
    LnvD12Allocation_ *allocation;
} LnvD12DeferredStaging_;

typedef struct LnvD12DeferredDesc_ {
    uint64_t frame;
    bool is_dsv;
    uint32_t slot;
} LnvD12DeferredDesc_;

typedef struct LnvD12FrameSlot_ {
    ID3D12CommandAllocator *cmd_alloc;
    uint64_t frame;
} LnvD12FrameSlot_;

typedef struct LnvD12_ {
    LnvContext *ctx;
    const LnvAllocator *allocator;
    HMODULE d3d12_dll;
    LnvD12PfnCreateDevice_ pfn_create_device;
    LnvD12PfnSerializeRootSig_ pfn_serialize_rs;
    LnvD12PfnGetDebugInterface_ pfn_get_debug;

    IDXGIFactory4 *factory;
    IDXGIAdapter1 *adapter;
    ID3D12Device *device;
    ID3D12CommandQueue *queue;
    LnvD12Allocator_ *ma;
    ID3D12GraphicsCommandList *cmd_list;
    LnvD12FrameSlot_ frame_slots[LNV_GPU_MAX_FRAMES_IN_FLIGHT];
    uint32_t frames_in_flight;

    ID3D12Fence *frame_fence;
    HANDLE frame_fence_event;
    uint64_t completed;
    uint64_t signaled_frame;
    uint64_t current_frame;

    LnvD12CpuDescPool_ rtv_pool;
    LnvD12CpuDescPool_ dsv_pool;

    LnvGpuCaps caps;
    uint32_t create_flags;
    bool tearing;

    /* GPU timing (RFC-0005) */
    uint64_t timestamp_freq;
    ID3D12QueryHeap *timing_heap;
    ID3D12Resource *timing_rb;
    LnvD12Allocation_ *timing_rb_alloc;
    uint32_t timing_count;
    bool timing_need_begin_ts;
    uint64_t timing_active_frame;

    /* Pending initial-data staging uploads & completed-frame retirements */
    LnvD12InitItem_ *inits;
    size_t init_count, init_cap;
    LnvD12DeferredStaging_ *staging;
    size_t staging_count, staging_cap;
    LnvD12DeferredDesc_ *deferred_descs;
    size_t deferred_desc_count, deferred_desc_cap;

    /* Active barrier batch during command recording */
    D3D12_RESOURCE_BARRIER barriers[LNV_D12_BARRIER_BATCH];
    uint32_t barrier_count;
} LnvD12_;

static LnvD12_ *lnv_d12_(void *self) { return (LnvD12_ *)self; }

static LnvResult lnv_d12_fail_(const LnvD12_ *d, LnvResult r, const char *what, HRESULT hr)
{
    return lnv_context_fail(d->ctx, r, "D3D12 %s failed (HRESULT 0x%08lX)", what, (unsigned long)hr);
}

static LnvResult lnv_d12_result_(const LnvD12_ *d, HRESULT hr, const char *what)
{
    if (SUCCEEDED(hr)) return LNV_OK;
    if (hr == E_OUTOFMEMORY) return lnv_d12_fail_(d, LNV_ERR_OUT_OF_MEMORY, what, hr);
    if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET || hr == DXGI_ERROR_DEVICE_HUNG) {
        return lnv_d12_fail_(d, LNV_ERR_DEVICE_LOST, what, hr);
    }
    if (hr == E_INVALIDARG) return lnv_d12_fail_(d, LNV_ERR_INVALID_ARGUMENT, what, hr);
    return lnv_d12_fail_(d, LNV_ERR_IO, what, hr);
}

static bool lnv_d12_removed_(const LnvD12_ *d)
{
    if (d->device == NULL) return true;
    return FAILED(LNV_D12_COM0(d->device, GetDeviceRemovedReason));
}

static void lnv_d12_set_obj_name_(ID3D12Object *obj, const char *name)
{
    WCHAR wide[LNV_GPU_DEBUG_NAME_MAX];
    int n;
    if (obj == NULL || name == NULL || name[0] == '\0') return;
    n = MultiByteToWideChar(CP_UTF8, 0, name, -1, wide, (int)(sizeof(wide) / sizeof(wide[0])));
    if (n > 0) {
        wide[(sizeof(wide) / sizeof(wide[0])) - 1u] = L'\0';
        (void)LNV_D12_COM(obj, SetName, wide);
    }
}

/* ==== Formats =============================================================================== */

static DXGI_FORMAT lnv_d12_format_(LnvGpuFormat f)
{
    switch (f) {
    case LNV_GPU_FORMAT_R8_UNORM: return DXGI_FORMAT_R8_UNORM;
    case LNV_GPU_FORMAT_RG8_UNORM: return DXGI_FORMAT_R8G8_UNORM;
    case LNV_GPU_FORMAT_RGBA8_UNORM: return DXGI_FORMAT_R8G8B8A8_UNORM;
    case LNV_GPU_FORMAT_RGBA8_UNORM_SRGB: return DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    case LNV_GPU_FORMAT_BGRA8_UNORM: return DXGI_FORMAT_B8G8R8A8_UNORM;
    case LNV_GPU_FORMAT_BGRA8_UNORM_SRGB: return DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
    case LNV_GPU_FORMAT_R16_FLOAT: return DXGI_FORMAT_R16_FLOAT;
    case LNV_GPU_FORMAT_RG16_FLOAT: return DXGI_FORMAT_R16G16_FLOAT;
    case LNV_GPU_FORMAT_RGBA16_FLOAT: return DXGI_FORMAT_R16G16B16A16_FLOAT;
    case LNV_GPU_FORMAT_R32_FLOAT: return DXGI_FORMAT_R32_FLOAT;
    case LNV_GPU_FORMAT_RG32_FLOAT: return DXGI_FORMAT_R32G32_FLOAT;
    case LNV_GPU_FORMAT_RGBA32_FLOAT: return DXGI_FORMAT_R32G32B32A32_FLOAT;
    case LNV_GPU_FORMAT_R32_UINT: return DXGI_FORMAT_R32_UINT;
    case LNV_GPU_FORMAT_R16_UNORM: return DXGI_FORMAT_R16_UNORM;
    case LNV_GPU_FORMAT_RG16_UNORM: return DXGI_FORMAT_R16G16_UNORM;
    case LNV_GPU_FORMAT_D16_UNORM: return DXGI_FORMAT_D16_UNORM;
    case LNV_GPU_FORMAT_D24_UNORM_S8_UINT: return DXGI_FORMAT_D24_UNORM_S8_UINT;
    case LNV_GPU_FORMAT_D32_FLOAT: return DXGI_FORMAT_D32_FLOAT;
    case LNV_GPU_FORMAT_D32_FLOAT_S8_UINT: return DXGI_FORMAT_D32_FLOAT_S8X24_UINT;
    default: return DXGI_FORMAT_UNKNOWN;
    }
}

static DXGI_FORMAT lnv_d12_depth_typeless_(LnvGpuFormat f)
{
    switch (f) {
    case LNV_GPU_FORMAT_D16_UNORM: return DXGI_FORMAT_R16_TYPELESS;
    case LNV_GPU_FORMAT_D24_UNORM_S8_UINT: return DXGI_FORMAT_R24G8_TYPELESS;
    case LNV_GPU_FORMAT_D32_FLOAT: return DXGI_FORMAT_R32_TYPELESS;
    case LNV_GPU_FORMAT_D32_FLOAT_S8_UINT: return DXGI_FORMAT_R32G8X24_TYPELESS;
    default: return DXGI_FORMAT_UNKNOWN;
    }
}

static DXGI_FORMAT lnv_d12_depth_srv_(LnvGpuFormat f)
{
    switch (f) {
    case LNV_GPU_FORMAT_D16_UNORM: return DXGI_FORMAT_R16_UNORM;
    case LNV_GPU_FORMAT_D24_UNORM_S8_UINT: return DXGI_FORMAT_R24_UNORM_X8_TYPELESS;
    case LNV_GPU_FORMAT_D32_FLOAT: return DXGI_FORMAT_R32_FLOAT;
    case LNV_GPU_FORMAT_D32_FLOAT_S8_UINT: return DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS;
    default: return DXGI_FORMAT_UNKNOWN;
    }
}

static DXGI_FORMAT lnv_d12_copy_format_(LnvGpuFormat f)
{
    return lnv_gpu_format_is_depth_(f) ? lnv_d12_depth_srv_(f) : lnv_d12_format_(f);
}

static uint32_t lnv_d12_plane_count_(ID3D12Device *dev, DXGI_FORMAT fmt)
{
    D3D12_FEATURE_DATA_FORMAT_INFO fi;
    memset(&fi, 0, sizeof(fi));
    fi.Format = fmt;
    if (SUCCEEDED(LNV_D12_COM(dev, CheckFeatureSupport, D3D12_FEATURE_FORMAT_INFO, &fi, (UINT)sizeof(fi))) &&
        fi.PlaneCount > 0u) {
        return (uint32_t)fi.PlaneCount;
    }
    return 1u;
}

/* ==== CPU descriptor pool (RTV / DSV) ======================================================= */

static void lnv_d12_desc_pool_init_(LnvD12CpuDescPool_ *p, ID3D12Device *dev, D3D12_DESCRIPTOR_HEAP_TYPE type,
                                    uint32_t block_size)
{
    memset(p, 0, sizeof(*p));
    p->type = type;
    p->stride = LNV_D12_COM(dev, GetDescriptorHandleIncrementSize, type);
    p->block_size = block_size;
}

static void lnv_d12_desc_pool_destroy_(LnvD12_ *d, LnvD12CpuDescPool_ *p)
{
    uint32_t i;
    for (i = 0u; i < p->block_count; ++i) {
        LnvD12CpuDescBlock_ *b = &p->blocks[i];
        LNV_D12_RELEASE(b->heap);
        if (b->free_list != NULL) {
            size_t bytes = 0;
            (void)lnv_mul_overflow_size((size_t)b->capacity, sizeof(uint32_t), &bytes);
            lnv_free(d->allocator, b->free_list, bytes, LNV_ALIGNOF(uint32_t));
            b->free_list = NULL;
        }
    }
    if (p->blocks != NULL) {
        size_t bytes = 0;
        (void)lnv_mul_overflow_size((size_t)p->block_cap, sizeof(LnvD12CpuDescBlock_), &bytes);
        lnv_free(d->allocator, p->blocks, bytes, LNV_ALIGNOF(LnvD12CpuDescBlock_));
        p->blocks = NULL;
    }
    p->block_count = 0u;
    p->block_cap = 0u;
}

static LnvResult lnv_d12_desc_pool_grow_(LnvD12_ *d, LnvD12CpuDescPool_ *p)
{
    D3D12_DESCRIPTOR_HEAP_DESC hd;
    ID3D12DescriptorHeap *heap = NULL;
    uint32_t *fl = NULL;
    size_t fl_bytes = 0;
    HRESULT hr;
    if (p->block_count == p->block_cap) {
        uint32_t next_cap = p->block_cap != 0u ? p->block_cap * 2u : 4u;
        size_t old_bytes = 0, new_bytes = 0;
        LnvD12CpuDescBlock_ *nb;
        if (next_cap < p->block_cap || lnv_mul_overflow_size((size_t)p->block_cap, sizeof(LnvD12CpuDescBlock_), &old_bytes) ||
            lnv_mul_overflow_size((size_t)next_cap, sizeof(LnvD12CpuDescBlock_), &new_bytes)) {
            return lnv_context_fail(d->ctx, LNV_ERR_OUT_OF_MEMORY, "D3D12: descriptor pool overflow");
        }
        nb = (LnvD12CpuDescBlock_ *)lnv_realloc(d->allocator, p->blocks, old_bytes, new_bytes,
                                                LNV_ALIGNOF(LnvD12CpuDescBlock_));
        if (nb == NULL) return lnv_context_fail(d->ctx, LNV_ERR_OUT_OF_MEMORY, "D3D12: out of memory");
        p->blocks = nb;
        p->block_cap = next_cap;
    }
    if (lnv_mul_overflow_size((size_t)p->block_size, sizeof(uint32_t), &fl_bytes)) {
        return lnv_context_fail(d->ctx, LNV_ERR_OUT_OF_MEMORY, "D3D12: descriptor pool overflow");
    }
    fl = (uint32_t *)lnv_alloc(d->allocator, fl_bytes, LNV_ALIGNOF(uint32_t));
    if (fl == NULL) return lnv_context_fail(d->ctx, LNV_ERR_OUT_OF_MEMORY, "D3D12: out of memory");
    memset(&hd, 0, sizeof(hd));
    hd.Type = p->type;
    hd.NumDescriptors = p->block_size;
    hd.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
    hr = LNV_D12_COM(d->device, CreateDescriptorHeap, &hd, LNV_D12_REF(IID_ID3D12DescriptorHeap), (void **)&heap);
    if (FAILED(hr) || heap == NULL) {
        lnv_free(d->allocator, fl, fl_bytes, LNV_ALIGNOF(uint32_t));
        return lnv_d12_result_(d, FAILED(hr) ? hr : E_FAIL, "CreateDescriptorHeap");
    }
    {
        LnvD12CpuDescBlock_ *b = &p->blocks[p->block_count++];
        memset(b, 0, sizeof(*b));
        b->heap = heap;
        b->base = lnv_d12_heap_cpu_start_(heap);
        b->capacity = p->block_size;
        b->free_list = fl;
    }
    return LNV_OK;
}

static LnvResult lnv_d12_desc_pool_alloc_(LnvD12_ *d, LnvD12CpuDescPool_ *p, uint32_t *out_slot,
                                          D3D12_CPU_DESCRIPTOR_HANDLE *out_handle)
{
    uint32_t bi;
    LnvResult r;
    for (bi = 0u; bi < p->block_count; ++bi) {
        LnvD12CpuDescBlock_ *b = &p->blocks[bi];
        if (b->free_count > 0u) {
            uint32_t local = b->free_list[--b->free_count];
            *out_slot = bi * p->block_size + local;
            out_handle->ptr = b->base.ptr + (SIZE_T)local * (SIZE_T)p->stride;
            return LNV_OK;
        }
        if (b->used < b->capacity) {
            uint32_t local = b->used++;
            *out_slot = bi * p->block_size + local;
            out_handle->ptr = b->base.ptr + (SIZE_T)local * (SIZE_T)p->stride;
            return LNV_OK;
        }
    }
    r = lnv_d12_desc_pool_grow_(d, p);
    if (r != LNV_OK) return r;
    {
        uint32_t bi_new = p->block_count - 1u;
        LnvD12CpuDescBlock_ *b = &p->blocks[bi_new];
        uint32_t local = b->used++;
        *out_slot = bi_new * p->block_size + local;
        out_handle->ptr = b->base.ptr + (SIZE_T)local * (SIZE_T)p->stride;
    }
    return LNV_OK;
}

static void lnv_d12_desc_pool_free_(LnvD12CpuDescPool_ *p, uint32_t slot)
{
    uint32_t bi, local;
    LnvD12CpuDescBlock_ *b;
    if (slot == LNV_D12_DESC_NONE || p->block_size == 0u) return;
    bi = slot / p->block_size;
    local = slot % p->block_size;
    if (bi >= p->block_count) return;
    b = &p->blocks[bi];
    if (b->free_count < b->capacity) {
        b->free_list[b->free_count++] = local;
    }
}

/* ==== Internal staging & transient descriptor retirement ==================================== */

static LnvResult lnv_d12_defer_staging_(LnvD12_ *d, uint64_t frame, ID3D12Resource *res, LnvD12Allocation_ *alloc)
{
    if (res == NULL && alloc == NULL) return LNV_OK;
    if (d->staging_count == d->staging_cap) {
        size_t next_cap = d->staging_cap != 0u ? d->staging_cap * 2u : 16u;
        size_t old_bytes = 0, new_bytes = 0;
        LnvD12DeferredStaging_ *ns;
        if (next_cap < d->staging_cap ||
            lnv_mul_overflow_size(d->staging_cap, sizeof(LnvD12DeferredStaging_), &old_bytes) ||
            lnv_mul_overflow_size(next_cap, sizeof(LnvD12DeferredStaging_), &new_bytes)) {
            lnv_d12_ma_free_resource_(alloc, res);
            return LNV_ERR_OUT_OF_MEMORY;
        }
        ns = (LnvD12DeferredStaging_ *)lnv_realloc(d->allocator, d->staging, old_bytes, new_bytes,
                                                   LNV_ALIGNOF(LnvD12DeferredStaging_));
        if (ns == NULL) {
            lnv_d12_ma_free_resource_(alloc, res);
            return LNV_ERR_OUT_OF_MEMORY;
        }
        d->staging = ns;
        d->staging_cap = next_cap;
    }
    d->staging[d->staging_count].frame = frame;
    d->staging[d->staging_count].resource = res;
    d->staging[d->staging_count].allocation = alloc;
    d->staging_count++;
    return LNV_OK;
}

static LnvResult lnv_d12_defer_desc_(LnvD12_ *d, uint64_t frame, bool is_dsv, uint32_t slot)
{
    if (slot == LNV_D12_DESC_NONE) return LNV_OK;
    if (d->deferred_desc_count == d->deferred_desc_cap) {
        size_t next_cap = d->deferred_desc_cap != 0u ? d->deferred_desc_cap * 2u : 16u;
        size_t old_bytes = 0, new_bytes = 0;
        LnvD12DeferredDesc_ *nd;
        if (next_cap < d->deferred_desc_cap ||
            lnv_mul_overflow_size(d->deferred_desc_cap, sizeof(LnvD12DeferredDesc_), &old_bytes) ||
            lnv_mul_overflow_size(next_cap, sizeof(LnvD12DeferredDesc_), &new_bytes)) {
            return LNV_ERR_OUT_OF_MEMORY;
        }
        nd = (LnvD12DeferredDesc_ *)lnv_realloc(d->allocator, d->deferred_descs, old_bytes, new_bytes,
                                                LNV_ALIGNOF(LnvD12DeferredDesc_));
        if (nd == NULL) return LNV_ERR_OUT_OF_MEMORY;
        d->deferred_descs = nd;
        d->deferred_desc_cap = next_cap;
    }
    d->deferred_descs[d->deferred_desc_count].frame = frame;
    d->deferred_descs[d->deferred_desc_count].is_dsv = is_dsv;
    d->deferred_descs[d->deferred_desc_count].slot = slot;
    d->deferred_desc_count++;
    return LNV_OK;
}

static void lnv_d12_reclaim_internal_(LnvD12_ *d, uint64_t completed)
{
    size_t i, keep = 0u;
    for (i = 0u; i < d->staging_count; ++i) {
        if (d->staging[i].frame <= completed) {
            lnv_d12_ma_free_resource_(d->staging[i].allocation, d->staging[i].resource);
        } else {
            if (keep != i) d->staging[keep] = d->staging[i];
            keep++;
        }
    }
    d->staging_count = keep;

    keep = 0u;
    for (i = 0u; i < d->deferred_desc_count; ++i) {
        if (d->deferred_descs[i].frame <= completed) {
            if (d->deferred_descs[i].is_dsv) lnv_d12_desc_pool_free_(&d->dsv_pool, d->deferred_descs[i].slot);
            else lnv_d12_desc_pool_free_(&d->rtv_pool, d->deferred_descs[i].slot);
        } else {
            if (keep != i) d->deferred_descs[keep] = d->deferred_descs[i];
            keep++;
        }
    }
    d->deferred_desc_count = keep;
}

static LnvResult lnv_d12_push_init_(LnvD12_ *d, bool is_texture, void *object)
{
    if (d->init_count == d->init_cap) {
        size_t next_cap = d->init_cap != 0u ? d->init_cap * 2u : 16u;
        size_t old_bytes = 0, new_bytes = 0;
        LnvD12InitItem_ *ni;
        if (next_cap < d->init_cap || lnv_mul_overflow_size(d->init_cap, sizeof(LnvD12InitItem_), &old_bytes) ||
            lnv_mul_overflow_size(next_cap, sizeof(LnvD12InitItem_), &new_bytes)) {
            return LNV_ERR_OUT_OF_MEMORY;
        }
        ni = (LnvD12InitItem_ *)lnv_realloc(d->allocator, d->inits, old_bytes, new_bytes, LNV_ALIGNOF(LnvD12InitItem_));
        if (ni == NULL) return LNV_ERR_OUT_OF_MEMORY;
        d->inits = ni;
        d->init_cap = next_cap;
    }
    d->inits[d->init_count].is_texture = is_texture;
    d->inits[d->init_count].object = object;
    d->init_count++;
    return LNV_OK;
}

static void lnv_d12_cancel_init_(LnvD12_ *d, void *object)
{
    size_t i;
    for (i = 0u; i < d->init_count; ++i) {
        if (d->inits[i].object == object) {
            d->inits[i] = d->inits[--d->init_count];
            return;
        }
    }
}

/* ==== Frame synchronization & command list recording ======================================== */

static uint64_t lnv_d12_completed_frame(void *self)
{
    LnvD12_ *d = lnv_d12_(self);
    UINT64 v;
    if (d->frame_fence == NULL) return d->completed;
    v = LNV_D12_COM0(d->frame_fence, GetCompletedValue);
    if (v == UINT64_MAX) return d->completed; /* device removed */
    if (v > d->completed) {
        d->completed = (uint64_t)v;
        lnv_d12_reclaim_internal_(d, d->completed);
    }
    return d->completed;
}

static LnvResult lnv_d12_wait_frame(void *self, uint64_t frame)
{
    LnvD12_ *d = lnv_d12_(self);
    uint64_t target;
    if (d->frame_fence == NULL || d->frame_fence_event == NULL) return LNV_OK;
    target = frame <= d->signaled_frame ? frame : d->signaled_frame;
    for (;;) {
        HRESULT hr;
        DWORD wr;
        if (lnv_d12_removed_(d)) {
            return lnv_context_fail(d->ctx, LNV_ERR_DEVICE_LOST, "D3D12: the device was removed while waiting");
        }
        if (lnv_d12_completed_frame(d) >= target) return LNV_OK;
        if (lnv_d12_removed_(d)) {
            return lnv_context_fail(d->ctx, LNV_ERR_DEVICE_LOST, "D3D12: the device was removed while waiting");
        }
        (void)ResetEvent(d->frame_fence_event);
        hr = LNV_D12_COM(d->frame_fence, SetEventOnCompletion, target, d->frame_fence_event);
        if (FAILED(hr)) return lnv_d12_result_(d, hr, "ID3D12Fence::SetEventOnCompletion");
        wr = WaitForSingleObject(d->frame_fence_event, 1000u);
        if (wr == WAIT_OBJECT_0 || wr == WAIT_TIMEOUT) {
            if (lnv_d12_removed_(d)) {
                return lnv_context_fail(d->ctx, LNV_ERR_DEVICE_LOST, "D3D12: the device was removed while waiting");
            }
            if (lnv_d12_completed_frame(d) >= target) return LNV_OK;
        } else {
            return lnv_context_fail(d->ctx, LNV_ERR_IO, "D3D12: WaitForSingleObject on frame fence failed");
        }
    }
}

static LnvResult lnv_d12_wait_idle_(LnvD12_ *d)
{
    if (d->queue == NULL || d->frame_fence == NULL || d->frame_fence_event == NULL) return LNV_OK;
    if (lnv_d12_removed_(d)) return LNV_ERR_DEVICE_LOST;
    if (d->signaled_frame > d->completed) {
        return lnv_d12_wait_frame(d, d->signaled_frame);
    }
    return LNV_OK;
}

static LnvResult lnv_d12_open_list_(LnvD12_ *d, uint64_t frame)
{
    LnvD12FrameSlot_ *slot = &d->frame_slots[frame % d->frames_in_flight];
    HRESULT hr;
    if (slot->frame != frame) {
        if (slot->frame > d->completed) {
            LnvResult r = lnv_d12_wait_frame(d, slot->frame);
            if (r != LNV_OK) return r;
        }
        hr = LNV_D12_COM0(slot->cmd_alloc, Reset);
        if (FAILED(hr)) return lnv_d12_result_(d, hr, "ID3D12CommandAllocator::Reset");
        slot->frame = frame;
    }
    hr = LNV_D12_COM(d->cmd_list, Reset, slot->cmd_alloc, NULL);
    if (FAILED(hr)) return lnv_d12_result_(d, hr, "ID3D12GraphicsCommandList::Reset");
    d->barrier_count = 0u;
    return LNV_OK;
}

static LnvResult lnv_d12_submit_list_(LnvD12_ *d)
{
    ID3D12CommandList *lists[1];
    HRESULT hr = LNV_D12_COM0(d->cmd_list, Close);
    if (FAILED(hr)) return lnv_d12_result_(d, hr, "ID3D12GraphicsCommandList::Close");
    lists[0] = (ID3D12CommandList *)d->cmd_list;
    LNV_D12_COM(d->queue, ExecuteCommandLists, 1u, lists);
    if (lnv_d12_removed_(d)) return lnv_context_fail(d->ctx, LNV_ERR_DEVICE_LOST, "D3D12: device removed on submit");
    return LNV_OK;
}

/* ==== Resource barriers & 3D subresource state tracking ===================================== */

static uint32_t lnv_d12_subresource_(const LnvD12Texture_ *t, uint32_t mip, uint32_t layer, uint32_t plane)
{
    return mip + (layer * t->mips) + (plane * t->mips * t->layers);
}

static void lnv_d12_flush_barriers_(LnvD12_ *d)
{
    if (d->barrier_count == 0u) return;
    LNV_D12_COM(d->cmd_list, ResourceBarrier, d->barrier_count, d->barriers);
    d->barrier_count = 0u;
}

static void lnv_d12_push_transition_(LnvD12_ *d, ID3D12Resource *res, UINT sub, D3D12_RESOURCE_STATES before,
                                     D3D12_RESOURCE_STATES after)
{
    D3D12_RESOURCE_BARRIER *b;
    if (before == after) return;
    if (d->barrier_count == LNV_D12_BARRIER_BATCH) lnv_d12_flush_barriers_(d);
    b = &d->barriers[d->barrier_count++];
    memset(b, 0, sizeof(*b));
    b->Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b->Flags = D3D12_RESOURCE_BARRIER_FLAG_NONE;
    b->Transition.pResource = res;
    b->Transition.Subresource = sub;
    b->Transition.StateBefore = before;
    b->Transition.StateAfter = after;
}

static void lnv_d12_transition_buffer_(LnvD12_ *d, LnvD12Buffer_ *b, D3D12_RESOURCE_STATES target)
{
    /* ADR-0019 §4.1 #5: UPLOAD (GENERIC_READ) and READBACK (COPY_DEST) buffers never transition. */
    if (b->state_immutable || b->state == target) return;
    lnv_d12_push_transition_(d, b->resource, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, b->state, target);
    b->state = target;
}

static void lnv_d12_transition_tex_sub_(LnvD12_ *d, LnvD12Texture_ *t, uint32_t mip, uint32_t layer, uint32_t plane,
                                        D3D12_RESOURCE_STATES target)
{
    uint32_t sub = lnv_d12_subresource_(t, mip, layer, plane);
    if (sub >= t->subresource_count) return;
    if (t->states[sub] == target) return;
    lnv_d12_push_transition_(d, t->resource, sub, t->states[sub], target);
    t->states[sub] = target;
}

static void lnv_d12_transition_tex_all_planes_(LnvD12_ *d, LnvD12Texture_ *t, uint32_t mip, uint32_t layer,
                                               D3D12_RESOURCE_STATES target)
{
    uint32_t plane;
    for (plane = 0u; plane < t->plane_count; ++plane) {
        lnv_d12_transition_tex_sub_(d, t, mip, layer, plane, target);
    }
}

/* ==== Format capabilities & adapter query =================================================== */

static LnvGpuFormatFeatures lnv_d12_format_features(void *self, LnvGpuFormat format)
{
    LnvD12_ *d = lnv_d12_(self);
    const LnvGpuFormatInfo *info = lnv_gpu_format_info(format);
    DXGI_FORMAT dxgi = lnv_d12_format_(format);
    D3D12_FEATURE_DATA_FORMAT_SUPPORT fs;
    LnvGpuFormatFeatures bits = 0u;
    if (info == NULL || dxgi == DXGI_FORMAT_UNKNOWN || d->device == NULL) return 0u;
    if (lnv_gpu_format_is_depth_(format)) {
        DXGI_FORMAT srv_fmt = lnv_d12_depth_srv_(format);
        memset(&fs, 0, sizeof(fs));
        fs.Format = dxgi;
        if (SUCCEEDED(LNV_D12_COM(d->device, CheckFeatureSupport, D3D12_FEATURE_FORMAT_SUPPORT, &fs, (UINT)sizeof(fs)))) {
            if ((fs.Support1 & D3D12_FORMAT_SUPPORT1_DEPTH_STENCIL) != 0u) {
                bits |= LNV_GPU_FORMAT_FEATURE_DEPTH_STENCIL;
            }
            if ((fs.Support1 & D3D12_FORMAT_SUPPORT1_MULTISAMPLE_RENDERTARGET) != 0u && d->caps.max_msaa_samples > 1u) {
                bits |= LNV_GPU_FORMAT_FEATURE_MSAA;
            }
        }
        if (srv_fmt != DXGI_FORMAT_UNKNOWN) {
            memset(&fs, 0, sizeof(fs));
            fs.Format = srv_fmt;
            if (SUCCEEDED(LNV_D12_COM(d->device, CheckFeatureSupport, D3D12_FEATURE_FORMAT_SUPPORT, &fs, (UINT)sizeof(fs)))) {
                if ((fs.Support1 & D3D12_FORMAT_SUPPORT1_TEXTURE2D) != 0u &&
                    ((fs.Support1 & D3D12_FORMAT_SUPPORT1_SHADER_SAMPLE) != 0u ||
                     (fs.Support1 & D3D12_FORMAT_SUPPORT1_SHADER_SAMPLE_COMPARISON) != 0u ||
                     (fs.Support1 & D3D12_FORMAT_SUPPORT1_SHADER_LOAD) != 0u)) {
                    bits |= LNV_GPU_FORMAT_FEATURE_SAMPLED;
                }
                if ((fs.Support1 & D3D12_FORMAT_SUPPORT1_SHADER_SAMPLE) != 0u ||
                    (fs.Support1 & D3D12_FORMAT_SUPPORT1_SHADER_SAMPLE_COMPARISON) != 0u) {
                    bits |= LNV_GPU_FORMAT_FEATURE_FILTERABLE;
                }
            }
        }
        return bits;
    }
    memset(&fs, 0, sizeof(fs));
    fs.Format = dxgi;
    if (FAILED(LNV_D12_COM(d->device, CheckFeatureSupport, D3D12_FEATURE_FORMAT_SUPPORT, &fs, (UINT)sizeof(fs)))) {
        return 0u;
    }
    if ((fs.Support1 & D3D12_FORMAT_SUPPORT1_TEXTURE2D) != 0u &&
        ((fs.Support1 & D3D12_FORMAT_SUPPORT1_SHADER_SAMPLE) != 0u ||
         (fs.Support1 & D3D12_FORMAT_SUPPORT1_SHADER_LOAD) != 0u)) {
        bits |= LNV_GPU_FORMAT_FEATURE_SAMPLED;
    }
    if ((fs.Support1 & D3D12_FORMAT_SUPPORT1_SHADER_SAMPLE) != 0u && info->filterable) {
        bits |= LNV_GPU_FORMAT_FEATURE_FILTERABLE;
    }
    if ((fs.Support1 & D3D12_FORMAT_SUPPORT1_RENDER_TARGET) != 0u) {
        bits |= LNV_GPU_FORMAT_FEATURE_RENDER_TARGET;
    }
    if ((fs.Support1 & D3D12_FORMAT_SUPPORT1_BLENDABLE) != 0u && info->blendable) {
        bits |= LNV_GPU_FORMAT_FEATURE_BLENDABLE;
    }
    if (d->factory != NULL && lnv_gpu_swapchain_format_ok_(format) &&
        (fs.Support1 & D3D12_FORMAT_SUPPORT1_RENDER_TARGET) != 0u) {
        bits |= LNV_GPU_FORMAT_FEATURE_SWAPCHAIN;
    }
    if ((fs.Support1 & D3D12_FORMAT_SUPPORT1_MULTISAMPLE_RENDERTARGET) != 0u && d->caps.max_msaa_samples > 1u) {
        bits |= LNV_GPU_FORMAT_FEATURE_MSAA;
        if ((fs.Support1 & D3D12_FORMAT_SUPPORT1_MULTISAMPLE_RESOLVE) != 0u && !lnv_gpu_format_is_integer_(format)) {
            bits |= LNV_GPU_FORMAT_FEATURE_MSAA_RESOLVE;
        }
    }
    if (!info->srgb && (fs.Support1 & D3D12_FORMAT_SUPPORT1_TYPED_UNORDERED_ACCESS_VIEW) != 0u) {
        bits |= LNV_GPU_FORMAT_FEATURE_STORAGE;
    }
    return bits;
}

static bool lnv_d12_adapter_is_software_(const DXGI_ADAPTER_DESC1 *desc)
{
    /* On headless Windows Server / VM hosts, Microsoft Basic Render Driver (0x1414:0x8C)
     * can be enumerated without DXGI_ADAPTER_FLAG_SOFTWARE set. */
    return (desc->Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0u ||
           (desc->VendorId == 0x1414u && desc->DeviceId == 0x8Cu);
}

static LnvResult lnv_d12_query_caps_(LnvD12_ *d)
{
    LnvGpuCaps *c = &d->caps;
    DXGI_ADAPTER_DESC1 desc;
    IDXGIFactory5 *factory5 = NULL;
    UINT samples;
    HRESULT hr;

    memset(c, 0, sizeof(*c));
    c->size = (uint32_t)sizeof(*c);
    c->backend = LNV_GPU_BACKEND_D3D12;
    c->shader_format = LNV_GPU_SHADER_DXIL;
    c->max_texture_2d = D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION;
    c->max_texture_array_layers = D3D12_REQ_TEXTURE2D_ARRAY_AXIS_DIMENSION;
    c->uniform_offset_alignment = 256u;
    c->bc_compression = true;
    /* Part 2 advertises only baseline capabilities implemented so far; compute, storage, indirect,
     * cube array, and full graphics features are enabled as Parts 3 and 4 land. */
    c->features = LNV_GPU_FEATURE_DEPTH_CLIP_ZERO_TO_ONE | LNV_GPU_FEATURE_TEXTURE_2D_ARRAY_RENDER_TARGET;
    c->max_uniform_block_size = LNV_GPU_MAX_UNIFORM_SIZE;
    c->max_uniform_blocks_per_stage = LNV_GPU_MAX_UNIFORM_SLOTS;
    c->max_sampled_textures_per_stage = LNV_GPU_MAX_TEXTURE_SLOTS;
    c->max_samplers_per_stage = LNV_GPU_MAX_SAMPLER_SLOTS;
    c->max_anisotropy = 1u;

    {
        UINT64 freq = 0u;
        if (d->queue != NULL && SUCCEEDED(LNV_D12_COM(d->queue, GetTimestampFrequency, &freq)) && freq > 0u) {
            d->timestamp_freq = (uint64_t)freq;
            c->timestamp_queries = true;
        }
    }

    c->max_msaa_samples = 1u;
    for (samples = 8u; samples > 1u; samples >>= 1) {
        D3D12_FEATURE_DATA_MULTISAMPLE_QUALITY_LEVELS mq;
        memset(&mq, 0, sizeof(mq));
        mq.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        mq.SampleCount = samples;
        mq.Flags = D3D12_MULTISAMPLE_QUALITY_LEVELS_FLAG_NONE;
        if (SUCCEEDED(LNV_D12_COM(d->device, CheckFeatureSupport, D3D12_FEATURE_MULTISAMPLE_QUALITY_LEVELS, &mq,
                                  (UINT)sizeof(mq))) &&
            mq.NumQualityLevels > 0u) {
            c->max_msaa_samples = samples;
            break;
        }
    }

    memset(&desc, 0, sizeof(desc));
    hr = LNV_D12_COM(d->adapter, GetDesc1, &desc);
    if (FAILED(hr)) return lnv_d12_result_(d, hr, "IDXGIAdapter1::GetDesc1");
    c->vendor_id = desc.VendorId;
    c->device_id = desc.DeviceId;
    (void)WideCharToMultiByte(CP_UTF8, 0, desc.Description, -1, c->device_name, (int)sizeof(c->device_name), NULL, NULL);
    c->device_name[sizeof(c->device_name) - 1u] = '\0';
    c->dedicated_video_memory = (uint64_t)desc.DedicatedVideoMemory;
    c->shared_system_memory = (uint64_t)desc.SharedSystemMemory;
    c->software = lnv_d12_adapter_is_software_(&desc);
    {
        LARGE_INTEGER umd;
        memset(&umd, 0, sizeof(umd));
        if (SUCCEEDED(LNV_D12_COM(d->adapter, CheckInterfaceSupport, LNV_D12_REF(IID_IDXGIDevice), &umd))) {
            (void)snprintf(c->driver_version, sizeof(c->driver_version), "%u.%u.%u.%u",
                           (unsigned)((umd.QuadPart >> 48) & 0xFFFF), (unsigned)((umd.QuadPart >> 32) & 0xFFFF),
                           (unsigned)((umd.QuadPart >> 16) & 0xFFFF), (unsigned)(umd.QuadPart & 0xFFFF));
        }
    }

    d->tearing = false;
    if (d->factory != NULL &&
        SUCCEEDED(LNV_D12_COM(d->factory, QueryInterface, LNV_D12_REF(IID_IDXGIFactory5), (void **)&factory5))) {
        BOOL allow = FALSE;
        if (SUCCEEDED(LNV_D12_COM(factory5, CheckFeatureSupport, DXGI_FEATURE_PRESENT_ALLOW_TEARING, &allow,
                                  (UINT)sizeof(allow)))) {
            d->tearing = allow != FALSE;
        }
        LNV_D12_RELEASE(factory5);
    }
    c->tearing_supported = d->tearing;
    c->present_modes = (1u << LNV_GPU_PRESENT_FIFO) | (1u << LNV_GPU_PRESENT_MAILBOX);
    if (d->tearing) c->present_modes |= 1u << LNV_GPU_PRESENT_IMMEDIATE;
    return LNV_OK;
}

static void lnv_d12_caps(void *self, LnvGpuCaps *out) { *out = lnv_d12_(self)->caps; }

/* ==== Buffers (GPU / UPLOAD / READBACK) ===================================================== */

static void lnv_d12_buffer_free_(LnvD12_ *d, LnvD12Buffer_ *b)
{
    if (b == NULL) return;
    if (b->init_pending) {
        lnv_d12_cancel_init_(d, b);
        b->init_pending = false;
    }
    lnv_d12_ma_free_resource_(b->init_alloc, b->init_res);
    b->init_alloc = NULL;
    b->init_res = NULL;
    if (b->mapped != NULL && b->resource != NULL) {
        D3D12_RANGE wr = {0, 0};
        LNV_D12_COM(b->resource, Unmap, 0u, &wr);
        b->mapped = NULL;
    }
    lnv_d12_ma_free_resource_(b->allocation, b->resource);
    b->allocation = NULL;
    b->resource = NULL;
    lnv_free(d->allocator, b, sizeof(LnvD12Buffer_), LNV_ALIGNOF(LnvD12Buffer_));
}

static LnvResult lnv_d12_buffer_create(void *self, const LnvGpuBufferDesc *desc, const void *initial, LnvGpuNative *out)
{
    LnvD12_ *d = lnv_d12_(self);
    LnvD12Buffer_ *b;
    D3D12_RESOURCE_DESC rd;
    D3D12_HEAP_TYPE heap_type;
    D3D12_RESOURCE_STATES init_state;
    uint64_t alloc_size = desc->byte_size;
    HRESULT hr;

    if (desc->memory == LNV_GPU_MEMORY_GPU && (desc->usage & LNV_GPU_BUFFER_UNIFORM) != 0u) {
        uint64_t tmp = 0;
        if (lnv_add_overflow_u64(alloc_size, 255u, &tmp)) {
            return lnv_context_fail(d->ctx, LNV_ERR_LIMIT_EXCEEDED, "D3D12: uniform buffer size overflow");
        }
        alloc_size = tmp & ~(uint64_t)255u;
    }

    b = (LnvD12Buffer_ *)lnv_alloc(d->allocator, sizeof(LnvD12Buffer_), LNV_ALIGNOF(LnvD12Buffer_));
    if (b == NULL) return lnv_context_fail(d->ctx, LNV_ERR_OUT_OF_MEMORY, "D3D12: out of memory");
    memset(b, 0, sizeof(*b));
    b->size = desc->byte_size;
    b->alloc_size = alloc_size;

    memset(&rd, 0, sizeof(rd));
    rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    rd.Alignment = 0u;
    rd.Width = alloc_size;
    rd.Height = 1u;
    rd.DepthOrArraySize = 1u;
    rd.MipLevels = 1u;
    rd.Format = DXGI_FORMAT_UNKNOWN;
    rd.SampleDesc.Count = 1u;
    rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    rd.Flags = D3D12_RESOURCE_FLAG_NONE;

    if (desc->memory == LNV_GPU_MEMORY_READBACK) {
        b->kind = LNV_D12_BUFFER_READBACK;
        heap_type = D3D12_HEAP_TYPE_READBACK;
        init_state = D3D12_RESOURCE_STATE_COPY_DEST;
        b->state_immutable = true;
    } else if (desc->memory == LNV_GPU_MEMORY_UPLOAD) {
        b->kind = LNV_D12_BUFFER_UPLOAD;
        heap_type = D3D12_HEAP_TYPE_UPLOAD;
        init_state = D3D12_RESOURCE_STATE_GENERIC_READ;
        b->state_immutable = true;
    } else {
        b->kind = LNV_D12_BUFFER_GPU;
        heap_type = D3D12_HEAP_TYPE_DEFAULT;
        init_state = D3D12_RESOURCE_STATE_COMMON;
        if ((desc->usage & LNV_GPU_BUFFER_STORAGE) != 0u) {
            rd.Flags |= D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
        }
    }
    b->state = init_state;

    hr = lnv_d12_ma_create_resource_(d->ma, heap_type, &rd, init_state, NULL, false, &b->allocation, &b->resource);
    if (FAILED(hr)) {
        lnv_d12_buffer_free_(d, b);
        return lnv_d12_result_(d, hr, "D3D12MA::CreateResource (buffer)");
    }

    if (initial != NULL && b->kind == LNV_D12_BUFFER_GPU) {
        D3D12_RESOURCE_DESC sd = rd;
        D3D12_RANGE rr = {0, 0};
        void *p = NULL;
        sd.Flags = D3D12_RESOURCE_FLAG_NONE;
        hr = lnv_d12_ma_create_resource_(d->ma, D3D12_HEAP_TYPE_UPLOAD, &sd, D3D12_RESOURCE_STATE_GENERIC_READ, NULL,
                                         false, &b->init_alloc, &b->init_res);
        if (FAILED(hr)) {
            lnv_d12_buffer_free_(d, b);
            return lnv_d12_result_(d, hr, "D3D12MA::CreateResource (buffer init staging)");
        }
        hr = LNV_D12_COM(b->init_res, Map, 0u, &rr, &p);
        if (FAILED(hr) || p == NULL) {
            lnv_d12_buffer_free_(d, b);
            return lnv_d12_result_(d, FAILED(hr) ? hr : E_FAIL, "Map (buffer init staging)");
        }
        memcpy(p, initial, (size_t)desc->byte_size);
        if (alloc_size > desc->byte_size) {
            memset((unsigned char *)p + desc->byte_size, 0, (size_t)(alloc_size - desc->byte_size));
        }
        LNV_D12_COM(b->init_res, Unmap, 0u, NULL);
        if (lnv_d12_push_init_(d, false, b) != LNV_OK) {
            lnv_d12_buffer_free_(d, b);
            return lnv_context_fail(d->ctx, LNV_ERR_OUT_OF_MEMORY, "D3D12: out of memory");
        }
        b->init_pending = true;
    }

    *out = LNV_D12_NATIVE(b);
    return LNV_OK;
}

static LnvResult lnv_d12_upload_buffer_create(void *self, uint64_t size, LnvGpuNative *out, void **out_mapped)
{
    LnvD12_ *d = lnv_d12_(self);
    LnvD12Buffer_ *b;
    D3D12_RESOURCE_DESC rd;
    D3D12_RANGE rr = {0, 0};
    uint64_t rounded = 0;
    HRESULT hr;

    if (lnv_add_overflow_u64(size, 255u, &rounded)) {
        return lnv_context_fail(d->ctx, LNV_ERR_LIMIT_EXCEEDED, "D3D12: upload buffer size overflow");
    }
    rounded &= ~(uint64_t)255u;

    b = (LnvD12Buffer_ *)lnv_alloc(d->allocator, sizeof(LnvD12Buffer_), LNV_ALIGNOF(LnvD12Buffer_));
    if (b == NULL) return lnv_context_fail(d->ctx, LNV_ERR_OUT_OF_MEMORY, "D3D12: out of memory");
    memset(b, 0, sizeof(*b));
    b->kind = LNV_D12_BUFFER_UPLOAD;
    b->size = size;
    b->alloc_size = rounded;
    b->state = D3D12_RESOURCE_STATE_GENERIC_READ;
    b->state_immutable = true;

    memset(&rd, 0, sizeof(rd));
    rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    rd.Width = rounded;
    rd.Height = 1u;
    rd.DepthOrArraySize = 1u;
    rd.MipLevels = 1u;
    rd.Format = DXGI_FORMAT_UNKNOWN;
    rd.SampleDesc.Count = 1u;
    rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

    hr = lnv_d12_ma_create_resource_(d->ma, D3D12_HEAP_TYPE_UPLOAD, &rd, D3D12_RESOURCE_STATE_GENERIC_READ, NULL, false,
                                     &b->allocation, &b->resource);
    if (FAILED(hr)) {
        lnv_d12_buffer_free_(d, b);
        return lnv_d12_result_(d, hr, "D3D12MA::CreateResource (upload buffer)");
    }
    hr = LNV_D12_COM(b->resource, Map, 0u, &rr, &b->mapped);
    if (FAILED(hr) || b->mapped == NULL) {
        lnv_d12_buffer_free_(d, b);
        return lnv_d12_result_(d, FAILED(hr) ? hr : E_FAIL, "Map (upload buffer)");
    }
    *out = LNV_D12_NATIVE(b);
    *out_mapped = b->mapped;
    return LNV_OK;
}

static void lnv_d12_buffer_destroy(void *self, LnvGpuNative n)
{
    lnv_d12_buffer_free_(lnv_d12_(self), LNV_D12_PTR(LnvD12Buffer_, n));
}

static LnvResult lnv_d12_buffer_read(void *self, LnvGpuNative n, uint64_t offset, void *dst, uint64_t size)
{
    LnvD12_ *d = lnv_d12_(self);
    LnvD12Buffer_ *b = LNV_D12_PTR(LnvD12Buffer_, n);
    D3D12_RANGE rr, wr = {0, 0};
    void *p = NULL;
    HRESULT hr;
    rr.Begin = (SIZE_T)offset;
    rr.End = (SIZE_T)(offset + size);
    hr = LNV_D12_COM(b->resource, Map, 0u, &rr, &p);
    if (FAILED(hr) || p == NULL) {
        return lnv_d12_result_(d, FAILED(hr) ? hr : E_FAIL, "Map (readback buffer)");
    }
    memcpy(dst, (const unsigned char *)p + offset, (size_t)size);
    LNV_D12_COM(b->resource, Unmap, 0u, &wr);
    return LNV_OK;
}

/* ==== Textures ============================================================================== */

static void lnv_d12_fill_rtv_desc_(const LnvD12Texture_ *t, DXGI_FORMAT fmt, uint32_t mip, uint32_t layer,
                                   D3D12_RENDER_TARGET_VIEW_DESC *rd)
{
    memset(rd, 0, sizeof(*rd));
    rd->Format = fmt;
    if (t->sample_count > 1u) {
        rd->ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2DMS;
    } else if (t->layers > 1u || t->dimension != LNV_GPU_TEXTURE_DIMENSION_2D) {
        rd->ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2DARRAY;
        rd->Texture2DArray.MipSlice = mip;
        rd->Texture2DArray.FirstArraySlice = layer;
        rd->Texture2DArray.ArraySize = 1u;
    } else {
        rd->ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
        rd->Texture2D.MipSlice = mip;
    }
}

static void lnv_d12_fill_dsv_desc_(const LnvD12Texture_ *t, uint32_t mip, uint32_t layer, bool read_only,
                                   D3D12_DEPTH_STENCIL_VIEW_DESC *dd)
{
    memset(dd, 0, sizeof(*dd));
    dd->Format = t->view_format;
    if (read_only) {
        dd->Flags = D3D12_DSV_FLAG_READ_ONLY_DEPTH;
        if (lnv_gpu_format_has_stencil_(t->format)) dd->Flags |= D3D12_DSV_FLAG_READ_ONLY_STENCIL;
    }
    if (t->sample_count > 1u) {
        dd->ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2DMS;
    } else if (t->layers > 1u || t->dimension != LNV_GPU_TEXTURE_DIMENSION_2D) {
        dd->ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2DARRAY;
        dd->Texture2DArray.MipSlice = mip;
        dd->Texture2DArray.FirstArraySlice = layer;
        dd->Texture2DArray.ArraySize = 1u;
    } else {
        dd->ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
        dd->Texture2D.MipSlice = mip;
    }
}

static void lnv_d12_texture_free_(LnvD12_ *d, LnvD12Texture_ *t)
{
    if (t == NULL) return;
    if (t->init_pending) {
        lnv_d12_cancel_init_(d, t);
        t->init_pending = false;
    }
    lnv_d12_ma_free_resource_(t->init_alloc, t->init_res);
    t->init_alloc = NULL;
    t->init_res = NULL;
    if (t->rtv_slot != LNV_D12_DESC_NONE) {
        lnv_d12_desc_pool_free_(&d->rtv_pool, t->rtv_slot);
        t->rtv_slot = LNV_D12_DESC_NONE;
    }
    if (t->dsv_slot != LNV_D12_DESC_NONE) {
        lnv_d12_desc_pool_free_(&d->dsv_pool, t->dsv_slot);
        t->dsv_slot = LNV_D12_DESC_NONE;
    }
    if (t->states != NULL && t->states != &t->inline_state) {
        size_t bytes = 0;
        (void)lnv_mul_overflow_size((size_t)t->subresource_count, sizeof(D3D12_RESOURCE_STATES), &bytes);
        lnv_free(d->allocator, t->states, bytes, LNV_ALIGNOF(D3D12_RESOURCE_STATES));
        t->states = NULL;
    }
    lnv_d12_ma_free_resource_(t->allocation, t->resource);
    t->allocation = NULL;
    t->resource = NULL;
    lnv_free(d->allocator, t, sizeof(LnvD12Texture_), LNV_ALIGNOF(LnvD12Texture_));
}

static LnvResult lnv_d12_texture_create(void *self, const LnvGpuTextureDesc *desc, const LnvGpuTextureData *initial,
                                        LnvGpuNative *out)
{
    LnvD12_ *d = lnv_d12_(self);
    LnvD12Texture_ *t;
    D3D12_RESOURCE_DESC rd;
    DXGI_FORMAT view_fmt = lnv_d12_format_(desc->format);
    bool is_depth = lnv_gpu_format_is_depth_(desc->format);
    size_t ml = 0, total_subs = 0;
    uint32_t i;
    HRESULT hr;
    LnvResult r;

    t = (LnvD12Texture_ *)lnv_alloc(d->allocator, sizeof(LnvD12Texture_), LNV_ALIGNOF(LnvD12Texture_));
    if (t == NULL) return lnv_context_fail(d->ctx, LNV_ERR_OUT_OF_MEMORY, "D3D12: out of memory");
    memset(t, 0, sizeof(*t));
    t->rtv_slot = LNV_D12_DESC_NONE;
    t->dsv_slot = LNV_D12_DESC_NONE;
    t->format = desc->format;
    t->view_format = view_fmt;
    t->dimension = desc->dimension;
    t->usage = desc->usage;
    t->width = desc->width;
    t->height = desc->height;
    t->mips = desc->mip_levels;
    t->layers = desc->array_layers;
    t->sample_count = desc->sample_count != 0u ? desc->sample_count : 1u;

    memset(&rd, 0, sizeof(rd));
    rd.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    rd.Width = desc->width;
    rd.Height = desc->height;
    rd.DepthOrArraySize = (UINT16)desc->array_layers;
    rd.MipLevels = (UINT16)desc->mip_levels;
    rd.Format = (is_depth && (desc->usage & LNV_GPU_TEXTURE_SAMPLED) != 0u) ? lnv_d12_depth_typeless_(desc->format)
                                                                            : view_fmt;
    rd.SampleDesc.Count = t->sample_count;
    rd.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
    if ((desc->usage & LNV_GPU_TEXTURE_RENDER_TARGET) != 0u) rd.Flags |= D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    if ((desc->usage & LNV_GPU_TEXTURE_DEPTH_STENCIL) != 0u) {
        rd.Flags |= D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
        if ((desc->usage & LNV_GPU_TEXTURE_SAMPLED) == 0u) {
            rd.Flags |= D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE;
        }
    }
    if ((desc->usage & LNV_GPU_TEXTURE_STORAGE) != 0u) rd.Flags |= D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;

    t->plane_count = lnv_d12_plane_count_(d->device, rd.Format);
    if (lnv_mul_overflow_size((size_t)t->mips, (size_t)t->layers, &ml) ||
        lnv_mul_overflow_size(ml, (size_t)t->plane_count, &total_subs) || total_subs == 0u ||
        total_subs > (size_t)UINT32_MAX) {
        lnv_d12_texture_free_(d, t);
        return lnv_context_fail(d->ctx, LNV_ERR_LIMIT_EXCEEDED, "D3D12: texture subresource count overflow");
    }
    t->subresource_count = (uint32_t)total_subs;
    if (t->subresource_count == 1u) {
        t->inline_state = D3D12_RESOURCE_STATE_COMMON;
        t->states = &t->inline_state;
    } else {
        size_t sbytes = 0;
        if (lnv_mul_overflow_size((size_t)t->subresource_count, sizeof(D3D12_RESOURCE_STATES), &sbytes)) {
            lnv_d12_texture_free_(d, t);
            return lnv_context_fail(d->ctx, LNV_ERR_OUT_OF_MEMORY, "D3D12: out of memory");
        }
        t->states = (D3D12_RESOURCE_STATES *)lnv_alloc(d->allocator, sbytes, LNV_ALIGNOF(D3D12_RESOURCE_STATES));
        if (t->states == NULL) {
            lnv_d12_texture_free_(d, t);
            return lnv_context_fail(d->ctx, LNV_ERR_OUT_OF_MEMORY, "D3D12: out of memory");
        }
        for (i = 0u; i < t->subresource_count; ++i) t->states[i] = D3D12_RESOURCE_STATE_COMMON;
    }

    hr = lnv_d12_ma_create_resource_(d->ma, D3D12_HEAP_TYPE_DEFAULT, &rd, D3D12_RESOURCE_STATE_COMMON, NULL, false,
                                     &t->allocation, &t->resource);
    if (FAILED(hr)) {
        lnv_d12_texture_free_(d, t);
        return lnv_d12_result_(d, hr, "D3D12MA::CreateResource (texture)");
    }

    /* ADR-0019 §3.1 #2: Placed RT/DS textures require Clear, Copy, or DiscardResource before first load. */
    t->needs_rt_ds_init = lnv_d12_ma_is_placed_(t->allocation) &&
                          ((desc->usage & (LNV_GPU_TEXTURE_RENDER_TARGET | LNV_GPU_TEXTURE_DEPTH_STENCIL)) != 0u);

    if ((desc->usage & LNV_GPU_TEXTURE_RENDER_TARGET) != 0u) {
        D3D12_RENDER_TARGET_VIEW_DESC rtvd;
        r = lnv_d12_desc_pool_alloc_(d, &d->rtv_pool, &t->rtv_slot, &t->rtv);
        if (r != LNV_OK) {
            lnv_d12_texture_free_(d, t);
            return r;
        }
        lnv_d12_fill_rtv_desc_(t, view_fmt, 0u, 0u, &rtvd);
        LNV_D12_COM(d->device, CreateRenderTargetView, t->resource, &rtvd, t->rtv);
    }
    if ((desc->usage & LNV_GPU_TEXTURE_DEPTH_STENCIL) != 0u) {
        D3D12_DEPTH_STENCIL_VIEW_DESC dsvd;
        r = lnv_d12_desc_pool_alloc_(d, &d->dsv_pool, &t->dsv_slot, &t->dsv);
        if (r != LNV_OK) {
            lnv_d12_texture_free_(d, t);
            return r;
        }
        lnv_d12_fill_dsv_desc_(t, 0u, 0u, false, &dsvd);
        LNV_D12_COM(d->device, CreateDepthStencilView, t->resource, &dsvd, t->dsv);
    }

    if (initial != NULL) {
        const LnvGpuFormatInfo *fi = lnv_gpu_format_info(desc->format);
        size_t row_bytes = 0, dst_pitch = 0, layer_bytes = 0, layer_stride = 0, total_bytes = 0;
        D3D12_RESOURCE_DESC sd;
        D3D12_RANGE rr = {0, 0};
        void *mapped = NULL;
        uint32_t layer, row;
        if (fi == NULL || fi->bytes_per_pixel == 0u ||
            lnv_mul_overflow_size((size_t)desc->width, (size_t)fi->bytes_per_pixel, &row_bytes) ||
            lnv_align_up_size(row_bytes, D3D12_TEXTURE_DATA_PITCH_ALIGNMENT, &dst_pitch) ||
            lnv_mul_overflow_size(dst_pitch, (size_t)desc->height, &layer_bytes) ||
            lnv_align_up_size(layer_bytes, D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT, &layer_stride) ||
            lnv_mul_overflow_size(layer_stride, (size_t)desc->array_layers, &total_bytes)) {
            lnv_d12_texture_free_(d, t);
            return lnv_context_fail(d->ctx, LNV_ERR_LIMIT_EXCEEDED, "D3D12: texture initial upload size overflow");
        }
        memset(&sd, 0, sizeof(sd));
        sd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        sd.Width = (UINT64)total_bytes;
        sd.Height = 1u;
        sd.DepthOrArraySize = 1u;
        sd.MipLevels = 1u;
        sd.Format = DXGI_FORMAT_UNKNOWN;
        sd.SampleDesc.Count = 1u;
        sd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        hr = lnv_d12_ma_create_resource_(d->ma, D3D12_HEAP_TYPE_UPLOAD, &sd, D3D12_RESOURCE_STATE_GENERIC_READ, NULL,
                                         false, &t->init_alloc, &t->init_res);
        if (FAILED(hr)) {
            lnv_d12_texture_free_(d, t);
            return lnv_d12_result_(d, hr, "D3D12MA::CreateResource (texture init staging)");
        }
        hr = LNV_D12_COM(t->init_res, Map, 0u, &rr, &mapped);
        if (FAILED(hr) || mapped == NULL) {
            lnv_d12_texture_free_(d, t);
            return lnv_d12_result_(d, FAILED(hr) ? hr : E_FAIL, "Map (texture init staging)");
        }
        for (layer = 0u; layer < desc->array_layers; ++layer) {
            unsigned char *dst_base = (unsigned char *)mapped + (size_t)layer * layer_stride;
            const unsigned char *src_base = (const unsigned char *)initial[layer].data;
            uint32_t src_pitch = initial[layer].row_pitch;
            for (row = 0u; row < desc->height; ++row) {
                memcpy(dst_base + (size_t)row * dst_pitch, src_base + (size_t)row * src_pitch, row_bytes);
            }
        }
        LNV_D12_COM(t->init_res, Unmap, 0u, NULL);
        t->init_row_pitch = (uint32_t)dst_pitch;
        t->init_layer_stride = (uint64_t)layer_stride;
        if (lnv_d12_push_init_(d, true, t) != LNV_OK) {
            lnv_d12_texture_free_(d, t);
            return lnv_context_fail(d->ctx, LNV_ERR_OUT_OF_MEMORY, "D3D12: out of memory");
        }
        t->init_pending = true;
    }

    *out = LNV_D12_NATIVE(t);
    return LNV_OK;
}

static void lnv_d12_texture_destroy(void *self, LnvGpuNative n)
{
    lnv_d12_texture_free_(lnv_d12_(self), LNV_D12_PTR(LnvD12Texture_, n));
}

/* ==== Shaders, Samplers, Pipelines (Part 3 adds sampler heap, root sig & PSO) =============== */

static LnvResult lnv_d12_shader_create(void *self, const LnvGpuShaderDesc *desc, LnvGpuNative *out)
{
    LnvD12_ *d = lnv_d12_(self);
    LnvD12Shader_ *s;
    if (desc->format != LNV_GPU_SHADER_DXIL) {
        return lnv_context_fail(d->ctx, LNV_ERR_UNSUPPORTED, "D3D12: shaders must be DXIL (SM 6.0)");
    }
    s = (LnvD12Shader_ *)lnv_alloc(d->allocator, sizeof(LnvD12Shader_), LNV_ALIGNOF(LnvD12Shader_));
    if (s == NULL) return lnv_context_fail(d->ctx, LNV_ERR_OUT_OF_MEMORY, "D3D12: out of memory");
    memset(s, 0, sizeof(*s));
    s->stage = desc->stage;
    s->bytecode = lnv_alloc(d->allocator, desc->code_size, 16u);
    if (s->bytecode == NULL) {
        lnv_free(d->allocator, s, sizeof(LnvD12Shader_), LNV_ALIGNOF(LnvD12Shader_));
        return lnv_context_fail(d->ctx, LNV_ERR_OUT_OF_MEMORY, "D3D12: out of memory");
    }
    memcpy(s->bytecode, desc->code, desc->code_size);
    s->bytecode_size = desc->code_size;
    s->binding_count = desc->binding_count;
    if (desc->binding_count > 0u) {
        memcpy(s->bindings, desc->bindings, (size_t)desc->binding_count * sizeof(LnvGpuBindingDecl));
    }
    s->workgroup_size[0] = desc->workgroup_size[0];
    s->workgroup_size[1] = desc->workgroup_size[1];
    s->workgroup_size[2] = desc->workgroup_size[2];
    s->flags = desc->flags;
    *out = LNV_D12_NATIVE(s);
    return LNV_OK;
}

static void lnv_d12_shader_destroy(void *self, LnvGpuNative n)
{
    LnvD12_ *d = lnv_d12_(self);
    LnvD12Shader_ *s = LNV_D12_PTR(LnvD12Shader_, n);
    if (s == NULL) return;
    if (s->bytecode != NULL) lnv_free(d->allocator, s->bytecode, s->bytecode_size, 16u);
    lnv_free(d->allocator, s, sizeof(LnvD12Shader_), LNV_ALIGNOF(LnvD12Shader_));
}

static LnvResult lnv_d12_sampler_create(void *self, const LnvGpuSamplerDesc *desc, LnvGpuNative *out)
{
    LnvD12_ *d = lnv_d12_(self);
    LNV_UNUSED(desc);
    LNV_UNUSED(out);
    return lnv_context_fail(d->ctx, LNV_ERR_NOT_IMPLEMENTED,
                            "D3D12: sampler deduplication heap is implemented in T6-GPU-02 Part 3");
}

static void lnv_d12_sampler_destroy(void *self, LnvGpuNative n)
{
    LNV_UNUSED(self);
    LNV_UNUSED(n);
}

static LnvResult lnv_d12_pipeline_create(void *self, const LnvGpuPipelineDesc *desc, LnvGpuNative vs, LnvGpuNative fs,
                                         LnvGpuNative *out)
{
    LnvD12_ *d = lnv_d12_(self);
    LNV_UNUSED(desc);
    LNV_UNUSED(vs);
    LNV_UNUSED(fs);
    LNV_UNUSED(out);
    return lnv_context_fail(d->ctx, LNV_ERR_NOT_IMPLEMENTED,
                            "D3D12: graphics pipelines and descriptor heaps are implemented in T6-GPU-02 Part 3");
}

static void lnv_d12_pipeline_destroy(void *self, LnvGpuNative n)
{
    LNV_UNUSED(self);
    LNV_UNUSED(n);
}

static void lnv_d12_set_debug_name(void *self, LnvGpuObjectType type, LnvGpuNative n, const char *name)
{
    LNV_UNUSED(self);
    if (n == 0u || name == NULL || name[0] == '\0') return;
    switch (type) {
    case LNV_GPU_OBJECT_BUFFER: {
        LnvD12Buffer_ *b = LNV_D12_PTR(LnvD12Buffer_, n);
        lnv_d12_set_obj_name_((ID3D12Object *)b->resource, name);
        break;
    }
    case LNV_GPU_OBJECT_TEXTURE: {
        LnvD12Texture_ *t = LNV_D12_PTR(LnvD12Texture_, n);
        lnv_d12_set_obj_name_((ID3D12Object *)t->resource, name);
        break;
    }
    default: break;
    }
}

/* ==== Command execution ===================================================================== */

static void lnv_d12_emit_inits_(LnvD12_ *d)
{
    size_t i;
    if (d->init_count == 0u) return;
    for (i = 0u; i < d->init_count; ++i) {
        if (d->inits[i].is_texture) {
            LnvD12Texture_ *t = (LnvD12Texture_ *)d->inits[i].object;
            uint32_t layer;
            for (layer = 0u; layer < t->layers; ++layer) {
                lnv_d12_transition_tex_all_planes_(d, t, 0u, layer, D3D12_RESOURCE_STATE_COPY_DEST);
            }
        } else {
            LnvD12Buffer_ *b = (LnvD12Buffer_ *)d->inits[i].object;
            lnv_d12_transition_buffer_(d, b, D3D12_RESOURCE_STATE_COPY_DEST);
        }
    }
    lnv_d12_flush_barriers_(d);
    for (i = 0u; i < d->init_count; ++i) {
        if (d->inits[i].is_texture) {
            LnvD12Texture_ *t = (LnvD12Texture_ *)d->inits[i].object;
            uint32_t layer;
            for (layer = 0u; layer < t->layers; ++layer) {
                D3D12_TEXTURE_COPY_LOCATION dst_loc, src_loc;
                memset(&dst_loc, 0, sizeof(dst_loc));
                dst_loc.pResource = t->resource;
                dst_loc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
                dst_loc.SubresourceIndex = lnv_d12_subresource_(t, 0u, layer, 0u);
                memset(&src_loc, 0, sizeof(src_loc));
                src_loc.pResource = t->init_res;
                src_loc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
                src_loc.PlacedFootprint.Offset = (UINT64)layer * t->init_layer_stride;
                src_loc.PlacedFootprint.Footprint.Format = lnv_d12_copy_format_(t->format);
                src_loc.PlacedFootprint.Footprint.Width = t->width;
                src_loc.PlacedFootprint.Footprint.Height = t->height;
                src_loc.PlacedFootprint.Footprint.Depth = 1u;
                src_loc.PlacedFootprint.Footprint.RowPitch = t->init_row_pitch;
                LNV_D12_COM(d->cmd_list, CopyTextureRegion, &dst_loc, 0u, 0u, 0u, &src_loc, NULL);
            }
            t->needs_rt_ds_init = false;
        } else {
            LnvD12Buffer_ *b = (LnvD12Buffer_ *)d->inits[i].object;
            LNV_D12_COM(d->cmd_list, CopyBufferRegion, b->resource, 0u, b->init_res, 0u, b->alloc_size);
        }
    }
}

static void lnv_d12_commit_inits_(LnvD12_ *d, uint64_t frame)
{
    size_t i;
    for (i = 0u; i < d->init_count; ++i) {
        if (d->inits[i].is_texture) {
            LnvD12Texture_ *t = (LnvD12Texture_ *)d->inits[i].object;
            t->init_pending = false;
            (void)lnv_d12_defer_staging_(d, frame, t->init_res, t->init_alloc);
            t->init_res = NULL;
            t->init_alloc = NULL;
        } else {
            LnvD12Buffer_ *b = (LnvD12Buffer_ *)d->inits[i].object;
            b->init_pending = false;
            (void)lnv_d12_defer_staging_(d, frame, b->init_res, b->init_alloc);
            b->init_res = NULL;
            b->init_alloc = NULL;
        }
    }
    d->init_count = 0u;
}

static LnvResult lnv_d12_exec_begin_pass_(LnvD12_ *d, uint64_t frame, const LnvGpuCmd *c)
{
    D3D12_CPU_DESCRIPTOR_HANDLE rtvs[LNV_GPU_MAX_COLOR_TARGETS];
    D3D12_CPU_DESCRIPTOR_HANDLE dsv;
    bool has_dsv = false;
    uint32_t i;
    LnvResult r;
    D3D12_VIEWPORT vp;
    D3D12_RECT sc;
    memset(rtvs, 0, sizeof(rtvs));
    memset(&dsv, 0, sizeof(dsv));

    for (i = 0u; i < c->u.begin_pass.count; ++i) {
        const LnvGpuPassAttachment *a = &c->u.begin_pass.attachments[i];
        LnvD12Texture_ *t = LNV_D12_PTR(LnvD12Texture_, a->texture);
        lnv_d12_transition_tex_all_planes_(d, t, a->mip_level, a->array_layer, D3D12_RESOURCE_STATE_RENDER_TARGET);
    }
    if (c->u.begin_pass.depth != NULL) {
        const LnvGpuPassDepthAttachment *da = c->u.begin_pass.depth;
        LnvD12Texture_ *dt = LNV_D12_PTR(LnvD12Texture_, da->texture);
        D3D12_RESOURCE_STATES dst =
            da->depth_read_only ? D3D12_RESOURCE_STATE_DEPTH_READ : D3D12_RESOURCE_STATE_DEPTH_WRITE;
        lnv_d12_transition_tex_all_planes_(d, dt, da->mip_level, da->array_layer, dst);
    }
    lnv_d12_flush_barriers_(d);

    for (i = 0u; i < c->u.begin_pass.count; ++i) {
        const LnvGpuPassAttachment *a = &c->u.begin_pass.attachments[i];
        LnvD12Texture_ *t = LNV_D12_PTR(LnvD12Texture_, a->texture);
        if (t->needs_rt_ds_init) {
            if (a->load != LNV_GPU_LOAD_CLEAR) {
                LNV_D12_COM(d->cmd_list, DiscardResource, t->resource, NULL);
            }
            t->needs_rt_ds_init = false;
        }
        if (a->mip_level == 0u && a->array_layer == 0u && t->rtv_slot != LNV_D12_DESC_NONE) {
            rtvs[i] = t->rtv;
        } else {
            uint32_t tmp_slot = LNV_D12_DESC_NONE;
            D3D12_RENDER_TARGET_VIEW_DESC rtvd;
            r = lnv_d12_desc_pool_alloc_(d, &d->rtv_pool, &tmp_slot, &rtvs[i]);
            if (r != LNV_OK) return r;
            lnv_d12_fill_rtv_desc_(t, t->view_format, a->mip_level, a->array_layer, &rtvd);
            LNV_D12_COM(d->device, CreateRenderTargetView, t->resource, &rtvd, rtvs[i]);
            if (lnv_d12_defer_desc_(d, frame, false, tmp_slot) != LNV_OK) {
                lnv_d12_desc_pool_free_(&d->rtv_pool, tmp_slot);
                return lnv_context_fail(d->ctx, LNV_ERR_OUT_OF_MEMORY, "D3D12: out of memory");
            }
        }
    }

    if (c->u.begin_pass.depth != NULL) {
        const LnvGpuPassDepthAttachment *da = c->u.begin_pass.depth;
        LnvD12Texture_ *dt = LNV_D12_PTR(LnvD12Texture_, da->texture);
        if (dt->needs_rt_ds_init) {
            bool clearing_all = da->depth_load == LNV_GPU_LOAD_CLEAR &&
                                (!lnv_gpu_format_has_stencil_(dt->format) || da->stencil_load == LNV_GPU_LOAD_CLEAR);
            if (!clearing_all) {
                LNV_D12_COM(d->cmd_list, DiscardResource, dt->resource, NULL);
            }
            dt->needs_rt_ds_init = false;
        }
        if (da->mip_level == 0u && da->array_layer == 0u && !da->depth_read_only && dt->dsv_slot != LNV_D12_DESC_NONE) {
            dsv = dt->dsv;
        } else {
            uint32_t tmp_slot = LNV_D12_DESC_NONE;
            D3D12_DEPTH_STENCIL_VIEW_DESC dsvd;
            r = lnv_d12_desc_pool_alloc_(d, &d->dsv_pool, &tmp_slot, &dsv);
            if (r != LNV_OK) return r;
            lnv_d12_fill_dsv_desc_(dt, da->mip_level, da->array_layer, da->depth_read_only, &dsvd);
            LNV_D12_COM(d->device, CreateDepthStencilView, dt->resource, &dsvd, dsv);
            if (lnv_d12_defer_desc_(d, frame, true, tmp_slot) != LNV_OK) {
                lnv_d12_desc_pool_free_(&d->dsv_pool, tmp_slot);
                return lnv_context_fail(d->ctx, LNV_ERR_OUT_OF_MEMORY, "D3D12: out of memory");
            }
        }
        has_dsv = true;
    }

    LNV_D12_COM(d->cmd_list, OMSetRenderTargets, c->u.begin_pass.count, c->u.begin_pass.count > 0u ? rtvs : NULL, FALSE,
                has_dsv ? &dsv : NULL);

    for (i = 0u; i < c->u.begin_pass.count; ++i) {
        const LnvGpuPassAttachment *a = &c->u.begin_pass.attachments[i];
        if (a->load == LNV_GPU_LOAD_CLEAR) {
            LNV_D12_COM(d->cmd_list, ClearRenderTargetView, rtvs[i], a->clear, 0u, NULL);
        }
    }
    if (has_dsv) {
        const LnvGpuPassDepthAttachment *da = c->u.begin_pass.depth;
        D3D12_CLEAR_FLAGS flags = (D3D12_CLEAR_FLAGS)0;
        if (!da->depth_read_only) {
            if (da->depth_load == LNV_GPU_LOAD_CLEAR) flags |= D3D12_CLEAR_FLAG_DEPTH;
            if (lnv_gpu_format_has_stencil_(da->format) && da->stencil_load == LNV_GPU_LOAD_CLEAR) {
                flags |= D3D12_CLEAR_FLAG_STENCIL;
            }
        }
        if (flags != (D3D12_CLEAR_FLAGS)0) {
            LNV_D12_COM(d->cmd_list, ClearDepthStencilView, dsv, flags, da->clear_depth, (UINT8)da->clear_stencil, 0u,
                        NULL);
        }
    }

    vp.TopLeftX = 0.0f;
    vp.TopLeftY = 0.0f;
    vp.Width = (FLOAT)c->u.begin_pass.width;
    vp.Height = (FLOAT)c->u.begin_pass.height;
    vp.MinDepth = 0.0f;
    vp.MaxDepth = 1.0f;
    LNV_D12_COM(d->cmd_list, RSSetViewports, 1u, &vp);
    sc.left = 0;
    sc.top = 0;
    sc.right = (LONG)c->u.begin_pass.width;
    sc.bottom = (LONG)c->u.begin_pass.height;
    LNV_D12_COM(d->cmd_list, RSSetScissorRects, 1u, &sc);
    return LNV_OK;
}

static LnvResult lnv_d12_execute(void *self, uint64_t frame, const LnvGpuCmd *cmds, size_t count)
{
    LnvD12_ *d = lnv_d12_(self);
    size_t i;
    LnvResult r;

    d->current_frame = frame;
    r = lnv_d12_open_list_(d, frame);
    if (r != LNV_OK) return r;

    if (d->timing_need_begin_ts && d->timing_active_frame == frame && d->timing_heap != NULL && d->timing_count >= 2u) {
        uint32_t base = (uint32_t)(frame % LNV_GPU_MAX_FRAMES_IN_FLIGHT) * d->timing_count;
        LNV_D12_COM(d->cmd_list, EndQuery, d->timing_heap, D3D12_QUERY_TYPE_TIMESTAMP, base + 0u);
        d->timing_need_begin_ts = false;
    }

    lnv_d12_emit_inits_(d);

    for (i = 0u; i < count; ++i) {
        const LnvGpuCmd *c = &cmds[i];
        switch (c->type) {
        case LNV_GPU_CMD_BEGIN_PASS:
            r = lnv_d12_exec_begin_pass_(d, frame, c);
            if (r != LNV_OK) {
                (void)LNV_D12_COM0(d->cmd_list, Close);
                return r;
            }
            break;
        case LNV_GPU_CMD_END_PASS:
            break;
        case LNV_GPU_CMD_SET_VIEWPORT: {
            D3D12_VIEWPORT vp;
            vp.TopLeftX = c->u.viewport.x;
            vp.TopLeftY = c->u.viewport.y;
            vp.Width = c->u.viewport.width;
            vp.Height = c->u.viewport.height;
            vp.MinDepth = c->u.viewport.min_depth;
            vp.MaxDepth = c->u.viewport.max_depth;
            LNV_D12_COM(d->cmd_list, RSSetViewports, 1u, &vp);
            break;
        }
        case LNV_GPU_CMD_SET_SCISSOR: {
            D3D12_RECT sc;
            sc.left = (LONG)c->u.scissor.x;
            sc.top = (LONG)c->u.scissor.y;
            sc.right = (LONG)(c->u.scissor.x + c->u.scissor.width);
            sc.bottom = (LONG)(c->u.scissor.y + c->u.scissor.height);
            LNV_D12_COM(d->cmd_list, RSSetScissorRects, 1u, &sc);
            break;
        }
        case LNV_GPU_CMD_SET_STENCIL_REF:
            LNV_D12_COM(d->cmd_list, OMSetStencilRef, c->u.stencil_ref.reference);
            break;
        case LNV_GPU_CMD_COPY_BUFFER: {
            LnvD12Buffer_ *src = LNV_D12_PTR(LnvD12Buffer_, c->u.copy_buffer.src);
            LnvD12Buffer_ *dst = LNV_D12_PTR(LnvD12Buffer_, c->u.copy_buffer.dst);
            lnv_d12_transition_buffer_(d, src, D3D12_RESOURCE_STATE_COPY_SOURCE);
            lnv_d12_transition_buffer_(d, dst, D3D12_RESOURCE_STATE_COPY_DEST);
            lnv_d12_flush_barriers_(d);
            LNV_D12_COM(d->cmd_list, CopyBufferRegion, dst->resource, c->u.copy_buffer.dst_offset, src->resource,
                        c->u.copy_buffer.src_offset, c->u.copy_buffer.size);
            break;
        }
        case LNV_GPU_CMD_COPY_BUFFER_TO_TEXTURE: {
            LnvD12Buffer_ *src = LNV_D12_PTR(LnvD12Buffer_, c->u.copy_texture.buffer);
            LnvD12Texture_ *dst = LNV_D12_PTR(LnvD12Texture_, c->u.copy_texture.texture);
            D3D12_TEXTURE_COPY_LOCATION dst_loc, src_loc;
            lnv_d12_transition_buffer_(d, src, D3D12_RESOURCE_STATE_COPY_SOURCE);
            lnv_d12_transition_tex_all_planes_(d, dst, c->u.copy_texture.region.mip,
                                               c->u.copy_texture.region.layer, D3D12_RESOURCE_STATE_COPY_DEST);
            lnv_d12_flush_barriers_(d);
            memset(&dst_loc, 0, sizeof(dst_loc));
            dst_loc.pResource = dst->resource;
            dst_loc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
            dst_loc.SubresourceIndex =
                lnv_d12_subresource_(dst, c->u.copy_texture.region.mip, c->u.copy_texture.region.layer, 0u);
            memset(&src_loc, 0, sizeof(src_loc));
            src_loc.pResource = src->resource;
            src_loc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
            src_loc.PlacedFootprint.Offset = c->u.copy_texture.buffer_offset;
            src_loc.PlacedFootprint.Footprint.Format = lnv_d12_copy_format_(c->u.copy_texture.format);
            src_loc.PlacedFootprint.Footprint.Width = c->u.copy_texture.region.width;
            src_loc.PlacedFootprint.Footprint.Height = c->u.copy_texture.region.height;
            src_loc.PlacedFootprint.Footprint.Depth = 1u;
            src_loc.PlacedFootprint.Footprint.RowPitch = c->u.copy_texture.row_pitch;
            LNV_D12_COM(d->cmd_list, CopyTextureRegion, &dst_loc, c->u.copy_texture.region.x,
                        c->u.copy_texture.region.y, 0u, &src_loc, NULL);
            dst->needs_rt_ds_init = false;
            break;
        }
        case LNV_GPU_CMD_COPY_TEXTURE_TO_BUFFER: {
            LnvD12Texture_ *src = LNV_D12_PTR(LnvD12Texture_, c->u.copy_texture.texture);
            LnvD12Buffer_ *dst = LNV_D12_PTR(LnvD12Buffer_, c->u.copy_texture.buffer);
            D3D12_TEXTURE_COPY_LOCATION dst_loc, src_loc;
            D3D12_BOX box;
            lnv_d12_transition_tex_all_planes_(d, src, c->u.copy_texture.region.mip,
                                               c->u.copy_texture.region.layer, D3D12_RESOURCE_STATE_COPY_SOURCE);
            lnv_d12_transition_buffer_(d, dst, D3D12_RESOURCE_STATE_COPY_DEST);
            lnv_d12_flush_barriers_(d);
            memset(&dst_loc, 0, sizeof(dst_loc));
            dst_loc.pResource = dst->resource;
            dst_loc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
            dst_loc.PlacedFootprint.Offset = c->u.copy_texture.buffer_offset;
            dst_loc.PlacedFootprint.Footprint.Format = lnv_d12_copy_format_(c->u.copy_texture.format);
            dst_loc.PlacedFootprint.Footprint.Width = c->u.copy_texture.region.width;
            dst_loc.PlacedFootprint.Footprint.Height = c->u.copy_texture.region.height;
            dst_loc.PlacedFootprint.Footprint.Depth = 1u;
            dst_loc.PlacedFootprint.Footprint.RowPitch = c->u.copy_texture.row_pitch;
            memset(&src_loc, 0, sizeof(src_loc));
            src_loc.pResource = src->resource;
            src_loc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
            src_loc.SubresourceIndex =
                lnv_d12_subresource_(src, c->u.copy_texture.region.mip, c->u.copy_texture.region.layer, 0u);
            box.left = c->u.copy_texture.region.x;
            box.top = c->u.copy_texture.region.y;
            box.front = 0u;
            box.right = c->u.copy_texture.region.x + c->u.copy_texture.region.width;
            box.bottom = c->u.copy_texture.region.y + c->u.copy_texture.region.height;
            box.back = 1u;
            LNV_D12_COM(d->cmd_list, CopyTextureRegion, &dst_loc, 0u, 0u, 0u, &src_loc, &box);
            break;
        }
        case LNV_GPU_CMD_COPY_TEXTURE: {
            const LnvGpuCopyTexture *ct = c->u.copy_tex_to_tex;
            LnvD12Texture_ *src = LNV_D12_PTR(LnvD12Texture_, ct->src);
            LnvD12Texture_ *dst = LNV_D12_PTR(LnvD12Texture_, ct->dst);
            D3D12_TEXTURE_COPY_LOCATION dst_loc, src_loc;
            D3D12_BOX box;
            lnv_d12_transition_tex_all_planes_(d, src, ct->src_region.mip, ct->src_region.layer,
                                               D3D12_RESOURCE_STATE_COPY_SOURCE);
            lnv_d12_transition_tex_all_planes_(d, dst, ct->dst_region.mip, ct->dst_region.layer,
                                               D3D12_RESOURCE_STATE_COPY_DEST);
            lnv_d12_flush_barriers_(d);
            memset(&dst_loc, 0, sizeof(dst_loc));
            dst_loc.pResource = dst->resource;
            dst_loc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
            dst_loc.SubresourceIndex = lnv_d12_subresource_(dst, ct->dst_region.mip, ct->dst_region.layer, 0u);
            memset(&src_loc, 0, sizeof(src_loc));
            src_loc.pResource = src->resource;
            src_loc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
            src_loc.SubresourceIndex = lnv_d12_subresource_(src, ct->src_region.mip, ct->src_region.layer, 0u);
            box.left = ct->src_region.x;
            box.top = ct->src_region.y;
            box.front = 0u;
            box.right = ct->src_region.x + ct->src_region.width;
            box.bottom = ct->src_region.y + ct->src_region.height;
            box.back = 1u;
            LNV_D12_COM(d->cmd_list, CopyTextureRegion, &dst_loc, ct->dst_region.x, ct->dst_region.y, 0u, &src_loc, &box);
            dst->needs_rt_ds_init = false;
            break;
        }
        case LNV_GPU_CMD_TIMESTAMP:
            if (d->timing_heap != NULL && c->u.timestamp.index < d->timing_count) {
                uint32_t base = (uint32_t)(frame % LNV_GPU_MAX_FRAMES_IN_FLIGHT) * d->timing_count;
                LNV_D12_COM(d->cmd_list, EndQuery, d->timing_heap, D3D12_QUERY_TYPE_TIMESTAMP,
                            base + c->u.timestamp.index);
            }
            break;
        default:
            (void)LNV_D12_COM0(d->cmd_list, Close);
            return lnv_context_fail(d->ctx, LNV_ERR_NOT_IMPLEMENTED,
                                    "D3D12: command %u is implemented in T6-GPU-02 Part 3/4", (unsigned)c->type);
        }
    }

    r = lnv_d12_submit_list_(d);
    if (r == LNV_OK) {
        lnv_d12_commit_inits_(d, frame);
    }
    return r;
}

static LnvResult lnv_d12_end_frame(void *self, uint64_t frame)
{
    LnvD12_ *d = lnv_d12_(self);
    HRESULT hr;
    d->current_frame = frame;
    hr = LNV_D12_COM(d->queue, Signal, d->frame_fence, frame);
    if (FAILED(hr)) return lnv_d12_result_(d, hr, "ID3D12CommandQueue::Signal");
    if (frame > d->signaled_frame) d->signaled_frame = frame;
    (void)lnv_d12_completed_frame(d);
    if (lnv_d12_removed_(d)) return lnv_context_fail(d->ctx, LNV_ERR_DEVICE_LOST, "D3D12: the device was removed");
    return LNV_OK;
}

/* ==== Swapchains (IDXGISwapChain3, Flip-Discard + Waitable + Tearing) ======================= */

static void lnv_d12_swapchain_release_backs_(LnvD12_ *d, LnvD12Swapchain_ *s)
{
    uint32_t i;
    for (i = 0u; i < s->buffer_count; ++i) {
        LnvD12Texture_ *b = &s->backs[i];
        if (b->rtv_slot != LNV_D12_DESC_NONE) {
            lnv_d12_desc_pool_free_(&d->rtv_pool, b->rtv_slot);
            b->rtv_slot = LNV_D12_DESC_NONE;
        }
        LNV_D12_RELEASE(b->resource);
    }
}

static LnvResult lnv_d12_swapchain_bind_backs_(LnvD12_ *d, LnvD12Swapchain_ *s)
{
    uint32_t i;
    for (i = 0u; i < s->buffer_count; ++i) {
        LnvD12Texture_ *b = &s->backs[i];
        D3D12_RENDER_TARGET_VIEW_DESC rtvd;
        HRESULT hr;
        LnvResult r;
        memset(b, 0, sizeof(*b));
        b->rtv_slot = LNV_D12_DESC_NONE;
        b->dsv_slot = LNV_D12_DESC_NONE;
        b->format = s->format;
        b->view_format = s->view_format;
        b->dimension = LNV_GPU_TEXTURE_DIMENSION_2D;
        b->usage = LNV_GPU_TEXTURE_RENDER_TARGET;
        b->width = s->width;
        b->height = s->height;
        b->mips = 1u;
        b->layers = 1u;
        b->sample_count = 1u;
        b->plane_count = 1u;
        b->subresource_count = 1u;
        b->inline_state = D3D12_RESOURCE_STATE_PRESENT;
        b->states = &b->inline_state;
        b->is_swapchain = true;

        hr = LNV_D12_COM(s->swapchain, GetBuffer, i, LNV_D12_REF(IID_ID3D12Resource), (void **)&b->resource);
        if (FAILED(hr) || b->resource == NULL) {
            lnv_d12_swapchain_release_backs_(d, s);
            return lnv_d12_result_(d, FAILED(hr) ? hr : E_FAIL, "IDXGISwapChain3::GetBuffer");
        }
        r = lnv_d12_desc_pool_alloc_(d, &d->rtv_pool, &b->rtv_slot, &b->rtv);
        if (r != LNV_OK) {
            lnv_d12_swapchain_release_backs_(d, s);
            return r;
        }
        memset(&rtvd, 0, sizeof(rtvd));
        rtvd.Format = s->view_format;
        rtvd.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
        LNV_D12_COM(d->device, CreateRenderTargetView, b->resource, &rtvd, b->rtv);
    }
    return LNV_OK;
}

static LnvResult lnv_d12_swapchain_create(void *self, const LnvGpuSwapchainDesc *desc, LnvGpuNative *out,
                                          LnvGpuFormat *out_format)
{
    LnvD12_ *d = lnv_d12_(self);
    LnvD12Swapchain_ *s;
    DXGI_SWAP_CHAIN_DESC1 sd;
    IDXGISwapChain1 *sc1 = NULL;
    LnvGpuFormat chosen = desc->format != LNV_GPU_FORMAT_UNDEFINED ? desc->format : LNV_GPU_FORMAT_BGRA8_UNORM;
    HWND hwnd;
    HRESULT hr;
    LnvResult r;

    if (desc->surface.kind != LNV_NATIVE_SURFACE_WIN32) {
        return lnv_context_fail(d->ctx, LNV_ERR_UNSUPPORTED, "D3D12: swapchains need a win32 surface, not %s",
                                lnv_native_surface_kind_name(desc->surface.kind));
    }
    if (d->factory == NULL || d->queue == NULL) {
        return lnv_context_fail(d->ctx, LNV_ERR_UNSUPPORTED, "D3D12: no DXGI factory or command queue");
    }
    hwnd = (HWND)desc->surface.window;
    s = (LnvD12Swapchain_ *)lnv_alloc(d->allocator, sizeof(LnvD12Swapchain_), LNV_ALIGNOF(LnvD12Swapchain_));
    if (s == NULL) return lnv_context_fail(d->ctx, LNV_ERR_OUT_OF_MEMORY, "D3D12: out of memory");
    memset(s, 0, sizeof(*s));
    for (s->buffer_count = 0u; s->buffer_count < LNV_D12_SWAPCHAIN_BUFFERS; ++s->buffer_count) {
        s->backs[s->buffer_count].rtv_slot = LNV_D12_DESC_NONE;
        s->backs[s->buffer_count].dsv_slot = LNV_D12_DESC_NONE;
    }
    s->buffer_count = LNV_D12_SWAPCHAIN_BUFFERS;
    s->format = chosen;
    s->view_format = lnv_d12_format_(chosen);
    s->storage_format = chosen == LNV_GPU_FORMAT_BGRA8_UNORM_SRGB ? DXGI_FORMAT_B8G8R8A8_UNORM
                      : chosen == LNV_GPU_FORMAT_RGBA8_UNORM_SRGB ? DXGI_FORMAT_R8G8B8A8_UNORM
                                                                  : s->view_format;
    s->mode = desc->present_mode;
    s->flags = DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;
    if (d->tearing) s->flags |= DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING;
    s->width = desc->width;
    s->height = desc->height;

    memset(&sd, 0, sizeof(sd));
    sd.Width = desc->width;
    sd.Height = desc->height;
    sd.Format = s->storage_format;
    sd.SampleDesc.Count = 1u;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.BufferCount = s->buffer_count;
    sd.Scaling = DXGI_SCALING_STRETCH;
    sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    sd.AlphaMode = DXGI_ALPHA_MODE_UNSPECIFIED;
    sd.Flags = s->flags;

    /* D3D12 CreateSwapChainForHwnd takes the direct command queue, not the device. */
    hr = LNV_D12_COM(d->factory, CreateSwapChainForHwnd, (IUnknown *)d->queue, hwnd, &sd, NULL, NULL, &sc1);
    if (FAILED(hr) || sc1 == NULL) {
        lnv_free(d->allocator, s, sizeof(LnvD12Swapchain_), LNV_ALIGNOF(LnvD12Swapchain_));
        return lnv_d12_result_(d, FAILED(hr) ? hr : E_FAIL, "CreateSwapChainForHwnd");
    }
    (void)LNV_D12_COM(d->factory, MakeWindowAssociation, hwnd, DXGI_MWA_NO_ALT_ENTER);
    hr = LNV_D12_COM(sc1, QueryInterface, LNV_D12_REF(IID_IDXGISwapChain3), (void **)&s->swapchain);
    LNV_D12_RELEASE(sc1);
    if (FAILED(hr) || s->swapchain == NULL) {
        lnv_free(d->allocator, s, sizeof(LnvD12Swapchain_), LNV_ALIGNOF(LnvD12Swapchain_));
        return lnv_d12_result_(d, FAILED(hr) ? hr : E_FAIL, "QueryInterface(IDXGISwapChain3)");
    }
    (void)LNV_D12_COM(s->swapchain, SetMaximumFrameLatency, 1u);
    s->waitable = LNV_D12_COM0(s->swapchain, GetFrameLatencyWaitableObject);

    r = lnv_d12_swapchain_bind_backs_(d, s);
    if (r != LNV_OK) {
        LNV_D12_RELEASE(s->swapchain);
        if (s->waitable != NULL) (void)CloseHandle(s->waitable);
        lnv_free(d->allocator, s, sizeof(LnvD12Swapchain_), LNV_ALIGNOF(LnvD12Swapchain_));
        return r;
    }

    *out = LNV_D12_NATIVE(s);
    if (out_format != NULL) *out_format = chosen;
    return LNV_OK;
}

static void lnv_d12_swapchain_destroy(void *self, LnvGpuNative n)
{
    LnvD12_ *d = lnv_d12_(self);
    LnvD12Swapchain_ *s = LNV_D12_PTR(LnvD12Swapchain_, n);
    if (s == NULL) return;
    (void)lnv_d12_wait_idle_(d);
    lnv_d12_swapchain_release_backs_(d, s);
    LNV_D12_RELEASE(s->swapchain);
    if (s->waitable != NULL) {
        (void)CloseHandle(s->waitable);
        s->waitable = NULL;
    }
    lnv_free(d->allocator, s, sizeof(LnvD12Swapchain_), LNV_ALIGNOF(LnvD12Swapchain_));
}

static LnvResult lnv_d12_swapchain_resize(void *self, LnvGpuNative n, uint32_t width, uint32_t height)
{
    LnvD12_ *d = lnv_d12_(self);
    LnvD12Swapchain_ *s = LNV_D12_PTR(LnvD12Swapchain_, n);
    HRESULT hr;
    LnvResult r;
    if (width == 0u || height == 0u) {
        s->width = 0u;
        s->height = 0u;
        return LNV_OK;
    }
    r = lnv_d12_wait_idle_(d);
    if (r != LNV_OK) return r;
    lnv_d12_swapchain_release_backs_(d, s);
    hr = LNV_D12_COM(s->swapchain, ResizeBuffers, s->buffer_count, width, height, DXGI_FORMAT_UNKNOWN, s->flags);
    if (FAILED(hr)) return lnv_d12_result_(d, hr, "IDXGISwapChain3::ResizeBuffers");
    s->width = width;
    s->height = height;
    return lnv_d12_swapchain_bind_backs_(d, s);
}

static LnvResult lnv_d12_swapchain_wait(void *self, LnvGpuNative n, int64_t timeout_ns)
{
    LnvD12_ *d = lnv_d12_(self);
    LnvD12Swapchain_ *s = LNV_D12_PTR(LnvD12Swapchain_, n);
    DWORD ms, w;
    if (s->waitable == NULL || s->slot_ready) return LNV_OK;
    if (timeout_ns < 0) {
        ms = INFINITE;
    } else {
        uint64_t ns = (uint64_t)timeout_ns;
        uint64_t m = ns / 1000000ull + (ns % 1000000ull != 0u ? 1ull : 0ull);
        ms = m >= (uint64_t)INFINITE ? INFINITE - 1u : (DWORD)m;
    }
    w = WaitForSingleObjectEx(s->waitable, ms, TRUE);
    if (w == WAIT_OBJECT_0) {
        s->slot_ready = true;
        return LNV_OK;
    }
    if (w == WAIT_TIMEOUT || w == WAIT_IO_COMPLETION) return LNV_ERR_TIMEOUT;
    return lnv_d12_result_(d, HRESULT_FROM_WIN32(GetLastError()), "WaitForSingleObjectEx (frame-latency object)");
}

static LnvResult lnv_d12_swapchain_acquire(void *self, LnvGpuNative n, LnvGpuNative *out_texture, uint32_t *out_w,
                                           uint32_t *out_h)
{
    LnvD12_ *d = lnv_d12_(self);
    LnvD12Swapchain_ *s = LNV_D12_PTR(LnvD12Swapchain_, n);
    UINT idx;
    LNV_UNUSED(d);
    if (s->width == 0u || s->height == 0u) return LNV_ERR_BUSY;
    if (s->waitable != NULL && !s->slot_ready) (void)WaitForSingleObjectEx(s->waitable, 1000u, TRUE);
    s->slot_ready = false;
    idx = LNV_D12_COM0(s->swapchain, GetCurrentBackBufferIndex);
    if (idx >= s->buffer_count) idx = 0u;
    s->current_idx = idx;
    *out_texture = LNV_D12_NATIVE(&s->backs[idx]);
    *out_w = s->width;
    *out_h = s->height;
    return LNV_OK;
}

static LnvResult lnv_d12_swapchain_present(void *self, LnvGpuNative n)
{
    LnvD12_ *d = lnv_d12_(self);
    LnvD12Swapchain_ *s = LNV_D12_PTR(LnvD12Swapchain_, n);
    LnvD12Texture_ *back = &s->backs[s->current_idx];
    UINT sync = s->mode == LNV_GPU_PRESENT_FIFO ? 1u : 0u;
    UINT flags = (s->mode == LNV_GPU_PRESENT_IMMEDIATE && d->tearing) ? DXGI_PRESENT_ALLOW_TEARING : 0u;
    HRESULT hr;

    if (back->inline_state != D3D12_RESOURCE_STATE_PRESENT) {
        uint64_t frame = d->current_frame != 0u ? d->current_frame : (d->signaled_frame + 1u);
        LnvResult r = lnv_d12_open_list_(d, frame);
        if (r != LNV_OK) return r;
        lnv_d12_transition_tex_sub_(d, back, 0u, 0u, 0u, D3D12_RESOURCE_STATE_PRESENT);
        lnv_d12_flush_barriers_(d);
        r = lnv_d12_submit_list_(d);
        if (r != LNV_OK) return r;
    }
    hr = LNV_D12_COM(s->swapchain, Present, sync, flags);
    if (hr == DXGI_STATUS_OCCLUDED) return LNV_OK;
    return lnv_d12_result_(d, hr, "IDXGISwapChain3::Present");
}

/* ==== GPU timing (RFC-0005, ADR-0019 §4.4) ================================================== */

static void lnv_d12_timing_destroy(void *self)
{
    LnvD12_ *d = lnv_d12_(self);
    LNV_D12_RELEASE(d->timing_heap);
    lnv_d12_ma_free_resource_(d->timing_rb_alloc, d->timing_rb);
    d->timing_rb_alloc = NULL;
    d->timing_rb = NULL;
    d->timing_count = 0u;
    d->timing_need_begin_ts = false;
    d->timing_active_frame = 0u;
}

static LnvResult lnv_d12_timing_create(void *self, uint32_t count)
{
    LnvD12_ *d = lnv_d12_(self);
    D3D12_QUERY_HEAP_DESC qd;
    D3D12_RESOURCE_DESC rd;
    size_t total_q = 0, total_bytes = 0;
    HRESULT hr;

    lnv_d12_timing_destroy(self);
    if (count == 0u) return LNV_OK;
    if (lnv_mul_overflow_size((size_t)LNV_GPU_MAX_FRAMES_IN_FLIGHT, (size_t)count, &total_q) ||
        lnv_mul_overflow_size(total_q, sizeof(uint64_t), &total_bytes) || total_q > (size_t)UINT32_MAX) {
        return lnv_context_fail(d->ctx, LNV_ERR_LIMIT_EXCEEDED, "D3D12: timing query heap size overflow");
    }

    memset(&qd, 0, sizeof(qd));
    qd.Type = D3D12_QUERY_HEAP_TYPE_TIMESTAMP;
    qd.Count = (UINT)total_q;
    hr = LNV_D12_COM(d->device, CreateQueryHeap, &qd, LNV_D12_REF(IID_ID3D12QueryHeap), (void **)&d->timing_heap);
    if (FAILED(hr) || d->timing_heap == NULL) {
        return lnv_d12_result_(d, FAILED(hr) ? hr : E_FAIL, "CreateQueryHeap (TIMESTAMP)");
    }

    memset(&rd, 0, sizeof(rd));
    rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    rd.Width = (UINT64)total_bytes;
    rd.Height = 1u;
    rd.DepthOrArraySize = 1u;
    rd.MipLevels = 1u;
    rd.Format = DXGI_FORMAT_UNKNOWN;
    rd.SampleDesc.Count = 1u;
    rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    hr = lnv_d12_ma_create_resource_(d->ma, D3D12_HEAP_TYPE_READBACK, &rd, D3D12_RESOURCE_STATE_COPY_DEST, NULL, false,
                                     &d->timing_rb_alloc, &d->timing_rb);
    if (FAILED(hr)) {
        lnv_d12_timing_destroy(self);
        return lnv_d12_result_(d, hr, "D3D12MA::CreateResource (timing readback)");
    }
    d->timing_count = count;
    return LNV_OK;
}

static LnvResult lnv_d12_timing_begin_frame(void *self, uint64_t frame)
{
    LnvD12_ *d = lnv_d12_(self);
    d->timing_active_frame = frame;
    d->timing_need_begin_ts = true;
    return LNV_OK;
}

static LnvResult lnv_d12_timing_end_frame(void *self, uint64_t frame)
{
    LnvD12_ *d = lnv_d12_(self);
    uint32_t base;
    LnvResult r;
    if (d->timing_heap == NULL || d->timing_rb == NULL || d->timing_count < 2u) return LNV_OK;
    base = (uint32_t)(frame % LNV_GPU_MAX_FRAMES_IN_FLIGHT) * d->timing_count;
    r = lnv_d12_open_list_(d, frame);
    if (r != LNV_OK) return r;
    if (d->timing_need_begin_ts && d->timing_active_frame == frame) {
        LNV_D12_COM(d->cmd_list, EndQuery, d->timing_heap, D3D12_QUERY_TYPE_TIMESTAMP, base + 0u);
        d->timing_need_begin_ts = false;
    }
    LNV_D12_COM(d->cmd_list, EndQuery, d->timing_heap, D3D12_QUERY_TYPE_TIMESTAMP, base + 1u);
    LNV_D12_COM(d->cmd_list, ResolveQueryData, d->timing_heap, D3D12_QUERY_TYPE_TIMESTAMP, base, d->timing_count,
                d->timing_rb, (UINT64)base * sizeof(uint64_t));
    return lnv_d12_submit_list_(d);
}

static LnvResult lnv_d12_timing_read(void *self, uint64_t frame, uint64_t *out_ns, uint32_t count, bool *out_valid)
{
    LnvD12_ *d = lnv_d12_(self);
    uint32_t base, i;
    D3D12_RANGE rr, wr = {0, 0};
    void *p = NULL;
    const uint64_t *raw;
    HRESULT hr;

    *out_valid = false;
    if (d->timing_rb == NULL || d->timestamp_freq == 0u || count == 0u || count > d->timing_count ||
        count > LNV_GPU_MAX_TIMESTAMPS) {
        return LNV_OK;
    }
    base = (uint32_t)(frame % LNV_GPU_MAX_FRAMES_IN_FLIGHT) * d->timing_count;
    rr.Begin = (SIZE_T)base * sizeof(uint64_t);
    rr.End = (SIZE_T)(base + count) * sizeof(uint64_t);
    hr = LNV_D12_COM(d->timing_rb, Map, 0u, &rr, &p);
    if (FAILED(hr) || p == NULL) return lnv_d12_result_(d, FAILED(hr) ? hr : E_FAIL, "Map (timing readback)");
    raw = (const uint64_t *)((const unsigned char *)p + rr.Begin);
    for (i = 0u; i < count; ++i) {
        uint64_t delta = raw[i] >= raw[0] ? (raw[i] - raw[0]) : 0u;
        uint64_t sec = delta / d->timestamp_freq;
        uint64_t rem = delta % d->timestamp_freq;
        out_ns[i] = sec * 1000000000ull + (uint64_t)((double)rem * 1e9 / (double)d->timestamp_freq + 0.5);
    }
    LNV_D12_COM(d->timing_rb, Unmap, 0u, &wr);
    *out_valid = true;
    return LNV_OK;
}

/* ==== Device lifecycle & adapter selection ================================================== */

static void lnv_d12_release_device_(LnvD12_ *d)
{
    uint32_t i;
    (void)lnv_d12_wait_idle_(d);
    lnv_d12_reclaim_internal_(d, UINT64_MAX);
    if (d->staging != NULL) {
        size_t bytes = 0;
        (void)lnv_mul_overflow_size(d->staging_cap, sizeof(LnvD12DeferredStaging_), &bytes);
        lnv_free(d->allocator, d->staging, bytes, LNV_ALIGNOF(LnvD12DeferredStaging_));
        d->staging = NULL;
    }
    d->staging_count = d->staging_cap = 0u;
    if (d->deferred_descs != NULL) {
        size_t bytes = 0;
        (void)lnv_mul_overflow_size(d->deferred_desc_cap, sizeof(LnvD12DeferredDesc_), &bytes);
        lnv_free(d->allocator, d->deferred_descs, bytes, LNV_ALIGNOF(LnvD12DeferredDesc_));
        d->deferred_descs = NULL;
    }
    d->deferred_desc_count = d->deferred_desc_cap = 0u;
    if (d->inits != NULL) {
        size_t bytes = 0;
        (void)lnv_mul_overflow_size(d->init_cap, sizeof(LnvD12InitItem_), &bytes);
        lnv_free(d->allocator, d->inits, bytes, LNV_ALIGNOF(LnvD12InitItem_));
        d->inits = NULL;
    }
    d->init_count = d->init_cap = 0u;

    lnv_d12_timing_destroy(d);
    lnv_d12_desc_pool_destroy_(d, &d->rtv_pool);
    lnv_d12_desc_pool_destroy_(d, &d->dsv_pool);

    lnv_d12_ma_destroy_(d->ma);
    d->ma = NULL;

    LNV_D12_RELEASE(d->cmd_list);
    for (i = 0u; i < LNV_GPU_MAX_FRAMES_IN_FLIGHT; ++i) {
        LNV_D12_RELEASE(d->frame_slots[i].cmd_alloc);
        d->frame_slots[i].frame = 0u;
    }
    /* Release fence, queue, and device BEFORE closing frame_fence_event (KI-065). */
    LNV_D12_RELEASE(d->frame_fence);
    LNV_D12_RELEASE(d->queue);
    LNV_D12_RELEASE(d->device);
    LNV_D12_RELEASE(d->adapter);
    LNV_D12_RELEASE(d->factory);
    if (d->frame_fence_event != NULL) {
        (void)CloseHandle(d->frame_fence_event);
        d->frame_fence_event = NULL;
    }
}

static void lnv_d12_destroy(void *self)
{
    LnvD12_ *d = lnv_d12_(self);
    HMODULE dll;
    const LnvAllocator *a;
    if (d == NULL) return;
    lnv_d12_release_device_(d);
    dll = d->d3d12_dll;
    a = d->allocator;
    lnv_free(a, d, sizeof(LnvD12_), LNV_ALIGNOF(LnvD12_));
    if (dll != NULL) (void)FreeLibrary(dll);
}

static HRESULT lnv_d12_try_adapter_(LnvD12_ *d, IDXGIAdapter1 *ad, ID3D12Device **out_dev)
{
    ID3D12Device *dev = NULL;
    D3D12_FEATURE_DATA_SHADER_MODEL sm;
    HRESULT hr;
    *out_dev = NULL;
    hr = d->pfn_create_device((IUnknown *)ad, D3D_FEATURE_LEVEL_12_0, LNV_D12_REF(IID_ID3D12Device), (void **)&dev);
    if (FAILED(hr) || dev == NULL) {
        hr = d->pfn_create_device((IUnknown *)ad, D3D_FEATURE_LEVEL_11_0, LNV_D12_REF(IID_ID3D12Device), (void **)&dev);
    }
    if (FAILED(hr) || dev == NULL) return FAILED(hr) ? hr : E_FAIL;

    /* ADR-0019 §2.2 (Revision 2): SM 6.0 is mandatory because shaderc emits SM 6.0 DXIL. */
    memset(&sm, 0, sizeof(sm));
    sm.HighestShaderModel = D3D_SHADER_MODEL_6_0;
    hr = LNV_D12_COM(dev, CheckFeatureSupport, D3D12_FEATURE_SHADER_MODEL, &sm, (UINT)sizeof(sm));
    if (FAILED(hr) || sm.HighestShaderModel < D3D_SHADER_MODEL_6_0) {
        LNV_D12_RELEASE(dev);
        return DXGI_ERROR_UNSUPPORTED;
    }
    *out_dev = dev;
    return S_OK;
}

static LnvResult lnv_d12_pick_device_(LnvD12_ *d)
{
    bool software = (d->create_flags & LNV_GPU_DEVICE_SOFTWARE) != 0u;
    bool req_hw = (d->create_flags & LNV_GPU_DEVICE_REQUIRE_HARDWARE) != 0u;
    bool low_power = (d->create_flags & LNV_GPU_DEVICE_PREFER_LOW_POWER) != 0u;
    IDXGIFactory6 *f6 = NULL;
    HRESULT hr = DXGI_ERROR_NOT_FOUND;

    if (!software) {
        if (SUCCEEDED(LNV_D12_COM(d->factory, QueryInterface, LNV_D12_REF(IID_IDXGIFactory6), (void **)&f6))) {
            DXGI_GPU_PREFERENCE pref =
                low_power ? DXGI_GPU_PREFERENCE_MINIMUM_POWER : DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE;
            UINT i;
            for (i = 0u;; ++i) {
                IDXGIAdapter1 *ad = NULL;
                DXGI_ADAPTER_DESC1 ad_desc;
                hr = LNV_D12_COM(f6, EnumAdapterByGpuPreference, i, pref, LNV_D12_REF(IID_IDXGIAdapter1), (void **)&ad);
                if (hr == DXGI_ERROR_NOT_FOUND || ad == NULL) break;
                memset(&ad_desc, 0, sizeof(ad_desc));
                (void)LNV_D12_COM(ad, GetDesc1, &ad_desc);
                if (lnv_d12_adapter_is_software_(&ad_desc)) {
                    LNV_D12_RELEASE(ad);
                    continue;
                }
                if (SUCCEEDED(lnv_d12_try_adapter_(d, ad, &d->device))) {
                    d->adapter = ad;
                    LNV_D12_RELEASE(f6);
                    return LNV_OK;
                }
                LNV_D12_RELEASE(ad);
            }
            LNV_D12_RELEASE(f6);
        } else {
            UINT i;
            for (i = 0u;; ++i) {
                IDXGIAdapter1 *ad = NULL;
                DXGI_ADAPTER_DESC1 ad_desc;
                hr = LNV_D12_COM(d->factory, EnumAdapters1, i, &ad);
                if (hr == DXGI_ERROR_NOT_FOUND || ad == NULL) break;
                memset(&ad_desc, 0, sizeof(ad_desc));
                (void)LNV_D12_COM(ad, GetDesc1, &ad_desc);
                if (lnv_d12_adapter_is_software_(&ad_desc)) {
                    LNV_D12_RELEASE(ad);
                    continue;
                }
                if (SUCCEEDED(lnv_d12_try_adapter_(d, ad, &d->device))) {
                    d->adapter = ad;
                    return LNV_OK;
                }
                LNV_D12_RELEASE(ad);
            }
        }
        if (req_hw) {
            return lnv_context_fail(d->ctx, LNV_ERR_UNSUPPORTED,
                                    "D3D12: no hardware adapter with Shader Model 6.0 is available");
        }
        LNV_LOG_WARNF(d->ctx, "gpu", "D3D12: no SM 6.0 hardware adapter available; falling back to WARP");
    }

    {
        IDXGIAdapter1 *warp = NULL;
        hr = LNV_D12_COM(d->factory, EnumWarpAdapter, LNV_D12_REF(IID_IDXGIAdapter1), (void **)&warp);
        if (FAILED(hr) || warp == NULL) {
            return lnv_d12_result_(d, FAILED(hr) ? hr : DXGI_ERROR_NOT_FOUND, "EnumWarpAdapter");
        }
        hr = lnv_d12_try_adapter_(d, warp, &d->device);
        if (FAILED(hr)) {
            LNV_D12_RELEASE(warp);
            return lnv_context_fail(d->ctx, LNV_ERR_UNSUPPORTED,
                                    "D3D12: WARP device creation or Shader Model 6.0 check failed (HRESULT 0x%08lX)",
                                    (unsigned long)hr);
        }
        d->adapter = warp;
    }
    return LNV_OK;
}

static LnvResult lnv_d12_open_device_(LnvD12_ *d)
{
    UINT dxgi_flags = 0u;
    D3D12_COMMAND_QUEUE_DESC qd;
    uint32_t i;
    HRESULT hr;
    LnvResult r;

    if ((d->create_flags & LNV_GPU_DEVICE_DEBUG) != 0u) {
        if (d->pfn_get_debug != NULL) {
            ID3D12Debug *dbg = NULL;
            if (SUCCEEDED(d->pfn_get_debug(LNV_D12_REF(IID_ID3D12Debug), (void **)&dbg)) && dbg != NULL) {
                LNV_D12_COM0(dbg, EnableDebugLayer);
                LNV_D12_RELEASE(dbg);
                dxgi_flags |= DXGI_CREATE_FACTORY_DEBUG;
            } else {
                LNV_LOG_WARNF(d->ctx, "gpu", "D3D12: debug layer requested but Graphics Tools is not installed");
            }
        }
    }

    hr = CreateDXGIFactory2(dxgi_flags, LNV_D12_REF(IID_IDXGIFactory4), (void **)&d->factory);
    if (FAILED(hr) && dxgi_flags != 0u) {
        hr = CreateDXGIFactory2(0u, LNV_D12_REF(IID_IDXGIFactory4), (void **)&d->factory);
    }
    if (FAILED(hr) || d->factory == NULL) {
        return lnv_d12_result_(d, FAILED(hr) ? hr : E_FAIL, "CreateDXGIFactory2");
    }

    r = lnv_d12_pick_device_(d);
    if (r != LNV_OK) return r;

    memset(&qd, 0, sizeof(qd));
    qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    qd.Priority = D3D12_COMMAND_QUEUE_PRIORITY_NORMAL;
    qd.Flags = D3D12_COMMAND_QUEUE_FLAG_NONE;
    hr = LNV_D12_COM(d->device, CreateCommandQueue, &qd, LNV_D12_REF(IID_ID3D12CommandQueue), (void **)&d->queue);
    if (FAILED(hr) || d->queue == NULL) {
        return lnv_d12_result_(d, FAILED(hr) ? hr : E_FAIL, "CreateCommandQueue");
    }

    hr = lnv_d12_ma_create_(d->device, (IDXGIAdapter *)d->adapter, d->allocator, &d->ma);
    if (FAILED(hr)) return lnv_d12_result_(d, hr, "D3D12MA::CreateAllocator");

    for (i = 0u; i < d->frames_in_flight; ++i) {
        hr = LNV_D12_COM(d->device, CreateCommandAllocator, D3D12_COMMAND_LIST_TYPE_DIRECT,
                         LNV_D12_REF(IID_ID3D12CommandAllocator), (void **)&d->frame_slots[i].cmd_alloc);
        if (FAILED(hr) || d->frame_slots[i].cmd_alloc == NULL) {
            return lnv_d12_result_(d, FAILED(hr) ? hr : E_FAIL, "CreateCommandAllocator");
        }
        d->frame_slots[i].frame = 0u;
    }

    hr = LNV_D12_COM(d->device, CreateCommandList, 0u, D3D12_COMMAND_LIST_TYPE_DIRECT, d->frame_slots[0].cmd_alloc, NULL,
                     LNV_D12_REF(IID_ID3D12GraphicsCommandList), (void **)&d->cmd_list);
    if (FAILED(hr) || d->cmd_list == NULL) {
        return lnv_d12_result_(d, FAILED(hr) ? hr : E_FAIL, "CreateCommandList");
    }
    (void)LNV_D12_COM0(d->cmd_list, Close);

    hr = LNV_D12_COM(d->device, CreateFence, d->completed, D3D12_FENCE_FLAG_NONE, LNV_D12_REF(IID_ID3D12Fence),
                     (void **)&d->frame_fence);
    if (FAILED(hr) || d->frame_fence == NULL) {
        return lnv_d12_result_(d, FAILED(hr) ? hr : E_FAIL, "CreateFence");
    }
    d->frame_fence_event = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (d->frame_fence_event == NULL) {
        return lnv_d12_result_(d, HRESULT_FROM_WIN32(GetLastError()), "CreateEventW");
    }

    lnv_d12_desc_pool_init_(&d->rtv_pool, d->device, D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 256u);
    lnv_d12_desc_pool_init_(&d->dsv_pool, d->device, D3D12_DESCRIPTOR_HEAP_TYPE_DSV, 64u);

    r = lnv_d12_query_caps_(d);
    if (r == LNV_OK && (d->create_flags & LNV_GPU_DEVICE_REQUIRE_HARDWARE) != 0u && d->caps.software) {
        return lnv_context_fail(d->ctx, LNV_ERR_UNSUPPORTED, "D3D12: only a software adapter is available");
    }
    return r;
}

static const LnvGpuBackendInterface lnv_d12_iface_ = {
    sizeof(LnvGpuBackendInterface),
    LNV_GPU_BACKEND_D3D12,
    "d3d12",
    lnv_d12_destroy,
    lnv_d12_caps,
    lnv_d12_buffer_create,
    lnv_d12_upload_buffer_create,
    lnv_d12_buffer_destroy,
    NULL, /* upload_flush: D3D12 UPLOAD heap is write-combined & coherent across ExecuteCommandLists */
    lnv_d12_buffer_read,
    lnv_d12_texture_create,
    lnv_d12_texture_destroy,
    lnv_d12_sampler_create,
    lnv_d12_sampler_destroy,
    lnv_d12_shader_create,
    lnv_d12_shader_destroy,
    lnv_d12_pipeline_create,
    lnv_d12_pipeline_destroy,
    lnv_d12_set_debug_name,
    lnv_d12_execute,
    lnv_d12_end_frame,
    lnv_d12_completed_frame,
    lnv_d12_wait_frame,
    lnv_d12_swapchain_create,
    lnv_d12_swapchain_destroy,
    lnv_d12_swapchain_resize,
    lnv_d12_swapchain_acquire,
    lnv_d12_swapchain_present,
    NULL, /* device_release: implemented in T6-GPU-02 Part 4 */
    NULL, /* device_recreate: implemented in T6-GPU-02 Part 4 */
    lnv_d12_swapchain_wait,
    lnv_d12_timing_create,
    lnv_d12_timing_destroy,
    lnv_d12_timing_begin_frame,
    lnv_d12_timing_end_frame,
    lnv_d12_timing_read,
    lnv_d12_format_features,
    NULL, /* compute_pipeline_create: implemented in T6-GPU-02 Part 4 */
    NULL, /* compute_pipeline_destroy: implemented in T6-GPU-02 Part 4 */
};

LnvResult lnv_gpu_d3d12_backend_create_(LnvContext *ctx, const LnvGpuDeviceDesc *desc,
                                        const struct LnvGpuD3D12Import *import,
                                        const LnvGpuBackendInterface **out_iface, void **out_self)
{
    const LnvAllocator *a = lnv_context_allocator(ctx);
    LnvD12_ *d;
    LnvResult r;
    if (import != NULL) {
        return lnv_context_fail(ctx, LNV_ERR_NOT_IMPLEMENTED,
                                "D3D12: host device embedding is implemented in T6-GPU-02 Part 4");
    }
    d = (LnvD12_ *)lnv_alloc(a, sizeof(LnvD12_), LNV_ALIGNOF(LnvD12_));
    if (d == NULL) return lnv_context_fail(ctx, LNV_ERR_OUT_OF_MEMORY, "D3D12: out of memory");
    memset(d, 0, sizeof(*d));
    d->ctx = ctx;
    d->allocator = a;
    d->create_flags = desc != NULL ? desc->flags : 0u;
    d->frames_in_flight = (desc != NULL && desc->frames_in_flight != 0u) ? desc->frames_in_flight : 2u;
    if (d->frames_in_flight > LNV_GPU_MAX_FRAMES_IN_FLIGHT) d->frames_in_flight = LNV_GPU_MAX_FRAMES_IN_FLIGHT;

    /* ADR-0019 §2.1: load d3d12.dll dynamically from System32 (anti-hijack, zero Agility SDK). */
    d->d3d12_dll = LoadLibraryExW(L"d3d12.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (d->d3d12_dll == NULL) {
        lnv_free(a, d, sizeof(LnvD12_), LNV_ALIGNOF(LnvD12_));
        return lnv_context_fail(ctx, LNV_ERR_UNSUPPORTED, "D3D12: d3d12.dll is not available on this system");
    }
    d->pfn_create_device = (LnvD12PfnCreateDevice_)(void *)GetProcAddress(d->d3d12_dll, "D3D12CreateDevice");
    d->pfn_serialize_rs = (LnvD12PfnSerializeRootSig_)(void *)GetProcAddress(d->d3d12_dll, "D3D12SerializeRootSignature");
    d->pfn_get_debug = (LnvD12PfnGetDebugInterface_)(void *)GetProcAddress(d->d3d12_dll, "D3D12GetDebugInterface");
    if (d->pfn_create_device == NULL || d->pfn_serialize_rs == NULL) {
        lnv_d12_destroy(d);
        return lnv_context_fail(ctx, LNV_ERR_UNSUPPORTED, "D3D12: required entry points missing from d3d12.dll");
    }

    r = lnv_d12_open_device_(d);
    if (r != LNV_OK) {
        lnv_d12_destroy(d);
        return r;
    }
    *out_iface = &lnv_d12_iface_;
    *out_self = d;
    return LNV_OK;
}
