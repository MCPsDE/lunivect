// Test shaders for the GPU backends and the Golden scenes.
// SPDX-License-Identifier: MIT
//
// Vertex inputs use TEXCOORD<location> (shaderc enforces it). Registers are the flat slots the
// D3D11 backend binds; groups and bindings are listed in basic.shader.json.

cbuffer Params : register(b0)
{
    float4 color;    // solid color, or a tint multiplied with the texture
    float4 offset;   // xy: position offset in NDC
};

Texture2D tex : register(t0);
Texture2DArray tex_array : register(t1);
TextureCube tex_cube : register(t2);
TextureCubeArray tex_cube_array : register(t3);
SamplerState smp : register(s0);
SamplerComparisonState cmp_smp : register(s1);

struct VSIn {
    float2 pos : TEXCOORD0;
    float2 uv : TEXCOORD1;
};

struct VSOut {
    float4 pos : SV_Position;
    float2 uv : TEXCOORD0;
};

VSOut vs_main(VSIn i)
{
    VSOut o;
    o.pos = float4(i.pos + offset.xy, 0.0, 1.0);
    o.uv = i.uv;
    return o;
}

float4 ps_color(VSOut i) : SV_Target
{
    return color;
}

float4 ps_tex(VSOut i) : SV_Target
{
    return tex.Sample(smp, i.uv);
}

float4 ps_tex_tint(VSOut i) : SV_Target
{
    return tex.Sample(smp, i.uv) * color;
}

struct VSArrayIn {
    float2 pos : TEXCOORD0;
    float2 uv : TEXCOORD1;
    float4 rect : TEXCOORD2;    // xy: NDC offset, zw: NDC scale (per-instance)
    float layer : TEXCOORD3;    // array layer index (per-instance)
};

struct VSArrayOut {
    float4 pos : SV_Position;
    float2 uv : TEXCOORD0;
    float layer : TEXCOORD1;
};

VSArrayOut vs_array(VSArrayIn i)
{
    VSArrayOut o;
    o.pos = float4(i.pos * i.rect.zw + i.rect.xy, 0.0, 1.0);
    o.uv = i.uv;
    o.layer = i.layer;
    return o;
}

float4 ps_tex_array(VSArrayOut i) : SV_Target
{
    return tex_array.Sample(smp, float3(i.uv, i.layer));
}

VSOut vs_depth(VSIn i)
{
    VSOut o;
    o.pos = float4(i.pos + offset.xy, offset.z, 1.0);
    o.uv = i.uv;
    return o;
}

float4 ps_depth_cmp(VSOut i) : SV_Target
{
    float v = tex.SampleCmpLevelZero(cmp_smp, i.uv, offset.z);
    return float4(v, v, v, 1.0);
}

float4 ps_tex_cube(VSOut i) : SV_Target
{
    return tex_cube.Sample(smp, color.xyz);
}

float4 ps_tex_cube_array(VSOut i) : SV_Target
{
    return tex_cube_array.Sample(smp, color);
}
