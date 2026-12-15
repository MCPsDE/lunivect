/*
 * Lunivect GPU - D3D12 SM 6.0 DXIL PSO load smoke test (T6-GPU-02 Part 1, ADR-0019 §5.2 gate).
 * SPDX-License-Identifier: MIT
 *
 * Verifies that SM 6.0 DXIL blobs produced by the pinned DXC 1.9.2609 toolchain (without dxil.dll)
 * are accepted by ID3D12Device::CreateGraphicsPipelineState and CreateComputePipelineState on both
 * WARP and (when present) a retail hardware D3D12 adapter supporting Shader Model 6.0.
 * Pure C17 COBJMACROS with explicit IID_* constants (no __uuidof / IID_PPV_ARGS).
 */
#ifndef COBJMACROS
#  define COBJMACROS
#endif
#ifndef WIN32_LEAN_AND_MEAN
#  define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#  define NOMINMAX
#endif

#include <d3d12.h>
#include <dxgi1_4.h>
#include <stdio.h>
#include <string.h>

/* Enable DXIL bytecode inclusion in generated basic.h for this smoke TU only. */
#ifndef LNV_GPU_HAS_D3D12
#  define LNV_GPU_HAS_D3D12 1
#endif
#include "shaders/generated/basic.h"

typedef HRESULT(WINAPI *PfnD3D12SerializeRootSignature)(const D3D12_ROOT_SIGNATURE_DESC *, D3D_ROOT_SIGNATURE_VERSION,
                                                         ID3DBlob **, ID3DBlob **);

static int verify_device_dxil_(ID3D12Device *dev, PfnD3D12SerializeRootSignature pfn_ser, const char *label,
                               int required)
{
    D3D12_FEATURE_DATA_SHADER_MODEL sm;
    LnvGpuShaderDesc vs_desc, ps_desc, cs_desc;
    HRESULT hr;

    memset(&sm, 0, sizeof(sm));
    sm.HighestShaderModel = D3D_SHADER_MODEL_6_0;
    hr = ID3D12Device_CheckFeatureSupport(dev, D3D12_FEATURE_SHADER_MODEL, &sm, (UINT)sizeof(sm));
    if (FAILED(hr) || sm.HighestShaderModel < D3D_SHADER_MODEL_6_0) {
        if (required) {
            printf("gpu.d3d12.dxil_smoke: FAILED: %s lacks Shader Model 6.0 (hr=0x%08lX, sm=0x%x)\n", label,
                   (unsigned long)hr, (unsigned)sm.HighestShaderModel);
            return 1;
        }
        printf("gpu.d3d12.dxil_smoke: %s lacks Shader Model 6.0 (hr=0x%08lX, sm=0x%x); skipping\n", label,
               (unsigned long)hr, (unsigned)sm.HighestShaderModel);
        return 0;
    }

    if (!lnv_shader_basic_vs_main(LNV_GPU_SHADER_DXIL, &vs_desc) || vs_desc.code == NULL || vs_desc.code_size < 32u ||
        !lnv_shader_basic_ps_color(LNV_GPU_SHADER_DXIL, &ps_desc) || ps_desc.code == NULL || ps_desc.code_size < 32u ||
        !lnv_shader_basic_cs_fill(LNV_GPU_SHADER_DXIL, &cs_desc) || cs_desc.code == NULL || cs_desc.code_size < 32u) {
        printf("gpu.d3d12.dxil_smoke: FAILED: missing DXIL bytecode in basic.h\n");
        return 1;
    }

    /* 1. Graphics PSO: vs_main + ps_color (both use cbuffer Params : register(b0)). */
    {
        D3D12_DESCRIPTOR_RANGE range_vs;
        D3D12_DESCRIPTOR_RANGE range_ps;
        D3D12_ROOT_PARAMETER params[2];
        D3D12_ROOT_SIGNATURE_DESC rsd;
        ID3DBlob *rs_blob = NULL;
        ID3DBlob *err_blob = NULL;
        ID3D12RootSignature *rs = NULL;
        D3D12_INPUT_ELEMENT_DESC inputs[2];
        D3D12_GRAPHICS_PIPELINE_STATE_DESC gpso;
        ID3D12PipelineState *pso = NULL;

        memset(&range_vs, 0, sizeof(range_vs));
        range_vs.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_CBV;
        range_vs.NumDescriptors = 1u;
        range_vs.BaseShaderRegister = 0u;
        range_vs.OffsetInDescriptorsFromTableStart = 0u;

        range_ps = range_vs;

        memset(params, 0, sizeof(params));
        params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        params[0].DescriptorTable.NumDescriptorRanges = 1u;
        params[0].DescriptorTable.pDescriptorRanges = &range_vs;
        params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_VERTEX;

        params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        params[1].DescriptorTable.NumDescriptorRanges = 1u;
        params[1].DescriptorTable.pDescriptorRanges = &range_ps;
        params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

        memset(&rsd, 0, sizeof(rsd));
        rsd.NumParameters = 2u;
        rsd.pParameters = params;
        rsd.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;

        hr = pfn_ser(&rsd, D3D_ROOT_SIGNATURE_VERSION_1_0, &rs_blob, &err_blob);
        if (err_blob != NULL) ID3D10Blob_Release(err_blob);
        if (FAILED(hr) || rs_blob == NULL) {
            printf("gpu.d3d12.dxil_smoke: %s SerializeRootSignature(gfx) failed (0x%08lX)\n", label, (unsigned long)hr);
            return 1;
        }
        hr = ID3D12Device_CreateRootSignature(dev, 0u, ID3D10Blob_GetBufferPointer(rs_blob),
                                              ID3D10Blob_GetBufferSize(rs_blob), &IID_ID3D12RootSignature,
                                              (void **)&rs);
        ID3D10Blob_Release(rs_blob);
        if (FAILED(hr) || rs == NULL) {
            printf("gpu.d3d12.dxil_smoke: %s CreateRootSignature(gfx) failed (0x%08lX)\n", label, (unsigned long)hr);
            return 1;
        }

        memset(inputs, 0, sizeof(inputs));
        inputs[0].SemanticName = "TEXCOORD";
        inputs[0].SemanticIndex = 0u;
        inputs[0].Format = DXGI_FORMAT_R32G32_FLOAT;
        inputs[0].AlignedByteOffset = 0u;
        inputs[0].InputSlotClass = D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA;
        inputs[1].SemanticName = "TEXCOORD";
        inputs[1].SemanticIndex = 1u;
        inputs[1].Format = DXGI_FORMAT_R32G32_FLOAT;
        inputs[1].AlignedByteOffset = 8u;
        inputs[1].InputSlotClass = D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA;

        memset(&gpso, 0, sizeof(gpso));
        gpso.pRootSignature = rs;
        gpso.VS.pShaderBytecode = vs_desc.code;
        gpso.VS.BytecodeLength = vs_desc.code_size;
        gpso.PS.pShaderBytecode = ps_desc.code;
        gpso.PS.BytecodeLength = ps_desc.code_size;
        gpso.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
        gpso.SampleMask = UINT_MAX;
        gpso.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
        gpso.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        gpso.InputLayout.pInputElementDescs = inputs;
        gpso.InputLayout.NumElements = 2u;
        gpso.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        gpso.NumRenderTargets = 1u;
        gpso.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
        gpso.SampleDesc.Count = 1u;

        hr = ID3D12Device_CreateGraphicsPipelineState(dev, &gpso, &IID_ID3D12PipelineState, (void **)&pso);
        if (FAILED(hr) || pso == NULL) {
            printf("gpu.d3d12.dxil_smoke: %s CreateGraphicsPipelineState(SM 6.0 DXIL) FAILED (0x%08lX)\n", label,
                   (unsigned long)hr);
            ID3D12RootSignature_Release(rs);
            return 1;
        }
        ID3D12PipelineState_Release(pso);
        ID3D12RootSignature_Release(rs);
    }

    /* 2. Compute PSO: cs_fill (uses in_buf : t4, out_buf : u0, out_tex : u1). */
    {
        D3D12_DESCRIPTOR_RANGE ranges[2];
        D3D12_ROOT_PARAMETER param;
        D3D12_ROOT_SIGNATURE_DESC rsd;
        ID3DBlob *rs_blob = NULL;
        ID3DBlob *err_blob = NULL;
        ID3D12RootSignature *rs = NULL;
        D3D12_COMPUTE_PIPELINE_STATE_DESC cpso;
        ID3D12PipelineState *pso = NULL;

        memset(ranges, 0, sizeof(ranges));
        ranges[0].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
        ranges[0].NumDescriptors = 1u;
        ranges[0].BaseShaderRegister = 4u;
        ranges[0].OffsetInDescriptorsFromTableStart = 0u;

        ranges[1].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
        ranges[1].NumDescriptors = 2u;
        ranges[1].BaseShaderRegister = 0u;
        ranges[1].OffsetInDescriptorsFromTableStart = 1u;

        memset(&param, 0, sizeof(param));
        param.ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        param.DescriptorTable.NumDescriptorRanges = 2u;
        param.DescriptorTable.pDescriptorRanges = ranges;
        param.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

        memset(&rsd, 0, sizeof(rsd));
        rsd.NumParameters = 1u;
        rsd.pParameters = &param;

        hr = pfn_ser(&rsd, D3D_ROOT_SIGNATURE_VERSION_1_0, &rs_blob, &err_blob);
        if (err_blob != NULL) ID3D10Blob_Release(err_blob);
        if (FAILED(hr) || rs_blob == NULL) {
            printf("gpu.d3d12.dxil_smoke: %s SerializeRootSignature(cs) failed (0x%08lX)\n", label, (unsigned long)hr);
            return 1;
        }
        hr = ID3D12Device_CreateRootSignature(dev, 0u, ID3D10Blob_GetBufferPointer(rs_blob),
                                              ID3D10Blob_GetBufferSize(rs_blob), &IID_ID3D12RootSignature,
                                              (void **)&rs);
        ID3D10Blob_Release(rs_blob);
        if (FAILED(hr) || rs == NULL) {
            printf("gpu.d3d12.dxil_smoke: %s CreateRootSignature(cs) failed (0x%08lX)\n", label, (unsigned long)hr);
            return 1;
        }

        memset(&cpso, 0, sizeof(cpso));
        cpso.pRootSignature = rs;
        cpso.CS.pShaderBytecode = cs_desc.code;
        cpso.CS.BytecodeLength = cs_desc.code_size;

        hr = ID3D12Device_CreateComputePipelineState(dev, &cpso, &IID_ID3D12PipelineState, (void **)&pso);
        if (FAILED(hr) || pso == NULL) {
            printf("gpu.d3d12.dxil_smoke: %s CreateComputePipelineState(SM 6.0 DXIL) FAILED (0x%08lX)\n", label,
                   (unsigned long)hr);
            ID3D12RootSignature_Release(rs);
            return 1;
        }
        ID3D12PipelineState_Release(pso);
        ID3D12RootSignature_Release(rs);
    }

    printf("gpu.d3d12.dxil_smoke: %s ok (SM 0x%x, gfx=%zu+%zu B, cs=%zu B)\n", label, (unsigned)sm.HighestShaderModel,
           vs_desc.code_size, ps_desc.code_size, cs_desc.code_size);
    return 0;
}

int main(void)
{
    HMODULE d3d12_mod = LoadLibraryExW(L"d3d12.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    PFN_D3D12_CREATE_DEVICE pfn_create;
    PfnD3D12SerializeRootSignature pfn_ser;
    IDXGIFactory4 *factory = NULL;
    IDXGIAdapter *warp = NULL;
    ID3D12Device *dev = NULL;
    HRESULT hr;
    UINT idx;
    int hw_tested = 0;

    if (d3d12_mod == NULL) {
        printf("gpu.d3d12.dxil_smoke: d3d12.dll unavailable; skipping\n");
        return 0;
    }
    pfn_create = (PFN_D3D12_CREATE_DEVICE)(void *)GetProcAddress(d3d12_mod, "D3D12CreateDevice");
    pfn_ser = (PfnD3D12SerializeRootSignature)(void *)GetProcAddress(d3d12_mod, "D3D12SerializeRootSignature");
    if (pfn_create == NULL || pfn_ser == NULL) {
        printf("gpu.d3d12.dxil_smoke: missing D3D12 entry points\n");
        FreeLibrary(d3d12_mod);
        return 1;
    }

    hr = CreateDXGIFactory1(&IID_IDXGIFactory4, (void **)&factory);
    if (FAILED(hr) || factory == NULL) {
        printf("gpu.d3d12.dxil_smoke: CreateDXGIFactory1 failed (0x%08lX)\n", (unsigned long)hr);
        FreeLibrary(d3d12_mod);
        return 1;
    }

    /* 1. WARP (runs on CI runners and developer machines). */
    hr = IDXGIFactory4_EnumWarpAdapter(factory, &IID_IDXGIAdapter, (void **)&warp);
    if (FAILED(hr) || warp == NULL) {
        printf("gpu.d3d12.dxil_smoke: WARP adapter unavailable (0x%08lX)\n", (unsigned long)hr);
        IDXGIFactory4_Release(factory);
        FreeLibrary(d3d12_mod);
        return 1;
    }
    hr = pfn_create((IUnknown *)warp, D3D_FEATURE_LEVEL_11_0, &IID_ID3D12Device, (void **)&dev);
    IDXGIAdapter_Release(warp);
    if (FAILED(hr) || dev == NULL) {
        printf("gpu.d3d12.dxil_smoke: D3D12CreateDevice(WARP) failed (0x%08lX)\n", (unsigned long)hr);
        IDXGIFactory4_Release(factory);
        FreeLibrary(d3d12_mod);
        return 1;
    }
    if (verify_device_dxil_(dev, pfn_ser, "WARP", 1) != 0) {
        ID3D12Device_Release(dev);
        IDXGIFactory4_Release(factory);
        FreeLibrary(d3d12_mod);
        return 1;
    }
    ID3D12Device_Release(dev);
    dev = NULL;

    /* 2. First retail hardware adapter (proves ADR-0019 §5.2 without dxil.dll on hardware). */
    for (idx = 0u;; ++idx) {
        IDXGIAdapter1 *ad = NULL;
        DXGI_ADAPTER_DESC1 desc;
        if (IDXGIFactory4_EnumAdapters1(factory, idx, &ad) == DXGI_ERROR_NOT_FOUND || ad == NULL) break;
        memset(&desc, 0, sizeof(desc));
        (void)IDXGIAdapter1_GetDesc1(ad, &desc);
        if ((desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0u ||
            (desc.VendorId == 0x1414u && desc.DeviceId == 0x8Cu)) {
            IDXGIAdapter1_Release(ad);
            continue;
        }
        hr = pfn_create((IUnknown *)ad, D3D_FEATURE_LEVEL_11_0, &IID_ID3D12Device, (void **)&dev);
        IDXGIAdapter1_Release(ad);
        if (SUCCEEDED(hr) && dev != NULL) {
            int rc = verify_device_dxil_(dev, pfn_ser, "Hardware", 0);
            ID3D12Device_Release(dev);
            dev = NULL;
            if (rc != 0) {
                IDXGIFactory4_Release(factory);
                FreeLibrary(d3d12_mod);
                return 1;
            }
            hw_tested = 1;
            break;
        }
    }
    if (!hw_tested) {
        printf("gpu.d3d12.dxil_smoke: no hardware D3D12 adapter present (WARP verified)\n");
    }

    IDXGIFactory4_Release(factory);
    FreeLibrary(d3d12_mod);
    return 0;
}
