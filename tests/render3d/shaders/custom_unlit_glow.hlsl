// Test/Golden Render3D custom unlit shader (RFC-0024 §2.7, T6-R3D-02 Phase 6f).
// SPDX-License-Identifier: MIT

cbuffer LnvR3dCustomUniforms : register(b3)
{
    float4 u_core_color; // rgb = core HDR color, w = rim power
    float4 u_rim_color;  // rgb = rim HDR color, w = alpha
};

float4 lnv_r3d_unlit(LnvR3dFragInput i)
{
    float ndv = saturate(dot(normalize(i.world_normal), normalize(i.view_dir)));
    float rim = pow(1.0 - ndv, max(u_rim_color.w > 0.0 ? u_core_color.w : 2.0, 0.5));
    float3 col = lerp(u_core_color.rgb, u_rim_color.rgb, rim);
    return float4(col, saturate(u_rim_color.w));
}
