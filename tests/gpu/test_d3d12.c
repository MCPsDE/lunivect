/*
 * Tests: Direct3D 12 backend (T6-GPU-02 Parts 2-3, ADR-0019).
 * SPDX-License-Identifier: MIT
 *
 * Covers device/adapter selection, D3D12MA + LnvAllocator integration, per-frame command
 * allocators & monotonic fence synchronization, GPU/UPLOAD/READBACK buffers, 2D & 2D_ARRAY
 * textures + Placed RT DiscardResource initialization, copy commands, Flip-Discard swapchain
 * (acquire, clear pass, present, waitable pacing, resize, minimize), GPU timestamp queries,
 * deduplicated 2048-slot sampler heap, root signature caching, and graphics draw pipelines.
 */
#include "lnv_test.h"
#include "lunivect/core.h"
#include "lunivect/gpu.h"
#include "shaders/generated/basic.h"

#ifndef WIN32_LEAN_AND_MEAN
#  define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#  define NOMINMAX
#endif
#include <windows.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct D12CountingAlloc_ {
    LnvAllocator iface;
    const LnvAllocator *inner;
    uint64_t alloc_count;
    uint64_t free_count;
    uint64_t live_bytes;
} D12CountingAlloc_;

static void *d12_cnt_alloc_(void *user, size_t size, size_t align)
{
    D12CountingAlloc_ *c = (D12CountingAlloc_ *)user;
    void *p = lnv_alloc(c->inner, size, align);
    if (p != NULL) {
        c->alloc_count++;
        c->live_bytes += (uint64_t)size;
    }
    return p;
}

static void *d12_cnt_realloc_(void *user, void *ptr, size_t old_size, size_t new_size, size_t align)
{
    D12CountingAlloc_ *c = (D12CountingAlloc_ *)user;
    void *p = lnv_realloc(c->inner, ptr, old_size, new_size, align);
    if (p != NULL) {
        if (ptr == NULL) c->alloc_count++;
        c->live_bytes = c->live_bytes - (uint64_t)old_size + (uint64_t)new_size;
    }
    return p;
}

static void d12_cnt_free_(void *user, void *ptr, size_t size, size_t align)
{
    D12CountingAlloc_ *c = (D12CountingAlloc_ *)user;
    if (ptr == NULL) return;
    c->free_count++;
    c->live_bytes -= (uint64_t)size;
    lnv_free(c->inner, ptr, size, align);
}

static void d12_cnt_init_(D12CountingAlloc_ *c)
{
    memset(c, 0, sizeof(*c));
    c->inner = lnv_default_allocator();
    c->iface.size = (uint32_t)sizeof(LnvAllocator);
    c->iface.alloc = d12_cnt_alloc_;
    c->iface.realloc = d12_cnt_realloc_;
    c->iface.free = d12_cnt_free_;
    c->iface.user = c;
}

typedef struct D12Fx_ {
    D12CountingAlloc_ alloc;
    LnvContext *ctx;
    LnvGpuDevice *dev;
} D12Fx_;

static bool d12_fx_init_ex_(D12Fx_ *f, uint32_t frames_in_flight, uint32_t extra_flags)
{
    LnvContextDesc cd = lnv_context_desc_default();
    LnvGpuDeviceDesc dd = lnv_gpu_device_desc_default();
    const char *hw = getenv("LNV_TEST_D3D12_HARDWARE");
    memset(f, 0, sizeof(*f));
    d12_cnt_init_(&f->alloc);
    cd.allocator = &f->alloc.iface;
    cd.flags = LNV_CONTEXT_CHECK_THREAD;
    if (lnv_context_create(&cd, &f->ctx) != LNV_OK) return false;
    dd.backend = LNV_GPU_BACKEND_D3D12;
    dd.frames_in_flight = frames_in_flight;
    dd.flags = extra_flags;
    if (hw == NULL || hw[0] == '\0' || hw[0] == '0') {
        dd.flags |= LNV_GPU_DEVICE_SOFTWARE;
    }
    if (lnv_gpu_device_create(f->ctx, &dd, &f->dev) != LNV_OK) {
        printf("  d3d12 device create failed: %s\n", lnv_context_last_error(f->ctx));
        lnv_context_destroy(f->ctx);
        f->ctx = NULL;
        return false;
    }
    return true;
}

static bool d12_fx_init_(D12Fx_ *f)
{
    return d12_fx_init_ex_(f, 2u, LNV_GPU_DEVICE_DEBUG);
}

static void d12_fx_destroy_(D12Fx_ *f)
{
    lnv_gpu_device_destroy(f->dev);
    f->dev = NULL;
    lnv_context_destroy(f->ctx);
    f->ctx = NULL;
    LNV_CHECK(f->alloc.alloc_count > 0u);
    LNV_CHECK_EQ_U64(f->alloc.live_bytes, 0u);
}

static void test_d3d12_device_and_caps(void)
{
    D12Fx_ f;
    LnvGpuCaps caps;
    LnvGpuDevice *auto_dev = NULL;
    LnvGpuDeviceDesc dd = lnv_gpu_device_desc_default();
    LNV_REQUIRE(d12_fx_init_(&f));
    caps = lnv_gpu_caps_init();
    LNV_CHECK_OK(lnv_gpu_device_caps(f.dev, &caps));
    printf("  d3d12 device: '%s' driver %s (%s)\n", caps.device_name, caps.driver_version,
           caps.software ? "software" : "hardware");
    LNV_CHECK(caps.backend == LNV_GPU_BACKEND_D3D12);
    LNV_CHECK(caps.shader_format == LNV_GPU_SHADER_DXIL);
    LNV_CHECK(caps.device_name[0] != '\0');
    LNV_CHECK(caps.max_texture_2d == 16384u);
    LNV_CHECK(caps.uniform_offset_alignment == 256u);
    LNV_CHECK((caps.present_modes & (1u << LNV_GPU_PRESENT_FIFO)) != 0u);
    LNV_CHECK((caps.present_modes & (1u << LNV_GPU_PRESENT_MAILBOX)) != 0u);
    LNV_CHECK(caps.timestamp_queries);
    LNV_CHECK((lnv_gpu_device_format_features(f.dev, LNV_GPU_FORMAT_BGRA8_UNORM) &
               (LNV_GPU_FORMAT_FEATURE_SAMPLED | LNV_GPU_FORMAT_FEATURE_FILTERABLE |
                LNV_GPU_FORMAT_FEATURE_RENDER_TARGET | LNV_GPU_FORMAT_FEATURE_BLENDABLE |
                LNV_GPU_FORMAT_FEATURE_SWAPCHAIN)) ==
              (LNV_GPU_FORMAT_FEATURE_SAMPLED | LNV_GPU_FORMAT_FEATURE_FILTERABLE |
               LNV_GPU_FORMAT_FEATURE_RENDER_TARGET | LNV_GPU_FORMAT_FEATURE_BLENDABLE |
               LNV_GPU_FORMAT_FEATURE_SWAPCHAIN));
    LNV_CHECK((lnv_gpu_device_format_features(f.dev, LNV_GPU_FORMAT_RGBA32_FLOAT) & LNV_GPU_FORMAT_FEATURE_BLENDABLE) ==
              0u);
    LNV_CHECK((lnv_gpu_device_format_features(f.dev, LNV_GPU_FORMAT_D32_FLOAT) &
               LNV_GPU_FORMAT_FEATURE_DEPTH_STENCIL) != 0u);

    /* ADR-0019 §2.2: AUTO still picks D3D11 when LNV_GPU_D3D11=ON, or D3D12 otherwise. */
    LNV_CHECK_OK(lnv_gpu_device_create(f.ctx, &dd, &auto_dev));
    if (auto_dev != NULL) {
        caps = lnv_gpu_caps_init();
        LNV_CHECK_OK(lnv_gpu_device_caps(auto_dev, &caps));
#if defined(LNV_GPU_HAS_D3D11)
        LNV_CHECK(caps.backend == LNV_GPU_BACKEND_D3D11);
#else
        LNV_CHECK(caps.backend == LNV_GPU_BACKEND_D3D12);
#endif
        lnv_gpu_device_destroy(auto_dev);
    }

    /* Hardware adapter check when available (non-fatal if runner has no hardware GPU). */
    dd.backend = LNV_GPU_BACKEND_D3D12;
    dd.flags = LNV_GPU_DEVICE_REQUIRE_HARDWARE;
    {
        LnvResult hw_r = lnv_gpu_device_create(f.ctx, &dd, &auto_dev);
        if (hw_r == LNV_OK && auto_dev != NULL) {
            caps = lnv_gpu_caps_init();
            LNV_CHECK_OK(lnv_gpu_device_caps(auto_dev, &caps));
            printf("  d3d12 hardware: '%s'\n", caps.device_name);
            LNV_CHECK(caps.backend == LNV_GPU_BACKEND_D3D12 && !caps.software);
            lnv_gpu_device_destroy(auto_dev);
        } else {
            LNV_CHECK(hw_r == LNV_ERR_UNSUPPORTED);
            printf("  d3d12 hardware: none available (%s); skipping hardware assertion\n",
                   lnv_context_last_error(f.ctx));
        }
    }
    d12_fx_destroy_(&f);
}

static void test_d3d12_buffers_upload_readback(void)
{
    D12Fx_ f;
    LnvGpuBufferDesc bd;
    LnvGpuBuffer gpu_a = {0}, gpu_b = {0}, unused = {0}, rb = {0};
    unsigned char init_bytes[304]; /* multiple of 16 (UNIFORM rule) and not 256 (tests 256B padding) */
    unsigned char out_bytes[304];
    uint32_t i, frame;
    LNV_REQUIRE(d12_fx_init_ex_(&f, 3u, LNV_GPU_DEVICE_DEBUG));
    for (i = 0u; i < sizeof(init_bytes); ++i) init_bytes[i] = (unsigned char)((i * 37u + 13u) & 0xFFu);

    memset(&bd, 0, sizeof(bd));
    bd.size = (uint32_t)sizeof(bd);
    bd.byte_size = sizeof(init_bytes);
    bd.usage = LNV_GPU_BUFFER_UNIFORM | LNV_GPU_BUFFER_COPY_SRC | LNV_GPU_BUFFER_COPY_DST;
    bd.memory = LNV_GPU_MEMORY_GPU;
    bd.debug_name = "d12-init-buf";
    LNV_REQUIRE(lnv_gpu_buffer_create(f.dev, &bd, init_bytes, &gpu_a) == LNV_OK);

    /* Initial-data buffer destroyed before any execute must cancel staging cleanly. */
    LNV_REQUIRE(lnv_gpu_buffer_create(f.dev, &bd, init_bytes, &unused) == LNV_OK);
    lnv_gpu_buffer_destroy(f.dev, unused);

    bd.usage = LNV_GPU_BUFFER_VERTEX | LNV_GPU_BUFFER_COPY_SRC | LNV_GPU_BUFFER_COPY_DST;
    bd.debug_name = "d12-dst-buf";
    LNV_REQUIRE(lnv_gpu_buffer_create(f.dev, &bd, NULL, &gpu_b) == LNV_OK);

    bd.usage = LNV_GPU_BUFFER_COPY_DST;
    bd.memory = LNV_GPU_MEMORY_READBACK;
    bd.debug_name = "d12-rb-buf";
    LNV_REQUIRE(lnv_gpu_buffer_create(f.dev, &bd, NULL, &rb) == LNV_OK);

    /* Frame 1: GPU->GPU copy from initial-data buffer, then GPU->READBACK. */
    {
        LnvGpuCommandBuffer *cmd = NULL;
        LNV_REQUIRE(lnv_gpu_begin_frame(f.dev, NULL) == LNV_OK);
        LNV_REQUIRE(lnv_gpu_acquire_command_buffer(f.dev, &cmd) == LNV_OK);
        lnv_gpu_cmd_copy_buffer(cmd, gpu_a, 0u, gpu_b, 0u, sizeof(init_bytes));
        lnv_gpu_cmd_copy_buffer(cmd, gpu_b, 0u, rb, 0u, sizeof(init_bytes));
        LNV_CHECK_OK(lnv_gpu_submit(f.dev, cmd));
        LNV_CHECK_OK(lnv_gpu_end_frame(f.dev));
        LNV_CHECK_OK(lnv_gpu_wait_idle(f.dev));
        memset(out_bytes, 0, sizeof(out_bytes));
        LNV_CHECK_OK(lnv_gpu_buffer_read(f.dev, rb, 0u, out_bytes, sizeof(out_bytes)));
        LNV_CHECK(memcmp(init_bytes, out_bytes, sizeof(init_bytes)) == 0);
    }

    /* Multi-frame transient upload + fence pacing across 20 frames; steady state must be 0 heap allocs. */
    {
        uint64_t steady_allocs = 0u;
        for (frame = 0u; frame < 20u; ++frame) {
            LnvGpuCommandBuffer *cmd = NULL;
            LnvGpuTransient tr;
            uint32_t tag = 0x10203040u + frame;
            uint32_t got = 0u;
            if (frame == 6u) steady_allocs = f.alloc.alloc_count;
            LNV_REQUIRE(lnv_gpu_begin_frame(f.dev, NULL) == LNV_OK);
            LNV_REQUIRE(lnv_gpu_frame_alloc(f.dev, 64u, 16u, &tr) == LNV_OK);
            memcpy(tr.data, &tag, sizeof(tag));
            LNV_REQUIRE(lnv_gpu_acquire_command_buffer(f.dev, &cmd) == LNV_OK);
            lnv_gpu_cmd_copy_buffer(cmd, tr.buffer, tr.offset, gpu_b, 0u, sizeof(tag));
            lnv_gpu_cmd_copy_buffer(cmd, gpu_b, 0u, rb, 0u, sizeof(tag));
            LNV_CHECK_OK(lnv_gpu_submit(f.dev, cmd));
            LNV_CHECK_OK(lnv_gpu_end_frame(f.dev));
            if (frame == 19u) {
                LNV_CHECK_EQ_U64(f.alloc.alloc_count, steady_allocs);
                LNV_CHECK_OK(lnv_gpu_wait_idle(f.dev));
                LNV_CHECK_OK(lnv_gpu_buffer_read(f.dev, rb, 0u, &got, sizeof(got)));
                LNV_CHECK_EQ_U64(got, tag);
            }
        }
    }

    lnv_gpu_buffer_destroy(f.dev, gpu_a);
    lnv_gpu_buffer_destroy(f.dev, gpu_b);
    lnv_gpu_buffer_destroy(f.dev, rb);
    d12_fx_destroy_(&f);
}

static void test_d3d12_textures_clear_and_copies(void)
{
    D12Fx_ f;
    LnvGpuTextureDesc td;
    LnvGpuTextureData init[2];
    LnvGpuTexture tex = {0}, arr = {0}, rt = {0}, unused = {0};
    LnvGpuBufferDesc bd;
    LnvGpuBuffer rb = {0};
    unsigned char layer0[16] = {255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 0, 255};
    unsigned char layer1[16] = {10, 20, 30, 255, 40, 50, 60, 255, 70, 80, 90, 255, 100, 110, 120, 255};
    unsigned char patch[4] = {11, 22, 33, 255};
    unsigned char px[512];
    LnvGpuTextureRegion reg;
    LnvGpuCommandBuffer *cmd = NULL;

    LNV_REQUIRE(d12_fx_init_(&f));

    memset(&td, 0, sizeof(td));
    td.size = (uint32_t)sizeof(td);
    td.format = LNV_GPU_FORMAT_RGBA8_UNORM;
    td.width = 2u;
    td.height = 2u;
    td.usage = LNV_GPU_TEXTURE_SAMPLED | LNV_GPU_TEXTURE_COPY_SRC | LNV_GPU_TEXTURE_COPY_DST;
    td.debug_name = "d12-tex-2x2";
    init[0].data = layer0;
    init[0].row_pitch = 8u;
    init[1].data = layer1;
    init[1].row_pitch = 8u;
    LNV_REQUIRE(lnv_gpu_texture_create(f.dev, &td, &init[0], &tex) == LNV_OK);
    LNV_REQUIRE(lnv_gpu_texture_create(f.dev, &td, &init[0], &unused) == LNV_OK);
    lnv_gpu_texture_destroy(f.dev, unused);

    td.dimension = LNV_GPU_TEXTURE_DIMENSION_2D_ARRAY;
    td.array_layers = 2u;
    td.debug_name = "d12-tex-arr";
    LNV_REQUIRE(lnv_gpu_texture_create(f.dev, &td, init, &arr) == LNV_OK);

    memset(&td, 0, sizeof(td));
    td.size = (uint32_t)sizeof(td);
    td.format = LNV_GPU_FORMAT_RGBA8_UNORM;
    td.width = 4u;
    td.height = 4u;
    td.usage = LNV_GPU_TEXTURE_RENDER_TARGET | LNV_GPU_TEXTURE_COPY_SRC | LNV_GPU_TEXTURE_COPY_DST;
    td.debug_name = "d12-rt-4x4";
    LNV_REQUIRE(lnv_gpu_texture_create(f.dev, &td, NULL, &rt) == LNV_OK);

    memset(&bd, 0, sizeof(bd));
    bd.size = (uint32_t)sizeof(bd);
    bd.byte_size = 4096u;
    bd.usage = LNV_GPU_BUFFER_COPY_DST;
    bd.memory = LNV_GPU_MEMORY_READBACK;
    LNV_REQUIRE(lnv_gpu_buffer_create(f.dev, &bd, NULL, &rb) == LNV_OK);

    /* 1. Placed RT first use with LOAD_DONT_CARE (DiscardResource path), then CLEAR + readback. */
    LNV_REQUIRE(lnv_gpu_begin_frame(f.dev, NULL) == LNV_OK);
    LNV_REQUIRE(lnv_gpu_acquire_command_buffer(f.dev, &cmd) == LNV_OK);
    {
        LnvGpuColorAttachment att;
        LnvGpuRenderPassDesc rp = lnv_gpu_render_pass_desc_default();
        memset(&att, 0, sizeof(att));
        att.texture = rt;
        att.load = LNV_GPU_LOAD_DONT_CARE;
        att.store = LNV_GPU_STORE_STORE;
        rp.color = &att;
        rp.color_count = 1u;
        lnv_gpu_cmd_begin_render_pass(cmd, &rp);
        lnv_gpu_cmd_end_render_pass(cmd);

        att.load = LNV_GPU_LOAD_CLEAR;
        att.clear[0] = 0.25f;
        att.clear[1] = 0.5f;
        att.clear[2] = 0.75f;
        att.clear[3] = 1.0f;
        lnv_gpu_cmd_begin_render_pass(cmd, &rp);
        lnv_gpu_cmd_end_render_pass(cmd);
    }
    memset(&reg, 0, sizeof(reg));
    reg.width = 4u;
    reg.height = 4u;
    lnv_gpu_cmd_copy_texture_to_buffer(cmd, rt, &reg, rb, 0u, 256u);
    LNV_CHECK_OK(lnv_gpu_submit(f.dev, cmd));
    LNV_CHECK_OK(lnv_gpu_end_frame(f.dev));
    LNV_CHECK_OK(lnv_gpu_wait_idle(f.dev));
    LNV_CHECK_OK(lnv_gpu_buffer_read(f.dev, rb, 0u, px, 256u));
    LNV_CHECK(px[0] >= 63u && px[0] <= 65u && px[1] >= 127u && px[1] <= 129u && px[2] >= 190u && px[2] <= 192u &&
              px[3] == 255u);

    /* 2. Sub-region update + texture-to-texture copy from array layer 1 -> rt -> readback. */
    LNV_REQUIRE(lnv_gpu_begin_frame(f.dev, NULL) == LNV_OK);
    memset(&reg, 0, sizeof(reg));
    reg.x = 1u;
    reg.y = 1u;
    reg.width = 1u;
    reg.height = 1u;
    LNV_CHECK_OK(lnv_gpu_texture_update(f.dev, tex, &reg, patch, 4u));
    LNV_REQUIRE(lnv_gpu_acquire_command_buffer(f.dev, &cmd) == LNV_OK);
    {
        LnvGpuTextureRegion src_r, dst_r;
        memset(&src_r, 0, sizeof(src_r));
        src_r.width = 2u;
        src_r.height = 2u;
        memset(&dst_r, 0, sizeof(dst_r));
        dst_r.width = 2u;
        dst_r.height = 2u;
        lnv_gpu_cmd_copy_texture(cmd, tex, &src_r, rt, &dst_r);

        src_r.layer = 1u;
        dst_r.x = 2u;
        lnv_gpu_cmd_copy_texture(cmd, arr, &src_r, rt, &dst_r);
    }
    memset(&reg, 0, sizeof(reg));
    reg.width = 4u;
    reg.height = 2u;
    lnv_gpu_cmd_copy_texture_to_buffer(cmd, rt, &reg, rb, 0u, 256u);
    LNV_CHECK_OK(lnv_gpu_submit(f.dev, cmd));
    LNV_CHECK_OK(lnv_gpu_end_frame(f.dev));
    LNV_CHECK_OK(lnv_gpu_wait_idle(f.dev));
    LNV_CHECK_OK(lnv_gpu_buffer_read(f.dev, rb, 0u, px, 512u));
    /* (0,0) = layer0[0] red; (1,1) = patch (11,22,33,255); (2,0) = layer1[0] (10,20,30,255) */
    LNV_CHECK(px[0] == 255u && px[1] == 0u && px[2] == 0u && px[3] == 255u);
    LNV_CHECK(px[256 + 4] == 11u && px[256 + 5] == 22u && px[256 + 6] == 33u && px[256 + 7] == 255u);
    LNV_CHECK(px[8] == 10u && px[9] == 20u && px[10] == 30u && px[11] == 255u);

    lnv_gpu_texture_destroy(f.dev, tex);
    lnv_gpu_texture_destroy(f.dev, arr);
    lnv_gpu_texture_destroy(f.dev, rt);
    lnv_gpu_buffer_destroy(f.dev, rb);
    d12_fx_destroy_(&f);
}

static LRESULT CALLBACK d12_test_wndproc_(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static void test_d3d12_swapchain(void)
{
    D12Fx_ f;
    WNDCLASSW wc;
    HWND hwnd;
    LnvGpuSwapchainDesc sd;
    LnvGpuSwapchain *sc = NULL;
    LnvGpuTexture back = {0};
    LnvGpuTextureDesc td;
    int i;

    LNV_REQUIRE(d12_fx_init_(&f));
    memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = d12_test_wndproc_;
    wc.hInstance = GetModuleHandleW(NULL);
    wc.lpszClassName = L"LunivectD3D12TestWindow";
    (void)RegisterClassW(&wc);
    hwnd = CreateWindowExW(0, L"LunivectD3D12TestWindow", L"lunivect d3d12 test", WS_OVERLAPPEDWINDOW, 0, 0, 200, 150,
                           NULL, NULL, wc.hInstance, NULL);
    LNV_REQUIRE(hwnd != NULL);

    memset(&sd, 0, sizeof(sd));
    sd.size = (uint32_t)sizeof(sd);
    sd.surface.kind = LNV_NATIVE_SURFACE_WIN32;
    sd.surface.window = hwnd;
    sd.width = 128u;
    sd.height = 96u;
    sd.format = LNV_GPU_FORMAT_BGRA8_UNORM_SRGB;
    sd.present_mode = LNV_GPU_PRESENT_MAILBOX;
    sd.debug_name = "d12-test-sc";
    LNV_CHECK_OK(lnv_gpu_swapchain_create(f.dev, &sd, &sc));
    LNV_REQUIRE(sc != NULL);

    for (i = 0; i < 6; ++i) {
        LnvGpuCommandBuffer *cmd = NULL;
        LnvGpuColorAttachment att;
        LnvGpuRenderPassDesc rp = lnv_gpu_render_pass_desc_default();
        if (i == 3) LNV_CHECK_OK(lnv_gpu_swapchain_resize(sc, 64u, 48u));
        LNV_CHECK_OK(lnv_gpu_swapchain_wait(sc, 2000000000));
        LNV_CHECK_OK(lnv_gpu_swapchain_wait(sc, 0));
        LNV_REQUIRE(lnv_gpu_begin_frame(f.dev, NULL) == LNV_OK);
        LNV_CHECK_OK(lnv_gpu_swapchain_acquire(sc, &back));
        LNV_CHECK_OK(lnv_gpu_texture_desc(f.dev, back, &td));
        LNV_CHECK(td.width == (i < 3 ? 128u : 64u) && td.format == LNV_GPU_FORMAT_BGRA8_UNORM_SRGB);
        LNV_REQUIRE(lnv_gpu_acquire_command_buffer(f.dev, &cmd) == LNV_OK);
        memset(&att, 0, sizeof(att));
        att.texture = back;
        att.load = LNV_GPU_LOAD_CLEAR;
        att.clear[0] = 0.1f * (float)i;
        att.clear[1] = 0.5f;
        att.clear[3] = 1.0f;
        rp.color = &att;
        rp.color_count = 1u;
        lnv_gpu_cmd_begin_render_pass(cmd, &rp);
        lnv_gpu_cmd_end_render_pass(cmd);
        LNV_CHECK_OK(lnv_gpu_submit(f.dev, cmd));
        LNV_CHECK_OK(lnv_gpu_swapchain_present(sc));
        LNV_CHECK_OK(lnv_gpu_end_frame(f.dev));
    }

    /* Minimized (0x0) returns LNV_ERR_BUSY on acquire; restoring size resumes cleanly. */
    LNV_CHECK_OK(lnv_gpu_swapchain_resize(sc, 0u, 0u));
    LNV_REQUIRE(lnv_gpu_begin_frame(f.dev, NULL) == LNV_OK);
    LNV_CHECK_EQ_INT(lnv_gpu_swapchain_acquire(sc, &back), LNV_ERR_BUSY);
    LNV_CHECK_OK(lnv_gpu_end_frame(f.dev));
    LNV_CHECK_OK(lnv_gpu_swapchain_resize(sc, 96u, 64u));

    lnv_gpu_swapchain_destroy(sc);
    DestroyWindow(hwnd);
    d12_fx_destroy_(&f);
}

static void test_d3d12_timing(void)
{
    D12Fx_ f;
    LnvGpuTextureDesc td;
    LnvGpuTexture rt = {0};
    LnvGpuCommandBuffer *cmd = NULL;
    LnvGpuFrameInfo info;
    LnvGpuFrameTiming ft;
    LnvGpuTimingScope scopes[4];
    LnvGpuColorAttachment att;
    LnvGpuRenderPassDesc rp = lnv_gpu_render_pass_desc_default();

    LNV_REQUIRE(d12_fx_init_(&f));
    LNV_CHECK_OK(lnv_gpu_set_timing(f.dev, true));
    memset(&td, 0, sizeof(td));
    td.size = (uint32_t)sizeof(td);
    td.format = LNV_GPU_FORMAT_RGBA8_UNORM;
    td.width = 32u;
    td.height = 32u;
    td.usage = LNV_GPU_TEXTURE_RENDER_TARGET;
    LNV_REQUIRE(lnv_gpu_texture_create(f.dev, &td, NULL, &rt) == LNV_OK);

    LNV_REQUIRE(lnv_gpu_begin_frame(f.dev, &info) == LNV_OK);
    LNV_REQUIRE(lnv_gpu_acquire_command_buffer(f.dev, &cmd) == LNV_OK);
    lnv_gpu_cmd_begin_timing(cmd, "clear");
    memset(&att, 0, sizeof(att));
    att.texture = rt;
    att.load = LNV_GPU_LOAD_CLEAR;
    att.clear[3] = 1.0f;
    rp.color = &att;
    rp.color_count = 1u;
    lnv_gpu_cmd_begin_render_pass(cmd, &rp);
    lnv_gpu_cmd_end_render_pass(cmd);
    lnv_gpu_cmd_end_timing(cmd);
    LNV_CHECK_OK(lnv_gpu_submit(f.dev, cmd));
    LNV_CHECK_OK(lnv_gpu_end_frame(f.dev));
    LNV_CHECK_OK(lnv_gpu_wait_idle(f.dev));

    memset(&ft, 0, sizeof(ft));
    memset(scopes, 0, sizeof(scopes));
    LNV_CHECK_OK(lnv_gpu_frame_timing(f.dev, info.frame, &ft, scopes, 4u));
    LNV_CHECK_EQ_U64(ft.frame, info.frame);
    LNV_CHECK(ft.scope_count == 1u);
    LNV_CHECK(strcmp(scopes[0].label, "clear") == 0);
    LNV_CHECK(scopes[0].end_ns >= scopes[0].begin_ns);

    lnv_gpu_texture_destroy(f.dev, rt);
    d12_fx_destroy_(&f);
}

static void d12_flush_deferred_(LnvGpuDevice *dev)
{
    int i;
    /* Advance enough frames to retire deferred-destruction slots cleanly. */
    for (i = 0; i < 4; ++i) {
        LNV_REQUIRE(lnv_gpu_begin_frame(dev, NULL) == LNV_OK);
        LNV_REQUIRE(lnv_gpu_end_frame(dev) == LNV_OK);
    }
    LNV_REQUIRE(lnv_gpu_wait_idle(dev) == LNV_OK);
}

static void test_d3d12_sampler_dedup_and_limit(void)
{
    D12Fx_ f;
    LnvGpuSamplerDesc sd;
    LnvGpuSampler *dups = NULL;
    LnvGpuSampler *uniq = NULL;
    LnvGpuSampler extra = {0}, dup_of_existing = {0};
    uint32_t i;

    LNV_REQUIRE(d12_fx_init_(&f));
    dups = (LnvGpuSampler *)calloc(3000u, sizeof(LnvGpuSampler));
    uniq = (LnvGpuSampler *)calloc(2048u, sizeof(LnvGpuSampler));
    LNV_REQUIRE(dups != NULL && uniq != NULL);

    /* 3,000 identical samplers (including -0.0f vs +0.0f min_lod) must deduplicate to 1 slot. */
    for (i = 0u; i < 3000u; ++i) {
        memset(&sd, 0, sizeof(sd));
        sd.size = (uint32_t)sizeof(sd);
        sd.min_filter = LNV_GPU_FILTER_LINEAR;
        sd.mag_filter = LNV_GPU_FILTER_LINEAR;
        sd.mip_filter = LNV_GPU_FILTER_LINEAR;
        sd.address_u = LNV_GPU_ADDRESS_CLAMP_TO_EDGE;
        sd.address_v = LNV_GPU_ADDRESS_CLAMP_TO_EDGE;
        sd.address_w = LNV_GPU_ADDRESS_CLAMP_TO_EDGE;
        sd.min_lod = (i & 1u) ? -0.0f : +0.0f;
        sd.max_lod = 16.0f;
        LNV_REQUIRE(lnv_gpu_sampler_create(f.dev, &sd, &dups[i]) == LNV_OK);
    }
    for (i = 0u; i < 3000u; ++i) lnv_gpu_sampler_destroy(f.dev, dups[i]);
    d12_flush_deferred_(f.dev);

    /* 2,048 distinct samplers fill the global shader-visible sampler heap. */
    for (i = 0u; i < 2048u; ++i) {
        memset(&sd, 0, sizeof(sd));
        sd.size = (uint32_t)sizeof(sd);
        sd.min_filter = LNV_GPU_FILTER_NEAREST;
        sd.mag_filter = LNV_GPU_FILTER_NEAREST;
        sd.mip_filter = LNV_GPU_FILTER_NEAREST;
        sd.address_u = LNV_GPU_ADDRESS_CLAMP_TO_EDGE;
        sd.address_v = LNV_GPU_ADDRESS_CLAMP_TO_EDGE;
        sd.address_w = LNV_GPU_ADDRESS_CLAMP_TO_EDGE;
        sd.min_lod = (float)i * 0.25f;
        sd.max_lod = 1000.0f;
        LNV_REQUIRE(lnv_gpu_sampler_create(f.dev, &sd, &uniq[i]) == LNV_OK);
    }

    /* 2,049th distinct sampler must fail cleanly with LNV_ERR_LIMIT_EXCEEDED. */
    memset(&sd, 0, sizeof(sd));
    sd.size = (uint32_t)sizeof(sd);
    sd.min_filter = LNV_GPU_FILTER_NEAREST;
    sd.mag_filter = LNV_GPU_FILTER_NEAREST;
    sd.mip_filter = LNV_GPU_FILTER_NEAREST;
    sd.address_u = LNV_GPU_ADDRESS_CLAMP_TO_EDGE;
    sd.address_v = LNV_GPU_ADDRESS_CLAMP_TO_EDGE;
    sd.address_w = LNV_GPU_ADDRESS_CLAMP_TO_EDGE;
    sd.min_lod = 2048.0f * 0.25f;
    sd.max_lod = 1000.0f;
    LNV_CHECK_EQ_INT(lnv_gpu_sampler_create(f.dev, &sd, &extra), LNV_ERR_LIMIT_EXCEEDED);

    /* A duplicate of an existing sampler still succeeds when the heap is full (refcount++). */
    sd.min_lod = 0.0f;
    LNV_CHECK_OK(lnv_gpu_sampler_create(f.dev, &sd, &dup_of_existing));
    lnv_gpu_sampler_destroy(f.dev, dup_of_existing);

    /* Releasing one unique sampler frees its slot after frame retirement. */
    lnv_gpu_sampler_destroy(f.dev, uniq[1024u]);
    uniq[1024u].id = 0u;
    d12_flush_deferred_(f.dev);

    sd.min_lod = 2048.0f * 0.25f;
    LNV_CHECK_OK(lnv_gpu_sampler_create(f.dev, &sd, &extra));

    lnv_gpu_sampler_destroy(f.dev, extra);
    for (i = 0u; i < 2048u; ++i) {
        if (uniq[i].id != 0u) lnv_gpu_sampler_destroy(f.dev, uniq[i]);
    }
    free(dups);
    free(uniq);
    d12_fx_destroy_(&f);
}

typedef struct D12Vtx_ {
    float x, y, u, v;
} D12Vtx_;

typedef struct D12Params_ {
    float color[4];
    float offset[4];
} D12Params_;

static bool d12_px_near_(const uint8_t *px, uint8_t r, uint8_t g, uint8_t b, uint8_t a)
{
    int dr = (int)px[0] - (int)r;
    int dg = (int)px[1] - (int)g;
    int db = (int)px[2] - (int)b;
    int da = (int)px[3] - (int)a;
    if (dr < 0) dr = -dr;
    if (dg < 0) dg = -dg;
    if (db < 0) db = -db;
    if (da < 0) da = -da;
    return dr <= 2 && dg <= 2 && db <= 2 && da <= 2;
}

static void test_d3d12_graphics_draw_and_rootsig(void)
{
    D12Fx_ f;
    LnvGpuShaderDesc vsd, ps_col_d, ps_tex_d;
    LnvGpuShader vs = {0}, ps_col = {0}, ps_tex = {0};
    LnvGpuPipeline pipe_solid = {0}, pipe_blend = {0}, pipe_tex = {0};
    LnvGpuSampler smp = {0};
    LnvGpuTexture rt = {0}, tex = {0};
    LnvGpuBuffer vb = {0}, ib = {0}, ub = {0}, rb = {0};
    LnvGpuVertexBufferLayout vbl = {sizeof(D12Vtx_), LNV_GPU_STEP_VERTEX};
    LnvGpuVertexAttribute attrs[2] = {
        {0u, LNV_GPU_VERTEX_FLOAT2, 0u, 0u},
        {1u, LNV_GPU_VERTEX_FLOAT2, 8u, 0u},
    };
    static const D12Vtx_ k_quad[4] = {
        {-1.0f, -1.0f, 0.0f, 1.0f},
        { 1.0f, -1.0f, 1.0f, 1.0f},
        { 1.0f,  1.0f, 1.0f, 0.0f},
        {-1.0f,  1.0f, 0.0f, 0.0f},
    };
    static const uint16_t k_idx[6] = {0u, 1u, 2u, 0u, 2u, 3u};
    static const uint8_t k_tex_px[2u * 2u * 4u] = {
        255u, 0u,   0u,   255u,   0u,   255u, 0u,   255u,
        0u,   0u,   255u, 255u,   255u, 255u, 0u,   255u,
    };
    LnvGpuTextureDesc td;
    LnvGpuBufferDesc bd;
    LnvGpuSamplerDesc sd;
    LnvGpuPipelineDesc pd;
    LnvGpuColorTarget ct;
    LnvGpuCommandBuffer *cmd = NULL;
    LnvGpuColorAttachment att;
    LnvGpuRenderPassDesc rp = lnv_gpu_render_pass_desc_default();
    LnvGpuBindGroupEntry binds[2];
    LnvGpuBindGroupDesc bgd;
    LnvGpuTextureRegion reg;
    LnvGpuTextureData init_td;
    D12Params_ p_base, p_blend;
    uint32_t frame;
    uint64_t allocs_before = 0u;
    uint8_t *px = NULL;

    LNV_REQUIRE(d12_fx_init_(&f));
    LNV_REQUIRE(lnv_shader_basic_vs_main(LNV_GPU_SHADER_DXIL, &vsd));
    LNV_REQUIRE(lnv_shader_basic_ps_color(LNV_GPU_SHADER_DXIL, &ps_col_d));
    LNV_REQUIRE(lnv_shader_basic_ps_tex(LNV_GPU_SHADER_DXIL, &ps_tex_d));
    LNV_REQUIRE(lnv_gpu_shader_create(f.dev, &vsd, &vs) == LNV_OK);
    LNV_REQUIRE(lnv_gpu_shader_create(f.dev, &ps_col_d, &ps_col) == LNV_OK);
    LNV_REQUIRE(lnv_gpu_shader_create(f.dev, &ps_tex_d, &ps_tex) == LNV_OK);

    /* Two pipelines with identical binding layout (solid + alpha blend) share the cached root sig. */
    memset(&ct, 0, sizeof(ct));
    ct.format = LNV_GPU_FORMAT_RGBA8_UNORM;
    memset(&pd, 0, sizeof(pd));
    pd.size = (uint32_t)sizeof(pd);
    pd.vertex_shader = vs;
    pd.fragment_shader = ps_col;
    pd.vertex_buffers = &vbl;
    pd.vertex_buffer_count = 1u;
    pd.attributes = attrs;
    pd.attribute_count = 2u;
    pd.color_targets = &ct;
    pd.color_target_count = 1u;
    pd.debug_name = "d12.solid";
    LNV_REQUIRE(lnv_gpu_pipeline_create(f.dev, &pd, &pipe_solid) == LNV_OK);

    ct.blend.enabled = true;
    ct.blend.src_color = LNV_GPU_BLEND_SRC_ALPHA;
    ct.blend.dst_color = LNV_GPU_BLEND_ONE_MINUS_SRC_ALPHA;
    ct.blend.src_alpha = LNV_GPU_BLEND_ONE;
    ct.blend.dst_alpha = LNV_GPU_BLEND_ONE_MINUS_SRC_ALPHA;
    pd.debug_name = "d12.blend";
    LNV_REQUIRE(lnv_gpu_pipeline_create(f.dev, &pd, &pipe_blend) == LNV_OK);

    ct.blend.enabled = false;
    pd.fragment_shader = ps_tex;
    pd.debug_name = "d12.tex";
    LNV_REQUIRE(lnv_gpu_pipeline_create(f.dev, &pd, &pipe_tex) == LNV_OK);

    memset(&sd, 0, sizeof(sd));
    sd.size = (uint32_t)sizeof(sd);
    sd.min_filter = LNV_GPU_FILTER_NEAREST;
    sd.mag_filter = LNV_GPU_FILTER_NEAREST;
    sd.mip_filter = LNV_GPU_FILTER_NEAREST;
    sd.address_u = LNV_GPU_ADDRESS_CLAMP_TO_EDGE;
    sd.address_v = LNV_GPU_ADDRESS_CLAMP_TO_EDGE;
    sd.address_w = LNV_GPU_ADDRESS_CLAMP_TO_EDGE;
    LNV_REQUIRE(lnv_gpu_sampler_create(f.dev, &sd, &smp) == LNV_OK);

    memset(&td, 0, sizeof(td));
    td.size = (uint32_t)sizeof(td);
    td.format = LNV_GPU_FORMAT_RGBA8_UNORM;
    td.width = 64u;
    td.height = 64u;
    td.usage = LNV_GPU_TEXTURE_RENDER_TARGET | LNV_GPU_TEXTURE_COPY_SRC;
    LNV_REQUIRE(lnv_gpu_texture_create(f.dev, &td, NULL, &rt) == LNV_OK);

    td.width = 2u;
    td.height = 2u;
    td.usage = LNV_GPU_TEXTURE_SAMPLED;
    memset(&init_td, 0, sizeof(init_td));
    init_td.data = k_tex_px;
    init_td.row_pitch = 8u;
    LNV_REQUIRE(lnv_gpu_texture_create(f.dev, &td, &init_td, &tex) == LNV_OK);

    memset(&bd, 0, sizeof(bd));
    bd.size = (uint32_t)sizeof(bd);
    bd.byte_size = sizeof(k_quad);
    bd.usage = LNV_GPU_BUFFER_VERTEX;
    bd.memory = LNV_GPU_MEMORY_GPU;
    LNV_REQUIRE(lnv_gpu_buffer_create(f.dev, &bd, k_quad, &vb) == LNV_OK);

    bd.byte_size = sizeof(k_idx);
    bd.usage = LNV_GPU_BUFFER_INDEX;
    LNV_REQUIRE(lnv_gpu_buffer_create(f.dev, &bd, k_idx, &ib) == LNV_OK);

    bd.byte_size = 512u;
    bd.usage = LNV_GPU_BUFFER_UNIFORM | LNV_GPU_BUFFER_COPY_DST;
    bd.memory = LNV_GPU_MEMORY_GPU;
    LNV_REQUIRE(lnv_gpu_buffer_create(f.dev, &bd, NULL, &ub) == LNV_OK);

    bd.byte_size = 64u * 256u;
    bd.usage = LNV_GPU_BUFFER_COPY_DST;
    bd.memory = LNV_GPU_MEMORY_READBACK;
    LNV_REQUIRE(lnv_gpu_buffer_create(f.dev, &bd, NULL, &rb) == LNV_OK);

    memset(&p_base, 0, sizeof(p_base));
    p_base.color[0] = 0.0f; p_base.color[1] = 0.0f; p_base.color[2] = 1.0f; p_base.color[3] = 1.0f;
    memset(&p_blend, 0, sizeof(p_blend));
    p_blend.color[0] = 1.0f; p_blend.color[1] = 0.0f; p_blend.color[2] = 0.0f; p_blend.color[3] = 0.5f;

    /* Run 20 frames: verify pixel output on frame 1 and zero heap allocations in steady state. */
    for (frame = 0u; frame < 20u; ++frame) {
        if (frame == 4u) allocs_before = f.alloc.alloc_count;

        LNV_REQUIRE(lnv_gpu_begin_frame(f.dev, NULL) == LNV_OK);
        LNV_CHECK_OK(lnv_gpu_buffer_update(f.dev, ub, 0u, &p_base, sizeof(p_base)));
        LNV_CHECK_OK(lnv_gpu_buffer_update(f.dev, ub, 256u, &p_blend, sizeof(p_blend)));
        LNV_REQUIRE(lnv_gpu_acquire_command_buffer(f.dev, &cmd) == LNV_OK);

        memset(&att, 0, sizeof(att));
        att.texture = rt;
        att.load = LNV_GPU_LOAD_CLEAR;
        att.clear[3] = 1.0f;
        rp.color = &att;
        rp.color_count = 1u;
        lnv_gpu_cmd_begin_render_pass(cmd, &rp);

        /* 1. Fullscreen solid blue quad (shared VS/PS b0). */
        lnv_gpu_cmd_set_pipeline(cmd, pipe_solid);
        lnv_gpu_cmd_set_vertex_buffer(cmd, 0u, vb, 0u);
        lnv_gpu_cmd_set_index_buffer(cmd, ib, LNV_GPU_INDEX_U16, 0u);
        memset(binds, 0, sizeof(binds));
        binds[0].binding = 0u;
        binds[0].buffer = ub;
        binds[0].offset = 0u;
        binds[0].range = sizeof(p_base);
        bgd.entries = binds;
        bgd.entry_count = 1u;
        lnv_gpu_cmd_set_bind_group(cmd, 0u, &bgd);
        lnv_gpu_cmd_draw_indexed(cmd, 6u, 1u, 0u, 0, 0u);

        /* 2. Top-left 32x32 scissored 50% red blend over blue -> ~(128, 0, 128, 255). */
        lnv_gpu_cmd_set_pipeline(cmd, pipe_blend);
        lnv_gpu_cmd_set_scissor(cmd, 0u, 0u, 32u, 32u);
        binds[0].offset = 256u;
        lnv_gpu_cmd_set_bind_group(cmd, 0u, &bgd);
        lnv_gpu_cmd_draw_indexed(cmd, 6u, 1u, 0u, 0, 0u);

        /* 3. Bottom-right 32x32 viewport textured 2x2 quad (R, G / B, Y). */
        lnv_gpu_cmd_set_pipeline(cmd, pipe_tex);
        lnv_gpu_cmd_set_viewport(cmd, 32.0f, 32.0f, 32.0f, 32.0f, 0.0f, 1.0f);
        lnv_gpu_cmd_set_scissor(cmd, 32u, 32u, 32u, 32u);
        binds[0].offset = 0u;
        lnv_gpu_cmd_set_bind_group(cmd, 0u, &bgd);
        memset(binds, 0, sizeof(binds));
        binds[0].binding = 0u;
        binds[0].texture = tex;
        binds[1].binding = 1u;
        binds[1].sampler = smp;
        bgd.entries = binds;
        bgd.entry_count = 2u;
        lnv_gpu_cmd_set_bind_group(cmd, 1u, &bgd);
        lnv_gpu_cmd_draw_indexed(cmd, 6u, 1u, 0u, 0, 0u);

        lnv_gpu_cmd_end_render_pass(cmd);

        if (frame == 0u) {
            memset(&reg, 0, sizeof(reg));
            reg.width = 64u;
            reg.height = 64u;
            lnv_gpu_cmd_copy_texture_to_buffer(cmd, rt, &reg, rb, 0u, 256u);
        }
        LNV_CHECK_OK(lnv_gpu_submit(f.dev, cmd));
        LNV_CHECK_OK(lnv_gpu_end_frame(f.dev));
    }
    LNV_CHECK_EQ_U64(f.alloc.alloc_count, allocs_before);

    LNV_CHECK_OK(lnv_gpu_wait_idle(f.dev));
    px = (uint8_t *)malloc(64u * 256u);
    LNV_REQUIRE(px != NULL);
    LNV_REQUIRE(lnv_gpu_buffer_read(f.dev, rb, 0u, px, 64u * 256u) == LNV_OK);
    /* Top-left (16, 16): blended purple ~(128, 0, 128, 255). */
    LNV_CHECK(d12_px_near_(px + 16u * 256u + 16u * 4u, 128u, 0u, 128u, 255u));
    /* Top-right (48, 16): solid blue (0, 0, 255, 255). */
    LNV_CHECK(d12_px_near_(px + 16u * 256u + 48u * 4u, 0u, 0u, 255u, 255u));
    /* Bottom-right texture quadrants: TL=(40,40) red, TR=(56,40) green, BL=(40,56) blue, BR=(56,56) yellow. */
    LNV_CHECK(d12_px_near_(px + 40u * 256u + 40u * 4u, 255u, 0u, 0u, 255u));
    LNV_CHECK(d12_px_near_(px + 40u * 256u + 56u * 4u, 0u, 255u, 0u, 255u));
    LNV_CHECK(d12_px_near_(px + 56u * 256u + 40u * 4u, 0u, 0u, 255u, 255u));
    LNV_CHECK(d12_px_near_(px + 56u * 256u + 56u * 4u, 255u, 255u, 0u, 255u));
    free(px);

    lnv_gpu_buffer_destroy(f.dev, rb);
    lnv_gpu_buffer_destroy(f.dev, ub);
    lnv_gpu_buffer_destroy(f.dev, ib);
    lnv_gpu_buffer_destroy(f.dev, vb);
    lnv_gpu_texture_destroy(f.dev, tex);
    lnv_gpu_texture_destroy(f.dev, rt);
    lnv_gpu_sampler_destroy(f.dev, smp);
    lnv_gpu_pipeline_destroy(f.dev, pipe_tex);
    lnv_gpu_pipeline_destroy(f.dev, pipe_blend);
    lnv_gpu_pipeline_destroy(f.dev, pipe_solid);
    lnv_gpu_shader_destroy(f.dev, ps_tex);
    lnv_gpu_shader_destroy(f.dev, ps_col);
    lnv_gpu_shader_destroy(f.dev, vs);
    d12_fx_destroy_(&f);
}

LNV_TEST_SUITE(gpu_d3d12) = {
    {"gpu.d3d12.device_and_caps", test_d3d12_device_and_caps},
    {"gpu.d3d12.buffers_upload_readback", test_d3d12_buffers_upload_readback},
    {"gpu.d3d12.textures_clear_and_copies", test_d3d12_textures_clear_and_copies},
    {"gpu.d3d12.swapchain", test_d3d12_swapchain},
    {"gpu.d3d12.timing", test_d3d12_timing},
    {"gpu.d3d12.sampler_dedup_and_limit", test_d3d12_sampler_dedup_and_limit},
    {"gpu.d3d12.graphics_draw_and_rootsig", test_d3d12_graphics_draw_and_rootsig},
};
LNV_TEST_SUITE_COUNT(gpu_d3d12);
