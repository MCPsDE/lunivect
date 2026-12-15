// Lunivect Render3D custom fragment shader template (T6-R3D-02 Phase 6f, RFC-0024 §2.7).
// SPDX-License-Identifier: MIT
// @stability experimental
//
// Usage:
//   Mode LNV_R3D_SHADER_SURFACE_PBR (default):
//     Implement: LnvR3dSurface lnv_r3d_surface(LnvR3dFragInput i) { ... }
//   Mode LNV_R3D_SHADER_UNLIT:
//     Implement: float4 lnv_r3d_unlit(LnvR3dFragInput i) { ... }
//
//   Optional user uniform block (up to 256 bytes, must satisfy D3D/Vulkan layout parity):
//     cbuffer LnvR3dCustomUniforms : register(b3) { float4 ...; };
//
//   Pre-declared resources available inside user functions:
//     Texture2D lnv_r3d_tex0 : register(t0);       // custom_textures[0]
//     Texture2D lnv_r3d_tex1 : register(t1);       // custom_textures[1]
//     SamplerState lnv_r3d_sampler : register(s0); // sampler for custom_textures[0] (or default)
//     SamplerState lnv_r3d_sampler1 : register(s1);// sampler for custom_textures[1] (or default)
//
//   Compile via tools/shaderc/shaderc.py with --render3d-custom (or "mode": "render3d_custom").

#ifndef LUNIVECT_RENDER3D_CUSTOM_HLSLI
#define LUNIVECT_RENDER3D_CUSTOM_HLSLI

static const float LNV_R3D_PI_ = 3.14159265358979323846;
static const float LNV_R3D_INV_PI_ = 0.31830988618379067154;

// ---- Group 0: Per-frame uniforms, dynamic lights, CSM shadows & IBL (shared with Render3D) ----
cbuffer R3dFrameUBO : register(b0)
{
    float4 lnv_r3d_view_proj_[4];
    float4 lnv_r3d_camera_pos_time_;
    float4 lnv_r3d_ambient_sky_;
    float4 lnv_r3d_ambient_ground_;
    float4 lnv_r3d_fog_params0_;
    float4 lnv_r3d_fog_params1_;
};

cbuffer R3dLightUBO : register(b1)
{
    float4 lnv_r3d_lights_[256];
};

cbuffer R3dShadowUBO : register(b5)
{
    float4 lnv_r3d_csm_vp_[16];
    float4 lnv_r3d_csm_splits_;
    float4 lnv_r3d_csm_params0_;
    float4 lnv_r3d_csm_params1_;
    float4 lnv_r3d_csm_cam_fwd_;
};

Texture2DArray tex_csm         : register(t6);
SamplerComparisonState smp_csm : register(s6);
TextureCube tex_ibl_irr        : register(t7);
TextureCube tex_ibl_pref       : register(t8);
Texture2D tex_brdf_lut         : register(t9);
SamplerState smp_ibl           : register(s7);
Texture2D tex_csm_atlas        : register(t10);

// ---- Group 1: Custom material metadata, optional user UBO, and 2 user textures -----------------
cbuffer R3dCustomMatUBO_ : register(b2)
{
    // x = alpha_mode (0=OPAQUE, 1=MASK, 2=BLEND), y = alpha_cutoff, z = receive_shadows, w = double_sided
    float4 lnv_r3d_cmat_flags_;
};

Texture2D lnv_r3d_tex0       : register(t0);
Texture2D lnv_r3d_tex1       : register(t1);
SamplerState lnv_r3d_sampler : register(s0);
SamplerState lnv_r3d_sampler1 : register(s1);

struct LnvR3dFragInput
{
    float3 world_pos;
    float3 world_normal;  // unit geometric normal (flipped on back-face when double_sided)
    float4 world_tangent; // xyz = unit tangent, w = bitangent sign (+1 / -1)
    float2 uv0;
    float2 uv1;
    float4 vertex_color;  // linear RGBA
    float3 view_dir;      // unit vector from fragment toward camera
    float  time;          // elapsed seconds (LnvR3dTarget::time_ns * 1e-9)
};

struct LnvR3dSurface
{
    float3 base_color;   // linear albedo
    float  metallic;     // [0, 1]
    float  roughness;    // [0, 1]
    float3 emissive;     // linear HDR emissive
    float3 normal_world; // unit world-space shading normal
    float  occlusion;    // [0, 1], 1.0 = unoccluded
    float  alpha;        // [0, 1]
};

LnvR3dSurface lnv_r3d_surface_default(LnvR3dFragInput i)
{
    LnvR3dSurface s;
    s.base_color = float3(1.0, 1.0, 1.0);
    s.metallic = 0.0;
    s.roughness = 0.5;
    s.emissive = float3(0.0, 0.0, 0.0);
    s.normal_world = i.world_normal;
    s.occlusion = 1.0;
    s.alpha = 1.0;
    return s;
}

struct LnvR3dVSOut_
{
    float4 clip_pos      : SV_Position;
    float3 world_pos     : TEXCOORD0;
    float3 world_normal  : TEXCOORD1;
    float4 world_tangent : TEXCOORD2;
    float4 uv01          : TEXCOORD3;
    float4 vert_color    : TEXCOORD4;
};

#if defined(LNV_R3D_CUSTOM_MODE_UNLIT)
float4 lnv_r3d_unlit(LnvR3dFragInput i);
#else
LnvR3dSurface lnv_r3d_surface(LnvR3dFragInput i);
#endif

float lnv_r3d_c_d_ggx_(float NoH, float a)
{
    float a2 = a * a;
    float d = (NoH * NoH) * (a2 - 1.0) + 1.0;
    return a2 / max(LNV_R3D_PI_ * d * d, 1e-7);
}

float lnv_r3d_c_g_schlick_(float NoV, float NoL, float k)
{
    float gv = NoV / max(NoV * (1.0 - k) + k, 1e-5);
    float gl = NoL / max(NoL * (1.0 - k) + k, 1e-5);
    return gv * gl;
}

float3 lnv_r3d_c_f_schlick_(float VoH, float3 f0)
{
    float t = saturate(1.0 - VoH);
    float t2 = t * t;
    return f0 + (1.0 - f0) * (t2 * t2 * t);
}

float3 lnv_r3d_c_eval_brdf_(float3 N, float3 V, float3 L, float3 albedo, float metallic, float roughness)
{
    float NoL = max(dot(N, L), 0.0);
    if (NoL <= 0.0) return float3(0.0, 0.0, 0.0);
    float NoV = max(dot(N, V), 1e-4);
    float3 H = normalize(V + L);
    float NoH = max(dot(N, H), 0.0);
    float VoH = max(dot(V, H), 0.0);

    float r = clamp(roughness, 0.045, 1.0);
    float a = r * r;
    float k = ((r + 1.0) * (r + 1.0)) * 0.125;

    float3 f0 = lerp(float3(0.04, 0.04, 0.04), albedo, metallic);
    float3 F = lnv_r3d_c_f_schlick_(VoH, f0);
    float D = lnv_r3d_c_d_ggx_(NoH, a);
    float G = lnv_r3d_c_g_schlick_(NoV, NoL, k);

    float3 spec = (D * G) * F / max(4.0 * NoV * NoL, 1e-5);
    float3 kD = (1.0 - F) * (1.0 - metallic);
    float3 diff = kD * albedo * LNV_R3D_INV_PI_;
    return (diff + spec) * NoL;
}

float lnv_r3d_c_eval_csm_(float3 world_pos, float3 geom_n)
{
    int cascade_count = (int)(lnv_r3d_csm_params0_.x + 0.5);
    if (cascade_count <= 0) return 1.0;

    float view_z = dot(world_pos - lnv_r3d_camera_pos_time_.xyz, lnv_r3d_csm_cam_fwd_.xyz);
    int ci = cascade_count - 1;
    if (view_z < lnv_r3d_csm_splits_.x) ci = 0;
    else if (cascade_count > 1 && view_z < lnv_r3d_csm_splits_.y) ci = 1;
    else if (cascade_count > 2 && view_z < lnv_r3d_csm_splits_.z) ci = 2;

    float3 bpos = world_pos + geom_n * lnv_r3d_csm_params0_.z;
    int mbase = ci * 4;
    float4 lp = lnv_r3d_csm_vp_[mbase + 0] * bpos.x
              + lnv_r3d_csm_vp_[mbase + 1] * bpos.y
              + lnv_r3d_csm_vp_[mbase + 2] * bpos.z
              + lnv_r3d_csm_vp_[mbase + 3];
    float3 ndc = lp.xyz / max(lp.w, 1e-5);
    float2 suv = float2(ndc.x * 0.5 + 0.5, 0.5 - ndc.y * 0.5);
    if (suv.x < 0.0 || suv.x > 1.0 || suv.y < 0.0 || suv.y > 1.0 || ndc.z < 0.0 || ndc.z > 1.0)
    {
        return 1.0;
    }

    float cmp_z = saturate(ndc.z - lnv_r3d_csm_params0_.y);
    float step_uv = lnv_r3d_csm_params0_.w;
    bool use_atlas = (lnv_r3d_csm_params1_.w > 0.5);
    float tile_ox = (ci == 1 || ci == 3) ? 0.5 : 0.0;
    float tile_oy = (ci >= 2) ? 0.5 : 0.0;
    float pad = max(step_uv * 0.5, 0.0005);
    float sum = 0.0;
    [unroll]
    for (int oy = -1; oy <= 1; ++oy)
    {
        [unroll]
        for (int ox = -1; ox <= 1; ++ox)
        {
            float2 uv_tap = suv + float2((float)ox, (float)oy) * step_uv;
            if (use_atlas)
            {
                float2 clamped = clamp(uv_tap, float2(pad, pad), float2(1.0 - pad, 1.0 - pad));
                float2 atlas_uv = float2(tile_ox, tile_oy) + clamped * 0.5;
                sum += tex_csm_atlas.SampleCmpLevelZero(smp_csm, atlas_uv, cmp_z);
            }
            else
            {
                sum += tex_csm.SampleCmpLevelZero(smp_csm, float3(uv_tap, (float)ci), cmp_z);
            }
        }
    }
    return sum * (1.0 / 9.0);
}

float3 lnv_r3d_c_apply_fog_(float3 color, float3 world_pos)
{
    int mode = (int)(lnv_r3d_fog_params0_.w + 0.5);
    if (mode == 0) return color;
    float dist = length(world_pos - lnv_r3d_camera_pos_time_.xyz);
    float factor = 1.0;
    if (mode == 1)
    {
        float denom = max(lnv_r3d_fog_params1_.y - lnv_r3d_fog_params1_.x, 1e-4);
        factor = saturate((lnv_r3d_fog_params1_.y - dist) / denom);
    }
    else if (mode == 2)
    {
        factor = exp(-lnv_r3d_fog_params1_.z * dist);
    }
    else
    {
        float x = lnv_r3d_fog_params1_.z * dist;
        factor = exp(-(x * x));
    }
    return lerp(lnv_r3d_fog_params0_.xyz, color, saturate(factor));
}

#endif // LUNIVECT_RENDER3D_CUSTOM_HLSLI

#if defined(LNV_RENDER3D_CUSTOM_EMIT_MAIN_) && !defined(LUNIVECT_RENDER3D_CUSTOM_MAIN_EMITTED_)
#define LUNIVECT_RENDER3D_CUSTOM_MAIN_EMITTED_

float4 ps_custom(LnvR3dVSOut_ i, bool is_front_face : SV_IsFrontFace) : SV_Target
{
    float3 geom_n = normalize(i.world_normal);
    if (!is_front_face && lnv_r3d_cmat_flags_.w > 0.5)
    {
        geom_n = -geom_n;
    }

    LnvR3dFragInput inp;
    inp.world_pos = i.world_pos;
    inp.world_normal = geom_n;
    inp.world_tangent = i.world_tangent;
    inp.uv0 = i.uv01.xy;
    inp.uv1 = i.uv01.zw;
    inp.vertex_color = i.vert_color;
    inp.view_dir = normalize(lnv_r3d_camera_pos_time_.xyz - i.world_pos);
    inp.time = lnv_r3d_camera_pos_time_.w;

    int alpha_mode = (int)(lnv_r3d_cmat_flags_.x + 0.5);

#if defined(LNV_R3D_CUSTOM_MODE_UNLIT)
    float4 ucol = lnv_r3d_unlit(inp);
    if (alpha_mode == 1 && ucol.a < lnv_r3d_cmat_flags_.y)
    {
        discard;
    }
    float out_alpha = (alpha_mode == 2) ? ucol.a : 1.0;
    float3 color = lnv_r3d_c_apply_fog_(ucol.rgb, inp.world_pos);
    return float4(color, out_alpha);
#else
    LnvR3dSurface s = lnv_r3d_surface(inp);
    if (alpha_mode == 1 && s.alpha < lnv_r3d_cmat_flags_.y)
    {
        discard;
    }
    float out_alpha = (alpha_mode == 2) ? s.alpha : 1.0;

    float3 albedo = max(s.base_color, float3(0.0, 0.0, 0.0));
    float metallic = saturate(s.metallic);
    float roughness = clamp(s.roughness, 0.045, 1.0);
    float ao = saturate(s.occlusion);
    float nlen = length(s.normal_world);
    float3 N = (nlen > 1e-6) ? (s.normal_world / nlen) : geom_n;
    float3 V = inp.view_dir;

    float shadow_vis = 1.0;
    int shadow_li = (int)floor(lnv_r3d_csm_params1_.x + 0.5);
    if (shadow_li >= 0 && lnv_r3d_cmat_flags_.z > 0.5)
    {
        shadow_vis = lnv_r3d_c_eval_csm_(inp.world_pos, geom_n);
    }

    float3 Lo = float3(0.0, 0.0, 0.0);
    int light_count = (int)(lnv_r3d_ambient_ground_.w + 0.5);
    [loop]
    for (int li = 0; li < light_count; ++li)
    {
        float4 l0 = lnv_r3d_lights_[li * 4 + 0];
        float4 l1 = lnv_r3d_lights_[li * 4 + 1];
        float4 l2 = lnv_r3d_lights_[li * 4 + 2];
        float4 l3 = lnv_r3d_lights_[li * 4 + 3];
        int lkind = (int)(l0.w + 0.5);

        float3 L;
        float atten = 1.0;
        if (lkind == 0)
        {
            L = normalize(-l1.xyz);
            if (li == shadow_li) atten = shadow_vis;
        }
        else
        {
            float3 to_light = l0.xyz - inp.world_pos;
            float dist_sq = dot(to_light, to_light);
            float dist = sqrt(max(dist_sq, 1e-8));
            L = to_light / dist;

            atten = 1.0 / max(dist_sq, 1e-4);
            if (l1.w > 0.0)
            {
                float ratio = dist / l1.w;
                float r2 = ratio * ratio;
                float w = saturate(1.0 - r2 * r2);
                atten *= w * w;
            }
            if (lkind == 2)
            {
                float cd = dot(normalize(l1.xyz), -L);
                float cos_inner = l2.w;
                float cos_outer = l3.x;
                float spot = saturate((cd - cos_outer) / max(cos_inner - cos_outer, 1e-4));
                atten *= spot * spot;
            }
        }
        if (atten > 0.0)
        {
            Lo += lnv_r3d_c_eval_brdf_(N, V, L, albedo, metallic, roughness) * (l2.rgb * atten);
        }
    }

    float3 f0 = lerp(float3(0.04, 0.04, 0.04), albedo, metallic);
    float3 indirect;
    if (lnv_r3d_csm_params1_.y > 0.5)
    {
        float NoV = max(dot(N, V), 1e-4);
        float3 R = reflect(-V, N);
        float2 brdf = tex_brdf_lut.Sample(smp_ibl, float2(NoV, roughness)).rg;
        float3 irr = tex_ibl_irr.Sample(smp_ibl, N).rgb;
        float3 pref = tex_ibl_pref.SampleLevel(smp_ibl, R, roughness * lnv_r3d_csm_params1_.z).rgb;
        float3 kS = f0 + (max(float3(1.0 - roughness, 1.0 - roughness, 1.0 - roughness), f0) - f0) *
                         pow(saturate(1.0 - NoV), 5.0);
        float3 kD = (1.0 - kS) * (1.0 - metallic);
        float3 ibl_diff = kD * albedo * irr;
        float3 ibl_spec = pref * (f0 * brdf.x + brdf.y);
        indirect = (ibl_diff + ibl_spec) * (lnv_r3d_ambient_sky_.w * ao);
    }
    else
    {
        float3 hemi = lerp(lnv_r3d_ambient_ground_.rgb, lnv_r3d_ambient_sky_.rgb, N.y * 0.5 + 0.5) *
                      lnv_r3d_ambient_sky_.w;
        float3 amb_diffuse = (1.0 - metallic) * albedo * hemi * ao;
        float3 amb_spec = f0 * hemi * (1.0 - roughness * 0.7) * ao * 0.35;
        indirect = amb_diffuse + amb_spec;
    }

    float3 color = Lo + indirect + s.emissive;
    color = lnv_r3d_c_apply_fog_(color, inp.world_pos);
    return float4(color, out_alpha);
#endif
}

#endif // LNV_RENDER3D_CUSTOM_EMIT_MAIN_
