/* C++17 compile & runtime smoke check for cgltf 1.15 (all platforms) and D3D12 Memory Allocator
 * 3.3.1 (Windows, ADR-0019, T6-DEP-01).
 * SPDX-License-Identifier: MIT */
#include "lunivect/core/alloc.h"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

#if defined(__clang__)
#  pragma clang diagnostic push
#  pragma clang diagnostic ignored "-Weverything"
#elif defined(__GNUC__)
#  pragma GCC diagnostic push
#  pragma GCC diagnostic ignored "-Wconversion"
#  pragma GCC diagnostic ignored "-Wshadow"
#  pragma GCC diagnostic ignored "-Wunused-parameter"
#elif defined(_MSC_VER)
#  pragma warning(push, 0)
#endif
#include <cgltf.h>
#if defined(LNV_DEPS_HAS_D3D12MA)
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <D3D12MemAlloc.h>
#endif
#if defined(__clang__)
#  pragma clang diagnostic pop
#elif defined(__GNUC__)
#  pragma GCC diagnostic pop
#elif defined(_MSC_VER)
#  pragma warning(pop)
#endif

#if defined(LNV_DEPS_HAS_D3D12MA)
struct D3d12MaAllocHdr_ {
    size_t total_size;
    size_t align;
    size_t magic;
};

static void *d3d12ma_alloc_cb_(size_t size, size_t alignment, void *pPrivateData)
{
    const LnvAllocator *alloc = static_cast<const LnvAllocator *>(pPrivateData);
    size_t a = alignment < 16u ? 16u : alignment;
    size_t hdr_sz = (sizeof(D3d12MaAllocHdr_) + a - 1u) & ~(a - 1u);
    size_t req = size == 0u ? 1u : size;
    if (req > SIZE_MAX - hdr_sz) return nullptr;
    size_t total = hdr_sz + req;
    unsigned char *raw = static_cast<unsigned char *>(lnv_alloc(alloc, total, a));
    if (raw == nullptr) return nullptr;
    D3d12MaAllocHdr_ *hdr = reinterpret_cast<D3d12MaAllocHdr_ *>(raw + hdr_sz - sizeof(D3d12MaAllocHdr_));
    hdr->total_size = total;
    hdr->align = a;
    hdr->magic = 0x4431324Du;
    return raw + hdr_sz;
}

static void d3d12ma_free_cb_(void *pMemory, void *pPrivateData)
{
    const LnvAllocator *alloc = static_cast<const LnvAllocator *>(pPrivateData);
    if (pMemory == nullptr) return;
    unsigned char *user = static_cast<unsigned char *>(pMemory);
    D3d12MaAllocHdr_ *hdr = reinterpret_cast<D3d12MaAllocHdr_ *>(user - sizeof(D3d12MaAllocHdr_));
    if (hdr->magic != 0x4431324Du) return;
    size_t a = hdr->align;
    size_t total = hdr->total_size;
    size_t hdr_sz = (sizeof(D3d12MaAllocHdr_) + a - 1u) & ~(a - 1u);
    hdr->magic = 0u;
    lnv_free(alloc, user - hdr_sz, total, a);
}

static int test_d3d12ma_smoke_()
{
    /* Load d3d12.dll strictly from System32 (ADR-0019 §2.1 / KI-066). */
    HMODULE d3d12_mod = LoadLibraryExW(L"d3d12.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (d3d12_mod == nullptr) {
        std::printf("deps.3d: d3d12.dll unavailable; D3D12MA link verified only\n");
        return 0;
    }
    PFN_D3D12_CREATE_DEVICE pfn_create =
        reinterpret_cast<PFN_D3D12_CREATE_DEVICE>(GetProcAddress(d3d12_mod, "D3D12CreateDevice"));
    if (pfn_create == nullptr) {
        FreeLibrary(d3d12_mod);
        std::printf("deps.3d: D3D12CreateDevice missing\n");
        return 1;
    }

    IDXGIFactory4 *factory = nullptr;
    IDXGIAdapter *warp = nullptr;
    ID3D12Device *device = nullptr;
    if (FAILED(CreateDXGIFactory1(IID_IDXGIFactory4, reinterpret_cast<void **>(&factory))) || factory == nullptr) {
        FreeLibrary(d3d12_mod);
        std::printf("deps.3d: CreateDXGIFactory1 failed\n");
        return 1;
    }
    HRESULT hr = factory->EnumWarpAdapter(IID_IDXGIAdapter, reinterpret_cast<void **>(&warp));
    if (FAILED(hr) || warp == nullptr) {
        factory->Release();
        FreeLibrary(d3d12_mod);
        std::printf("deps.3d: WARP adapter unavailable; D3D12MA link verified only\n");
        return 0;
    }
    hr = pfn_create(warp, D3D_FEATURE_LEVEL_11_0, IID_ID3D12Device, reinterpret_cast<void **>(&device));
    if (FAILED(hr) || device == nullptr) {
        warp->Release();
        factory->Release();
        FreeLibrary(d3d12_mod);
        std::printf("deps.3d: D3D12CreateDevice(WARP) failed (0x%08lX); skipping runtime alloc\n",
                    static_cast<unsigned long>(hr));
        return 0;
    }

    LnvTrackingAllocator ta;
    LnvAllocStats st;
    if (lnv_tracking_allocator_init(&ta, nullptr) != LNV_OK) {
        device->Release();
        warp->Release();
        factory->Release();
        FreeLibrary(d3d12_mod);
        return 1;
    }

    D3D12MA::ALLOCATION_CALLBACKS cbs{};
    cbs.pAllocate = d3d12ma_alloc_cb_;
    cbs.pFree = d3d12ma_free_cb_;
    cbs.pPrivateData = &ta.iface;

    D3D12MA::ALLOCATOR_DESC adesc{};
    adesc.Flags = D3D12MA::ALLOCATOR_FLAG_NONE;
    adesc.pDevice = device;
    adesc.pAdapter = warp;
    adesc.pAllocationCallbacks = &cbs;

    D3D12MA::Allocator *allocator = nullptr;
    hr = D3D12MA::CreateAllocator(&adesc, &allocator);
    if (FAILED(hr) || allocator == nullptr) {
        std::printf("deps.3d: D3D12MA::CreateAllocator failed (0x%08lX)\n", static_cast<unsigned long>(hr));
        lnv_tracking_allocator_destroy(&ta);
        device->Release();
        warp->Release();
        factory->Release();
        FreeLibrary(d3d12_mod);
        return 1;
    }

    D3D12MA::ALLOCATION_DESC ralloc{};
    ralloc.HeapType = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC rdesc{};
    rdesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    rdesc.Alignment = 0;
    rdesc.Width = 65536;
    rdesc.Height = 1;
    rdesc.DepthOrArraySize = 1;
    rdesc.MipLevels = 1;
    rdesc.Format = DXGI_FORMAT_UNKNOWN;
    rdesc.SampleDesc.Count = 1;
    rdesc.SampleDesc.Quality = 0;
    rdesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    rdesc.Flags = D3D12_RESOURCE_FLAG_NONE;

    D3D12MA::Allocation *allocation = nullptr;
    ID3D12Resource *resource = nullptr;
    hr = allocator->CreateResource(&ralloc, &rdesc, D3D12_RESOURCE_STATE_COMMON, nullptr, &allocation,
                                   IID_ID3D12Resource, reinterpret_cast<void **>(&resource));
    if (FAILED(hr) || allocation == nullptr || resource == nullptr) {
        std::printf("deps.3d: D3D12MA::CreateResource failed (0x%08lX)\n", static_cast<unsigned long>(hr));
        allocator->Release();
        lnv_tracking_allocator_destroy(&ta);
        device->Release();
        warp->Release();
        factory->Release();
        FreeLibrary(d3d12_mod);
        return 1;
    }

    resource->Release();
    allocation->Release();
    allocator->Release();

    lnv_tracking_allocator_stats(&ta, &st);
    lnv_tracking_allocator_destroy(&ta);
    device->Release();
    warp->Release();
    factory->Release();
    FreeLibrary(d3d12_mod);

    if (st.live_bytes != 0u || st.total_count == 0u) {
        std::printf("deps.3d: D3D12MA tracking allocator mismatch (live=%llu, total=%llu)\n",
                    static_cast<unsigned long long>(st.live_bytes),
                    static_cast<unsigned long long>(st.total_count));
        return 1;
    }
    std::printf("deps.3d: D3D12MA 3.3.1 ok (WARP alloc+free, total_allocs=%llu, live_bytes=0)\n",
                static_cast<unsigned long long>(st.total_count));
    return 0;
}
#endif

extern "C" int lnv_test_3d_deps_cpp_smoke(void)
{
    cgltf_options opts{};
    if (opts.type != cgltf_file_type_invalid) return 1;
    std::printf("deps.3d: cgltf C++17 header ok\n");
#if defined(LNV_DEPS_HAS_D3D12MA)
    return test_d3d12ma_smoke_();
#else
    return 0;
#endif
}
