// Test/Golden Render3D custom surface PBR shader (RFC-0024 §2.7, T6-R3D-02 Phase 6f).
// SPDX-License-Identifier: MIT

cbuffer LnvR3dCustomUniforms : register(b3)
{
    float4 u_tint_freq;   // rgb = stripe tint, w = frequency
    float4 u_pbr_emissive;// x = metallic, y = roughness, z = emissive_boost, w = 0
};

LnvR3dSurface lnv_r3d_surface(LnvR3dFragInput i)
{
    LnvR3dSurface s = lnv_r3d_surface_default(i);
    float3 tex_col = lnv_r3d_tex0.Sample(lnv_r3d_sampler, i.uv0).rgb;
    float wave = 0.5 + 0.5 * sin(i.uv0.x * u_tint_freq.w * 6.2831853);
    s.base_color = tex_col * lerp(float3(0.25, 0.25, 0.25), u_tint_freq.rgb, wave) * i.vertex_color.rgb;
    s.metallic = saturate(u_pbr_emissive.x);
    s.roughness = saturate(u_pbr_emissive.y);
    s.emissive = u_tint_freq.rgb * (wave * u_pbr_emissive.z);
    s.alpha = i.vertex_color.a;
    return s;
}
