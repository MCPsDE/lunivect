/*
 * baseline-d3d11 - the reference program of the benchmarks (docs/performance/01-budget.md §2:
 * "window + device + clear"): a Win32 window, a D3D11 device and a flip-model swapchain that is
 * cleared. No Lunivect code. B-MEM reports Lunivect's increment over it; B-START and B-SIZE
 * compare against it. Windows only.
 * SPDX-License-Identifier: MIT
 *
 * Behaves like hello-quad so the numbers are comparable:
 *   --frames N    render continuously and quit after N frames
 *   --seconds N   render once, then sleep in GetMessage (on demand, like an idle Lunivect app) and
 *                 quit after N seconds
 *   --software    WARP instead of the hardware adapter
 * Prints "baseline: first frame presented" right after the first Present (B-START's marker) and
 * "baseline: <n> frames" on exit.
 */
#ifndef WIN32_LEAN_AND_MEAN
#  define WIN32_LEAN_AND_MEAN
#endif
#ifndef COBJMACROS
#  define COBJMACROS
#endif
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_6.h>
#include "bench_vram_win.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int64_t g_qpc_freq;

static int64_t qpc_now_ns(void)
{
    LARGE_INTEGER c;
    int64_t whole, rem;
    if (g_qpc_freq == 0) {
        LARGE_INTEGER f;
        (void)QueryPerformanceFrequency(&f);
        g_qpc_freq = (int64_t)f.QuadPart;
    }
    (void)QueryPerformanceCounter(&c);
    whole = (int64_t)c.QuadPart / g_qpc_freq;
    rem = (int64_t)c.QuadPart % g_qpc_freq;
    return whole * 1000000000LL + (rem * 1000000000LL) / g_qpc_freq;
}

typedef enum AdapterMode {
    ADAPTER_MODE_NULL = 0,
    ADAPTER_MODE_HIGH_PERF = 1,
    ADAPTER_MODE_WARP = 2
} AdapterMode;

typedef struct StartupTimings {
    bool enabled;
    bool has_proc_create;
    AdapterMode adapter_mode;
    int64_t proc_to_main_ns;
    int64_t t_main;
    int64_t t_window;
    int64_t t_dxgi_factory;
    int64_t t_adapter_enum;
    int64_t t_gpu_device;
    int64_t t_swapchain;
    int64_t t_present;
} StartupTimings;

static StartupTimings g_st;

typedef struct Baseline {
    HWND hwnd;
    ID3D11Device *device;
    ID3D11DeviceContext *context;
    IDXGISwapChain1 *swapchain;
    ID3D11RenderTargetView *rtv;
    UINT width, height;
    bool dirty, resized, quit;
    unsigned long long frames;
} Baseline;

static Baseline g_b;

static LRESULT CALLBACK wndproc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_CLOSE:
    case WM_TIMER:
        g_b.quit = true;
        return 0;
    case WM_SIZE:
        if (LOWORD(lp) > 0 && HIWORD(lp) > 0) {
            g_b.width = LOWORD(lp);
            g_b.height = HIWORD(lp);
            g_b.resized = true;
            g_b.dirty = true;
        }
        return 0;
    case WM_PAINT:
        ValidateRect(hwnd, NULL);
        g_b.dirty = true;
        return 0;
    default:
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
}

static const char *adapter_mode_name(AdapterMode mode)
{
    switch (mode) {
    case ADAPTER_MODE_HIGH_PERF: return "high-perf";
    case ADAPTER_MODE_WARP: return "warp";
    default: return "null";
    }
}

static bool create(AdapterMode mode)
{
    WNDCLASSW wc;
    RECT r = {0, 0, 640, 480};
    IDXGIDevice *dxgi = NULL;
    IDXGIAdapter *adapter = NULL;
    IDXGIAdapter *chosen = NULL;
    IDXGIFactory2 *factory = NULL;
    IDXGIFactory6 *factory6 = NULL;
    DXGI_SWAP_CHAIN_DESC1 sd;
    ID3D11Texture2D *back = NULL;
    HRESULT hr = S_OK;
    memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = wndproc;
    wc.hInstance = GetModuleHandleW(NULL);
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.lpszClassName = L"LunivectBaselineD3D11";
    (void)RegisterClassW(&wc);
    (void)AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
    g_b.hwnd = CreateWindowExW(0, wc.lpszClassName, L"Lunivect benchmark baseline (D3D11 clear)", WS_OVERLAPPEDWINDOW,
                               CW_USEDEFAULT, CW_USEDEFAULT, r.right - r.left, r.bottom - r.top, NULL, NULL, wc.hInstance, NULL);
    if (g_b.hwnd == NULL) return false;
    GetClientRect(g_b.hwnd, &r);
    g_b.width = (UINT)(r.right - r.left);
    g_b.height = (UINT)(r.bottom - r.top);
    g_st.t_window = qpc_now_ns();
    g_st.t_dxgi_factory = g_st.t_window;
    g_st.t_adapter_enum = g_st.t_window;
    if (mode == ADAPTER_MODE_HIGH_PERF) {
        hr = CreateDXGIFactory2(0u, &IID_IDXGIFactory6, (void **)&factory6);
        g_st.t_dxgi_factory = qpc_now_ns();
        if (SUCCEEDED(hr)) {
            hr = IDXGIFactory6_EnumAdapterByGpuPreference(
                factory6, 0u, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, &IID_IDXGIAdapter, (void **)&chosen);
        }
        g_st.t_adapter_enum = qpc_now_ns();
        if (SUCCEEDED(hr) && chosen != NULL) {
            hr = D3D11CreateDevice(chosen, D3D_DRIVER_TYPE_UNKNOWN, NULL, 0, NULL, 0,
                                   D3D11_SDK_VERSION, &g_b.device, NULL, &g_b.context);
        } else {
            hr = D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, NULL, 0,
                                   D3D11_SDK_VERSION, &g_b.device, NULL, &g_b.context);
        }
    } else {
        D3D_DRIVER_TYPE drv = (mode == ADAPTER_MODE_WARP) ? D3D_DRIVER_TYPE_WARP : D3D_DRIVER_TYPE_HARDWARE;
        hr = D3D11CreateDevice(NULL, drv, NULL, 0, NULL, 0,
                               D3D11_SDK_VERSION, &g_b.device, NULL, &g_b.context);
    }
    if (chosen != NULL) IDXGIAdapter_Release(chosen);
    if (factory6 != NULL) IDXGIFactory6_Release(factory6);
    if (SUCCEEDED(hr)) hr = ID3D11Device_QueryInterface(g_b.device, &IID_IDXGIDevice, (void **)&dxgi);
    if (SUCCEEDED(hr)) hr = IDXGIDevice_GetAdapter(dxgi, &adapter);
    if (SUCCEEDED(hr)) hr = IDXGIAdapter_GetParent(adapter, &IID_IDXGIFactory2, (void **)&factory);
    g_st.t_gpu_device = qpc_now_ns();
    memset(&sd, 0, sizeof(sd));
    sd.Width = g_b.width;
    sd.Height = g_b.height;
    sd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    sd.SampleDesc.Count = 1;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.BufferCount = 2;
    sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    if (SUCCEEDED(hr)) hr = IDXGIFactory2_CreateSwapChainForHwnd(factory, (IUnknown *)g_b.device, g_b.hwnd, &sd, NULL, NULL, &g_b.swapchain);
    if (SUCCEEDED(hr)) hr = IDXGISwapChain1_GetBuffer(g_b.swapchain, 0, &IID_ID3D11Texture2D, (void **)&back);
    if (SUCCEEDED(hr)) hr = ID3D11Device_CreateRenderTargetView(g_b.device, (ID3D11Resource *)back, NULL, &g_b.rtv);
    if (back != NULL) ID3D11Texture2D_Release(back);
    if (factory != NULL) IDXGIFactory2_Release(factory);
    if (adapter != NULL) IDXGIAdapter_Release(adapter);
    if (dxgi != NULL) IDXGIDevice_Release(dxgi);
    if (FAILED(hr)) return false;
    ShowWindow(g_b.hwnd, SW_SHOW);
    g_st.t_swapchain = qpc_now_ns();
    g_b.resized = false;
    g_b.dirty = true;
    return true;
}

static bool render(void)
{
    static const float obsidian[4] = {0.0745f, 0.0941f, 0.1255f, 1.0f};
    if (g_b.resized) {
        ID3D11Texture2D *back = NULL;
        ID3D11DeviceContext_OMSetRenderTargets(g_b.context, 0, NULL, NULL);
        ID3D11RenderTargetView_Release(g_b.rtv);
        g_b.rtv = NULL;
        if (FAILED(IDXGISwapChain1_ResizeBuffers(g_b.swapchain, 0, g_b.width, g_b.height, DXGI_FORMAT_UNKNOWN, 0)) ||
            FAILED(IDXGISwapChain1_GetBuffer(g_b.swapchain, 0, &IID_ID3D11Texture2D, (void **)&back)) ||
            FAILED(ID3D11Device_CreateRenderTargetView(g_b.device, (ID3D11Resource *)back, NULL, &g_b.rtv))) {
            if (back != NULL) ID3D11Texture2D_Release(back);
            return false;
        }
        ID3D11Texture2D_Release(back);
        g_b.resized = false;
    }
    ID3D11DeviceContext_ClearRenderTargetView(g_b.context, g_b.rtv, obsidian);
    if (FAILED(IDXGISwapChain1_Present(g_b.swapchain, 1, 0))) return false;
    if (++g_b.frames == 1) {
        g_st.t_present = qpc_now_ns();
        if (g_st.enabled) {
            double proc_ms = g_st.has_proc_create ? (double)g_st.proc_to_main_ns * 1e-6 : -1.0;
            double win_ms = (double)(g_st.t_window - g_st.t_main) * 1e-6;
            double dev_ms = (double)(g_st.t_gpu_device - g_st.t_window) * 1e-6;
            double sc_ms = (double)(g_st.t_swapchain - g_st.t_gpu_device) * 1e-6;
            double pres_ms = (double)(g_st.t_present - g_st.t_swapchain) * 1e-6;
            double main_to_pres_ms = (double)(g_st.t_present - g_st.t_main) * 1e-6;
            double total_ms = g_st.has_proc_create ? (proc_ms + main_to_pres_ms) : -1.0;
            printf("startup_timings: proc_to_main_ms=%.3f platform_init_ms=0.000 gpu_device_ms=%.3f "
                   "app_setup_ms=0.000 window_create_ms=%.3f swapchain_create_ms=%.3f "
                   "first_present_ms=%.3f main_to_present_ms=%.3f total_ms=%.3f\n",
                   proc_ms, dev_ms, win_ms, sc_ms, pres_ms, main_to_pres_ms, total_ms);
            {
                double fac_ms = (double)(g_st.t_dxgi_factory - g_st.t_window) * 1e-6;
                double enum_ms = (double)(g_st.t_adapter_enum - g_st.t_dxgi_factory) * 1e-6;
                double d3d_ms = (double)(g_st.t_gpu_device - g_st.t_adapter_enum) * 1e-6;
                printf("adapter_timings: mode=%s dxgi_factory_ms=%.3f adapter_enum_ms=%.3f "
                       "d3d11_create_ms=%.3f total_gpu_ms=%.3f\n",
                       adapter_mode_name(g_st.adapter_mode), fac_ms, enum_ms, d3d_ms, dev_ms);
            }
        }
        printf("baseline: first frame presented\n");
        fflush(stdout);
    }
    g_b.dirty = false;
    return true;
}

int main(int argc, char **argv)
{
    unsigned long long max_frames = 0;
    double seconds = 0.0;
    AdapterMode adapter_mode = ADAPTER_MODE_NULL;
    int arg, code = 0;
    memset(&g_st, 0, sizeof(g_st));
    g_st.t_main = qpc_now_ns();
    {
        FILETIME ft_create, ft_exit, ft_kernel, ft_user, ft_now;
        GetSystemTimePreciseAsFileTime(&ft_now);
        if (GetProcessTimes(GetCurrentProcess(), &ft_create, &ft_exit, &ft_kernel, &ft_user)) {
            uint64_t now_100ns = ((uint64_t)ft_now.dwHighDateTime << 32) | (uint64_t)ft_now.dwLowDateTime;
            uint64_t create_100ns = ((uint64_t)ft_create.dwHighDateTime << 32) | (uint64_t)ft_create.dwLowDateTime;
            g_st.proc_to_main_ns = now_100ns >= create_100ns ? (int64_t)((now_100ns - create_100ns) * 100ULL) : 0;
            g_st.has_proc_create = true;
        }
    }
    for (arg = 1; arg < argc; ++arg) {
        if (strcmp(argv[arg], "--software") == 0) adapter_mode = ADAPTER_MODE_WARP;
        else if (strcmp(argv[arg], "--adapter-mode") == 0 && arg + 1 < argc) {
            const char *m = argv[++arg];
            if (strcmp(m, "null") == 0) adapter_mode = ADAPTER_MODE_NULL;
            else if (strcmp(m, "high-perf") == 0) adapter_mode = ADAPTER_MODE_HIGH_PERF;
            else if (strcmp(m, "warp") == 0) adapter_mode = ADAPTER_MODE_WARP;
            else {
                fprintf(stderr, "baseline: unknown --adapter-mode '%s' (expected null|high-perf|warp)\n", m);
                return 2;
            }
        }
        else if (strcmp(argv[arg], "--startup-timings") == 0) g_st.enabled = true;
        else if (strcmp(argv[arg], "--frames") == 0 && arg + 1 < argc) max_frames = strtoull(argv[++arg], NULL, 10);
        else if (strcmp(argv[arg], "--seconds") == 0 && arg + 1 < argc) seconds = strtod(argv[++arg], NULL);
        else {
            fprintf(stderr, "usage: baseline-d3d11 [--frames N | --seconds N] [--software | --adapter-mode null|high-perf|warp] [--startup-timings]\n");
            return 2;
        }
    }
    g_st.adapter_mode = adapter_mode;
    if (!create(adapter_mode)) {
        fprintf(stderr, "baseline: could not create the window, device or swapchain\n");
        return 1;
    }
    if (seconds > 0.0) (void)SetTimer(g_b.hwnd, 1, (UINT)(seconds * 1000.0), NULL);
    while (!g_b.quit) {
        MSG msg;
        bool continuous = seconds <= 0.0;
        if (!continuous && !g_b.dirty) {
            if (GetMessageW(&msg, NULL, 0, 0) <= 0) break;   /* sleep until something happens */
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (g_b.quit) break;
        if ((continuous || g_b.dirty) && !render()) {
            code = 1;
            break;
        }
        if (max_frames != 0 && g_b.frames >= max_frames) break;
    }
    {
        IDXGIDevice *dxgi = NULL;
        IDXGIAdapter *adapter = NULL;
        BenchVramInfo vram;
        if (g_b.device != NULL &&
            SUCCEEDED(ID3D11Device_QueryInterface(g_b.device, &IID_IDXGIDevice, (void **)&dxgi)) &&
            SUCCEEDED(IDXGIDevice_GetAdapter(dxgi, &adapter))) {
            if (bench_vram_query_adapter(adapter, &vram)) bench_vram_print(&vram);
        }
        if (adapter != NULL) IDXGIAdapter_Release(adapter);
        if (dxgi != NULL) IDXGIDevice_Release(dxgi);
    }
    printf("baseline: %llu frames\n", g_b.frames);
    if (g_b.rtv != NULL) ID3D11RenderTargetView_Release(g_b.rtv);
    if (g_b.swapchain != NULL) IDXGISwapChain1_Release(g_b.swapchain);
    if (g_b.context != NULL) ID3D11DeviceContext_Release(g_b.context);
    if (g_b.device != NULL) ID3D11Device_Release(g_b.device);
    DestroyWindow(g_b.hwnd);
    return code;
}
