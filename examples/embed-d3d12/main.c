/*
 * embed-d3d12 - Lunivect inside a program that already has its own Direct3D 12 device (Embedded
 * mode, 05-context-and-embedding §4.1 and ADR-0019 §6). Only Core and GPU are linked: no Platform,
 * no App.
 * SPDX-License-Identifier: MIT
 *
 * The host owns everything D3D12: factory, adapter, device, command queue, command allocator,
 * graphics command list, fence, render target texture, and submission. Each frame it clears its
 * texture, lets Lunivect record a spinning quad into the host's own command list
 * (lnv_gpu_d3d12_set_command_list), reads the texture back, submits, waits, reports completion
 * (lnv_gpu_frame_completed), and checks:
 *   - the quad is present (centre pixel differs from the host's clear colour),
 *   - the host's clear survived around it (corner pixels keep the host's colour).
 * Renders offscreen so it runs on headless CI machines with --software (WARP).
 *
 * Options: --frames N (default 3), --software (WARP), --debug (enable D3D12 debug layer).
 */
#include "lunivect/gpu.h"
#include "lunivect/gpu_d3d12.h"
#include "../hello-quad/shaders/generated/quad.h"

#define COBJMACROS
#ifndef WIN32_LEAN_AND_MEAN
#  define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#  define NOMINMAX
#endif
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ED12_SIZE 256u
#define ED12_PITCH (ED12_SIZE * 4u)
static const unsigned char g_host_color[4] = {40, 40, 60, 255};

typedef struct Vertex { float x, y, r, g, b, a; } Vertex;
typedef struct Params { float xform[4]; } Params;

static const Vertex g_quad[6] = {
    {-0.5f, -0.5f, 0.95f, 0.30f, 0.25f, 1.0f}, {0.5f, -0.5f, 0.20f, 0.75f, 0.35f, 1.0f}, {0.5f, 0.5f, 0.20f, 0.45f, 0.95f, 1.0f},
    {-0.5f, -0.5f, 0.95f, 0.30f, 0.25f, 1.0f}, {0.5f, 0.5f, 0.20f, 0.45f, 0.95f, 1.0f}, {-0.5f, 0.5f, 0.95f, 0.85f, 0.20f, 1.0f},
};

typedef HRESULT(WINAPI *PfnCreateDevice)(IUnknown *, D3D_FEATURE_LEVEL, REFIID, void **);
typedef HRESULT(WINAPI *PfnGetDebug)(REFIID, void **);

typedef struct Host {
    HMODULE dll;
    IDXGIFactory4 *factory;
    IDXGIAdapter1 *adapter;
    ID3D12Device *device;
    ID3D12CommandQueue *queue;
    ID3D12CommandAllocator *alloc;
    ID3D12GraphicsCommandList *list;
    ID3D12DescriptorHeap *rtv_heap;
    D3D12_CPU_DESCRIPTOR_HANDLE rtv;
    ID3D12Resource *rt;
    ID3D12Resource *rb;
    ID3D12Fence *fence;
    HANDLE event;
    uint64_t fence_val;
    char device_name[128];
} Host;

static D3D12_CPU_DESCRIPTOR_HANDLE host_heap_cpu_start(ID3D12DescriptorHeap *heap)
{
    D3D12_CPU_DESCRIPTOR_HANDLE out;
    (void)heap->lpVtbl->GetCPUDescriptorHandleForHeapStart(heap, &out);
    return out;
}

static void host_destroy(Host *h)
{
    if (h->fence != NULL && h->queue != NULL && h->event != NULL) {
        h->fence_val++;
        if (SUCCEEDED(ID3D12CommandQueue_Signal(h->queue, h->fence, h->fence_val))) {
            if (ID3D12Fence_GetCompletedValue(h->fence) < h->fence_val) {
                (void)ResetEvent(h->event);
                if (SUCCEEDED(ID3D12Fence_SetEventOnCompletion(h->fence, h->fence_val, h->event))) {
                    (void)WaitForSingleObject(h->event, 5000u);
                }
            }
        }
    }
    if (h->rb != NULL) ID3D12Resource_Release(h->rb);
    if (h->rt != NULL) ID3D12Resource_Release(h->rt);
    if (h->rtv_heap != NULL) ID3D12DescriptorHeap_Release(h->rtv_heap);
    if (h->list != NULL) ID3D12GraphicsCommandList_Release(h->list);
    if (h->alloc != NULL) ID3D12CommandAllocator_Release(h->alloc);
    if (h->fence != NULL) ID3D12Fence_Release(h->fence);
    if (h->queue != NULL) ID3D12CommandQueue_Release(h->queue);
    if (h->device != NULL) ID3D12Device_Release(h->device);
    if (h->adapter != NULL) IDXGIAdapter1_Release(h->adapter);
    if (h->factory != NULL) IDXGIFactory4_Release(h->factory);
    if (h->event != NULL) (void)CloseHandle(h->event);
    if (h->dll != NULL) (void)FreeLibrary(h->dll);
    memset(h, 0, sizeof(*h));
}

static bool host_create(Host *h, bool software, bool debug)
{
    PfnCreateDevice pfn_create;
    PfnGetDebug pfn_dbg;
    DXGI_ADAPTER_DESC1 ad;
    D3D12_COMMAND_QUEUE_DESC qd;
    D3D12_DESCRIPTOR_HEAP_DESC hd;
    D3D12_HEAP_PROPERTIES hp;
    D3D12_RESOURCE_DESC rd;
    HRESULT hr;

    memset(h, 0, sizeof(*h));
    h->dll = LoadLibraryExW(L"d3d12.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (h->dll == NULL) return false;
    pfn_create = (PfnCreateDevice)(void *)GetProcAddress(h->dll, "D3D12CreateDevice");
    pfn_dbg = (PfnGetDebug)(void *)GetProcAddress(h->dll, "D3D12GetDebugInterface");
    if (pfn_create == NULL) return false;

    if (debug && pfn_dbg != NULL) {
        ID3D12Debug *dbg = NULL;
        if (SUCCEEDED(pfn_dbg(&IID_ID3D12Debug, (void **)&dbg)) && dbg != NULL) {
            ID3D12Debug_EnableDebugLayer(dbg);
            ID3D12Debug_Release(dbg);
        }
    }
    if (FAILED(CreateDXGIFactory2(0u, &IID_IDXGIFactory4, (void **)&h->factory))) return false;

    if (!software) {
        UINT i;
        for (i = 0u; h->device == NULL; ++i) {
            IDXGIAdapter1 *a = NULL;
            if (IDXGIFactory4_EnumAdapters1(h->factory, i, &a) == DXGI_ERROR_NOT_FOUND || a == NULL) break;
            memset(&ad, 0, sizeof(ad));
            (void)IDXGIAdapter1_GetDesc1(a, &ad);
            if ((ad.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0u) {
                IDXGIAdapter1_Release(a);
                continue;
            }
            if (SUCCEEDED(pfn_create((IUnknown *)a, D3D_FEATURE_LEVEL_12_0, &IID_ID3D12Device, (void **)&h->device))) {
                h->adapter = a;
                break;
            }
            IDXGIAdapter1_Release(a);
        }
    }
    if (h->device == NULL) {
        if (FAILED(IDXGIFactory4_EnumWarpAdapter(h->factory, &IID_IDXGIAdapter1, (void **)&h->adapter))) return false;
        if (FAILED(pfn_create((IUnknown *)h->adapter, D3D_FEATURE_LEVEL_12_0, &IID_ID3D12Device, (void **)&h->device))) {
            return false;
        }
    }
    memset(&ad, 0, sizeof(ad));
    (void)IDXGIAdapter1_GetDesc1(h->adapter, &ad);
    (void)WideCharToMultiByte(CP_UTF8, 0, ad.Description, -1, h->device_name, (int)sizeof(h->device_name), NULL, NULL);
    h->device_name[sizeof(h->device_name) - 1u] = '\0';

    memset(&qd, 0, sizeof(qd));
    qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    if (FAILED(ID3D12Device_CreateCommandQueue(h->device, &qd, &IID_ID3D12CommandQueue, (void **)&h->queue))) return false;
    if (FAILED(ID3D12Device_CreateCommandAllocator(h->device, D3D12_COMMAND_LIST_TYPE_DIRECT,
                                                   &IID_ID3D12CommandAllocator, (void **)&h->alloc))) return false;
    if (FAILED(ID3D12Device_CreateCommandList(h->device, 0u, D3D12_COMMAND_LIST_TYPE_DIRECT, h->alloc, NULL,
                                              &IID_ID3D12GraphicsCommandList, (void **)&h->list))) return false;
    (void)ID3D12GraphicsCommandList_Close(h->list);

    memset(&hd, 0, sizeof(hd));
    hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    hd.NumDescriptors = 1u;
    if (FAILED(ID3D12Device_CreateDescriptorHeap(h->device, &hd, &IID_ID3D12DescriptorHeap, (void **)&h->rtv_heap))) {
        return false;
    }
    h->rtv = host_heap_cpu_start(h->rtv_heap);

    memset(&hp, 0, sizeof(hp));
    hp.Type = D3D12_HEAP_TYPE_DEFAULT;
    memset(&rd, 0, sizeof(rd));
    rd.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    rd.Width = ED12_SIZE;
    rd.Height = ED12_SIZE;
    rd.DepthOrArraySize = 1u;
    rd.MipLevels = 1u;
    rd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    rd.SampleDesc.Count = 1u;
    rd.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
    rd.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    hr = ID3D12Device_CreateCommittedResource(h->device, &hp, D3D12_HEAP_FLAG_NONE, &rd, D3D12_RESOURCE_STATE_COMMON,
                                              NULL, &IID_ID3D12Resource, (void **)&h->rt);
    if (FAILED(hr)) return false;
    ID3D12Device_CreateRenderTargetView(h->device, h->rt, NULL, h->rtv);

    hp.Type = D3D12_HEAP_TYPE_READBACK;
    memset(&rd, 0, sizeof(rd));
    rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    rd.Width = (UINT64)ED12_PITCH * ED12_SIZE;
    rd.Height = 1u;
    rd.DepthOrArraySize = 1u;
    rd.MipLevels = 1u;
    rd.Format = DXGI_FORMAT_UNKNOWN;
    rd.SampleDesc.Count = 1u;
    rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    hr = ID3D12Device_CreateCommittedResource(h->device, &hp, D3D12_HEAP_FLAG_NONE, &rd, D3D12_RESOURCE_STATE_COPY_DEST,
                                              NULL, &IID_ID3D12Resource, (void **)&h->rb);
    if (FAILED(hr)) return false;

    if (FAILED(ID3D12Device_CreateFence(h->device, 0u, D3D12_FENCE_FLAG_NONE, &IID_ID3D12Fence, (void **)&h->fence))) {
        return false;
    }
    h->event = CreateEventW(NULL, TRUE, FALSE, NULL);
    return h->event != NULL;
}

static bool px_is_host(const unsigned char *p)
{
    int i;
    for (i = 0; i < 4; ++i) {
        int d = (int)p[i] - (int)g_host_color[i];
        if (d < -2 || d > 2) return false;
    }
    return true;
}

int main(int argc, char **argv)
{
    int frames = 3, i, rc = 1;
    bool software = false, debug = true;
    Host host;
    LnvContext *ctx = NULL;
    LnvGpuDevice *dev = NULL;
    LnvGpuD3D12Import imp;
    LnvGpuD3D12TextureImport timp;
    LnvGpuTexture target = {0};
    LnvGpuShaderDesc vsd, fsd;
    LnvGpuShader vs = {0}, fs = {0};
    LnvGpuPipeline pipe = {0};
    LnvGpuBuffer vb = {0};
    LnvGpuVertexBufferLayout vbl = {sizeof(Vertex), LNV_GPU_STEP_VERTEX};
    LnvGpuVertexAttribute attrs[2] = {
        {0u, LNV_GPU_VERTEX_FLOAT2, 0u, 0u},
        {1u, LNV_GPU_VERTEX_FLOAT4, 8u, 0u},
    };
    LnvGpuColorTarget ct;
    LnvGpuPipelineDesc pd;
    LnvGpuBufferDesc bd;

    for (i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--software") == 0) software = true;
        else if (strcmp(argv[i], "--no-debug") == 0) debug = false;
        else if (strcmp(argv[i], "--frames") == 0 && i + 1 < argc) frames = atoi(argv[++i]);
    }
    if (frames < 1) frames = 1;

    if (!host_create(&host, software, debug)) {
        fprintf(stderr, "embed-d3d12: failed to initialize host D3D12 device\n");
        host_destroy(&host);
        return 1;
    }

    if (lnv_context_create(NULL, &ctx) != LNV_OK) goto done;
    memset(&imp, 0, sizeof(imp));
    imp.size = (uint32_t)sizeof(imp);
    imp.device = host.device;
    if (lnv_gpu_device_import_d3d12(ctx, &imp, NULL, &dev) != LNV_OK) {
        fprintf(stderr, "embed-d3d12: import_d3d12 failed: %s\n", lnv_context_last_error(ctx));
        goto done;
    }

    memset(&timp, 0, sizeof(timp));
    timp.size = (uint32_t)sizeof(timp);
    timp.resource = host.rt;
    timp.format = LNV_GPU_FORMAT_RGBA8_UNORM;
    timp.width = ED12_SIZE;
    timp.height = ED12_SIZE;
    timp.mip_levels = 1u;
    timp.usage = LNV_GPU_TEXTURE_RENDER_TARGET | LNV_GPU_TEXTURE_COPY_SRC;
    timp.initial_state = (uint32_t)D3D12_RESOURCE_STATE_RENDER_TARGET;
    timp.final_state = (uint32_t)D3D12_RESOURCE_STATE_COPY_SOURCE;
    timp.debug_name = "host.rt";
    if (lnv_gpu_texture_import_d3d12(dev, &timp, &target) != LNV_OK) goto done;

    if (!lnv_shader_quad_vs_main(LNV_GPU_SHADER_DXIL, &vsd) || !lnv_shader_quad_ps_main(LNV_GPU_SHADER_DXIL, &fsd)) {
        fprintf(stderr, "embed-d3d12: missing DXIL quad shaders\n");
        goto done;
    }
    if (lnv_gpu_shader_create(dev, &vsd, &vs) != LNV_OK || lnv_gpu_shader_create(dev, &fsd, &fs) != LNV_OK) goto done;

    memset(&ct, 0, sizeof(ct));
    ct.format = LNV_GPU_FORMAT_RGBA8_UNORM;
    memset(&pd, 0, sizeof(pd));
    pd.size = (uint32_t)sizeof(pd);
    pd.vertex_shader = vs;
    pd.fragment_shader = fs;
    pd.vertex_buffers = &vbl;
    pd.vertex_buffer_count = 1u;
    pd.attributes = attrs;
    pd.attribute_count = 2u;
    pd.color_targets = &ct;
    pd.color_target_count = 1u;
    if (lnv_gpu_pipeline_create(dev, &pd, &pipe) != LNV_OK) goto done;

    memset(&bd, 0, sizeof(bd));
    bd.size = (uint32_t)sizeof(bd);
    bd.byte_size = sizeof(g_quad);
    bd.usage = LNV_GPU_BUFFER_VERTEX;
    bd.memory = LNV_GPU_MEMORY_GPU;
    if (lnv_gpu_buffer_create(dev, &bd, g_quad, &vb) != LNV_OK) goto done;

    for (i = 0; i < frames; ++i) {
        LnvGpuFrameInfo fi;
        LnvGpuTransient up;
        LnvGpuCommandBuffer *cmd = NULL;
        LnvGpuColorAttachment att;
        LnvGpuRenderPassDesc rp = lnv_gpu_render_pass_desc_default();
        LnvGpuBindGroupEntry bg;
        LnvGpuBindGroupDesc bgd;
        D3D12_RESOURCE_BARRIER bar;
        D3D12_TEXTURE_COPY_LOCATION dst_loc, src_loc;
        ID3D12CommandList *lists[1];
        float clear_rgba[4] = {
            (float)g_host_color[0] / 255.0f, (float)g_host_color[1] / 255.0f,
            (float)g_host_color[2] / 255.0f, (float)g_host_color[3] / 255.0f,
        };
        float angle = (float)i * 0.45f;
        Params prm = {{cosf(angle), sinf(angle), 1.0f, 1.0f}};
        D3D12_RANGE rr = {0, (SIZE_T)ED12_PITCH * ED12_SIZE}, wr = {0, 0};
        void *mapped = NULL;
        const unsigned char *px = NULL;

        if (FAILED(ID3D12CommandAllocator_Reset(host.alloc)) ||
            FAILED(ID3D12GraphicsCommandList_Reset(host.list, host.alloc, NULL))) {
            goto done;
        }
        /* Host transitions its RT COMMON -> RENDER_TARGET and clears it to host colour. */
        memset(&bar, 0, sizeof(bar));
        bar.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        bar.Transition.pResource = host.rt;
        bar.Transition.Subresource = 0u;
        bar.Transition.StateBefore = D3D12_RESOURCE_STATE_COMMON;
        bar.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
        ID3D12GraphicsCommandList_ResourceBarrier(host.list, 1u, &bar);
        ID3D12GraphicsCommandList_ClearRenderTargetView(host.list, host.rtv, clear_rgba, 0u, NULL);

        /* Lunivect draws its quad on top (LOAD_LOAD preserves host clear) and transitions RT to COPY_SOURCE. */
        if (lnv_gpu_begin_frame(dev, &fi) != LNV_OK) goto done;
        if (lnv_gpu_d3d12_set_command_list(dev, host.list) != LNV_OK) goto done;
        if (lnv_gpu_frame_alloc(dev, sizeof(prm), 256u, &up) != LNV_OK) goto done;
        memcpy(up.data, &prm, sizeof(prm));
        if (lnv_gpu_acquire_command_buffer(dev, &cmd) != LNV_OK) goto done;
        memset(&att, 0, sizeof(att));
        att.texture = target;
        att.load = LNV_GPU_LOAD_LOAD;
        att.store = LNV_GPU_STORE_STORE;
        rp.color = &att;
        rp.color_count = 1u;
        lnv_gpu_cmd_begin_render_pass(cmd, &rp);
        lnv_gpu_cmd_set_pipeline(cmd, pipe);
        lnv_gpu_cmd_set_vertex_buffer(cmd, 0u, vb, 0u);
        memset(&bg, 0, sizeof(bg));
        bg.binding = 0u;
        bg.buffer = up.buffer;
        bg.offset = up.offset;
        bg.range = sizeof(prm);
        bgd.entries = &bg;
        bgd.entry_count = 1u;
        lnv_gpu_cmd_set_bind_group(cmd, 0u, &bgd);
        lnv_gpu_cmd_draw(cmd, 6u, 1u, 0u, 0u);
        lnv_gpu_cmd_end_render_pass(cmd);
        if (lnv_gpu_submit(dev, cmd) != LNV_OK) goto done;
        if (lnv_gpu_end_frame(dev) != LNV_OK) goto done;

        /* Host copies RT (now in COPY_SOURCE) -> readback buffer, restores RT -> COMMON, executes, waits. */
        memset(&dst_loc, 0, sizeof(dst_loc));
        dst_loc.pResource = host.rb;
        dst_loc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        dst_loc.PlacedFootprint.Footprint.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        dst_loc.PlacedFootprint.Footprint.Width = ED12_SIZE;
        dst_loc.PlacedFootprint.Footprint.Height = ED12_SIZE;
        dst_loc.PlacedFootprint.Footprint.Depth = 1u;
        dst_loc.PlacedFootprint.Footprint.RowPitch = ED12_PITCH;
        memset(&src_loc, 0, sizeof(src_loc));
        src_loc.pResource = host.rt;
        src_loc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        ID3D12GraphicsCommandList_CopyTextureRegion(host.list, &dst_loc, 0u, 0u, 0u, &src_loc, NULL);
        bar.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE;
        bar.Transition.StateAfter = D3D12_RESOURCE_STATE_COMMON;
        ID3D12GraphicsCommandList_ResourceBarrier(host.list, 1u, &bar);

        if (FAILED(ID3D12GraphicsCommandList_Close(host.list))) goto done;
        lists[0] = (ID3D12CommandList *)host.list;
        ID3D12CommandQueue_ExecuteCommandLists(host.queue, 1u, lists);
        host.fence_val++;
        if (FAILED(ID3D12CommandQueue_Signal(host.queue, host.fence, host.fence_val))) goto done;
        if (ID3D12Fence_GetCompletedValue(host.fence) < host.fence_val) {
            (void)ResetEvent(host.event);
            if (FAILED(ID3D12Fence_SetEventOnCompletion(host.fence, host.fence_val, host.event))) goto done;
            if (WaitForSingleObject(host.event, 5000u) != WAIT_OBJECT_0) goto done;
        }
        lnv_gpu_frame_completed(dev, fi.frame);

        if (FAILED(ID3D12Resource_Map(host.rb, 0u, &rr, &mapped)) || mapped == NULL) goto done;
        px = (const unsigned char *)mapped;
        {
            const unsigned char *corner = px + 4u * ED12_PITCH + 4u * 4u;
            const unsigned char *center = px + (ED12_SIZE / 2u) * ED12_PITCH + (ED12_SIZE / 2u) * 4u;
            bool ok = px_is_host(corner) && !px_is_host(center);
            ID3D12Resource_Unmap(host.rb, 0u, &wr);
            if (!ok) {
                fprintf(stderr, "embed-d3d12: frame %d pixel check failed\n", i);
                goto done;
            }
        }
    }

    printf("embed-d3d12: %d frames OK on '%s'\n", frames, host.device_name);
    rc = 0;

done:
    if (dev != NULL) {
        lnv_gpu_buffer_destroy(dev, vb);
        lnv_gpu_pipeline_destroy(dev, pipe);
        lnv_gpu_shader_destroy(dev, fs);
        lnv_gpu_shader_destroy(dev, vs);
        lnv_gpu_texture_destroy(dev, target);
        lnv_gpu_device_destroy(dev);
    }
    if (ctx != NULL) lnv_context_destroy(ctx);
    host_destroy(&host);
    return rc;
}
