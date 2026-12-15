/*
 * Tests: Direct3D 12 backend (T6-GPU-02 Part 2, ADR-0019).
 * SPDX-License-Identifier: MIT
 *
 * Covers device/adapter selection, D3D12MA + LnvAllocator integration, per-frame command
 * allocators & monotonic fence synchronization, GPU/UPLOAD/READBACK buffers, 2D & 2D_ARRAY
 * textures + Placed RT DiscardResource initialization, copy commands, Flip-Discard swapchain
 * (acquire, clear pass, present, waitable pacing, resize, minimize), GPU timestamp queries,
 * and DXIL shader containers.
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

static void test_d3d12_shaders_and_part3_errors(void)
{
    D12Fx_ f;
    LnvGpuShaderDesc vsd, psd;
    LnvGpuShader vs = {0}, ps = {0};
    LnvGpuSamplerDesc sd;
    LnvGpuSampler smp = {0};
    LnvGpuColorTarget ct;
    LnvGpuPipelineDesc pd;
    LnvGpuPipeline pipe = {0};

    LNV_REQUIRE(d12_fx_init_(&f));
    LNV_REQUIRE(lnv_shader_basic_vs_main(LNV_GPU_SHADER_DXIL, &vsd));
    LNV_REQUIRE(lnv_shader_basic_ps_color(LNV_GPU_SHADER_DXIL, &psd));
    LNV_CHECK_OK(lnv_gpu_shader_create(f.dev, &vsd, &vs));
    LNV_CHECK_OK(lnv_gpu_shader_create(f.dev, &psd, &ps));

    memset(&sd, 0, sizeof(sd));
    sd.size = (uint32_t)sizeof(sd);
    LNV_CHECK_EQ_INT(lnv_gpu_sampler_create(f.dev, &sd, &smp), LNV_ERR_NOT_IMPLEMENTED);

    memset(&ct, 0, sizeof(ct));
    ct.format = LNV_GPU_FORMAT_RGBA8_UNORM;
    memset(&pd, 0, sizeof(pd));
    pd.size = (uint32_t)sizeof(pd);
    pd.vertex_shader = vs;
    pd.fragment_shader = ps;
    pd.color_targets = &ct;
    pd.color_target_count = 1u;
    LNV_CHECK_EQ_INT(lnv_gpu_pipeline_create(f.dev, &pd, &pipe), LNV_ERR_NOT_IMPLEMENTED);

    lnv_gpu_shader_destroy(f.dev, vs);
    lnv_gpu_shader_destroy(f.dev, ps);
    d12_fx_destroy_(&f);
}

LNV_TEST_SUITE(gpu_d3d12) = {
    {"gpu.d3d12.device_and_caps", test_d3d12_device_and_caps},
    {"gpu.d3d12.buffers_upload_readback", test_d3d12_buffers_upload_readback},
    {"gpu.d3d12.textures_clear_and_copies", test_d3d12_textures_clear_and_copies},
    {"gpu.d3d12.swapchain", test_d3d12_swapchain},
    {"gpu.d3d12.timing", test_d3d12_timing},
    {"gpu.d3d12.shaders_and_part3_errors", test_d3d12_shaders_and_part3_errors},
};
LNV_TEST_SUITE_COUNT(gpu_d3d12);
