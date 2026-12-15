// Lunivect Render3D core shaders: 3D instanced vertex transform, glTF 2.0 Metallic-Roughness PBR
// (multi-light Forward, normal mapping, KHR_texture_transform, alpha modes, unlit, distance fog),
// and full-screen HDR tone mapping (None / Khronos PBR Neutral / ACES / AgX + color grading).
// SPDX-License-Identifier: MIT
//
// All constant buffers use float4 members exclusively for guaranteed D3D / Vulkan / Metal / GLES3
// std140 layout identity and stay strictly within GLES 3.0 limits (single UBO <= 16,384 B).

static const float R3D_PI = 3.14159265358979323846;
static const float R3D_INV_PI = 0.31830988618379067154;

// ---- Group 0: Per-frame uniforms & dynamic lights ----------------------------------------------
cbuffer R3dFrameUBO : register(b0)
{
    float4 view_proj_col[4]; // column-major P * V
    float4 camera_pos_time;  // xyz = camera world pos, w = time_sec
    float4 ambient_sky;      // xyz = linear sky ambient, w = env_intensity
    float4 ambient_ground;   // xyz = linear ground ambient, w = active_light_count
    float4 fog_params0;      // xyz = linear fog color, w = fog_mode (0=none, 1=lin, 2=exp, 3=exp2)
    float4 fog_params1;      // x = fog_start, y = fog_end, z = fog_density, w = reverse_z
};

cbuffer R3dLightUBO : register(b1)
{
    // Up to 64 lights * 4 float4s = 4,096 B:
    //   [i*4 + 0]: xyz = position, w = kind (0=dir, 1=point, 2=spot)
    //   [i*4 + 1]: xyz = direction (light shines toward), w = range (0 = unbounded)
    //   [i*4 + 2]: xyz = color * intensity (linear), w = cos_inner
    //   [i*4 + 3]: x = cos_outer, y = cast_shadows, z = 0, w = 0
    float4 lights[256];
};

// ---- Group 1: Per-material uniforms, 5 PBR textures & 5 samplers -------------------------------
cbuffer R3dMaterialUBO : register(b2)
{
    float4 mat_base_color;     // linear RGBA
    float4 mat_mr_params;      // x = metallic, y = roughness, z = normal_scale, w = occlusion_strength
    float4 mat_emissive_alpha; // xyz = linear HDR emissive, w = alpha_cutoff
    float4 mat_flags;          // x = kind (0=PBR, 1=UNLIT), y = alpha_mode (0=OPQ, 1=MASK, 2=BLEND), z = has_normal_tex, w = double_sided
    float4 mat_uv_select0;     // x = base_uv, y = mr_uv, z = normal_uv, w = occ_uv
    float4 mat_uv_select1;     // x = emissive_uv, yzw = 0
    float4 mat_uv_xform[10];   // 5 slots * 2 float4s: [s*2+0]=(m00,m01,m10,m11), [s*2+1]=(ox,oy,0,0)
};

Texture2D tex_base     : register(t0);
Texture2D tex_mr       : register(t1);
Texture2D tex_normal   : register(t2);
Texture2D tex_occ      : register(t3);
Texture2D tex_emissive : register(t4);

SamplerState smp_base     : register(s0);
SamplerState smp_mr       : register(s1);
SamplerState smp_normal   : register(s2);
SamplerState smp_occ      : register(s3);
SamplerState smp_emissive : register(s4);

// ---- Group 2: Per-batch instanced transforms (VS only, 128 instances * 80 B = 10,240 B) --------
cbuffer R3dInstanceUBO : register(b3)
{
    // [inst*5 + 0..3]: column-major world matrix columns c0..c3
    // [inst*5 + 4]:    linear RGBA instance tint
    float4 inst_data[640];
};

// ---- Post-process / ToneMap resources (only referenced by vs_fullscreen / ps_tonemap) ----------
cbuffer R3dPostUBO : register(b4)
{
    float4 post0;   // x = tone_map (0..3), y = exposure, z = encode_srgb (0 or 1), w = saturation
    float4 post1;   // x = contrast, yzw = 0
    float4 post_tint; // xyz = linear tint multiplier, w = 0
    float4 post_uv; // xy = uv_min, zw = uv_size
};

Texture2D tex_hdr    : register(t5);
SamplerState smp_hdr : register(s5);

// ---- Vertex Shader (3D Instanced Mesh) ---------------------------------------------------------
struct VSIn
{
    float3 pos     : TEXCOORD0;
    float3 normal  : TEXCOORD1;
    float4 tangent : TEXCOORD2;
    float4 uv01    : TEXCOORD3; // xy = uv0, zw = uv1
    float4 color   : TEXCOORD4; // RGBA8 UNORM -> [0,1]
};

struct VSOut
{
    float4 clip_pos      : SV_Position;
    float3 world_pos     : TEXCOORD0;
    float3 world_normal  : TEXCOORD1;
    float4 world_tangent : TEXCOORD2;
    float4 uv01          : TEXCOORD3;
    float4 vert_color    : TEXCOORD4;
};

float3 r3d_srgb_to_linear(float3 c)
{
    float3 lo = c / 12.92;
    float3 hi = pow(max((c + 0.055) / 1.055, 0.0), 2.4);
    return lerp(lo, hi, step(0.04045, c));
}

float3 r3d_linear_to_srgb(float3 c)
{
    float3 cl = saturate(c);
    float3 lo = cl * 12.92;
    float3 hi = 1.055 * pow(max(cl, 0.0), 1.0 / 2.4) - 0.055;
    return lerp(lo, hi, step(0.0031308, cl));
}

VSOut vs_main(VSIn i, uint inst_id : SV_InstanceID)
{
    VSOut o;
    uint base = inst_id * 5u;
    float4 c0 = inst_data[base + 0u];
    float4 c1 = inst_data[base + 1u];
    float4 c2 = inst_data[base + 2u];
    float4 c3 = inst_data[base + 3u];
    float4 tint = inst_data[base + 4u];

    float4 wp = c0 * i.pos.x + c1 * i.pos.y + c2 * i.pos.z + c3;
    o.clip_pos = view_proj_col[0] * wp.x
               + view_proj_col[1] * wp.y
               + view_proj_col[2] * wp.z
               + view_proj_col[3] * wp.w;
    o.world_pos = wp.xyz;

    // Exact cofactor normal matrix (handles uniform, non-uniform, and mirrored scales)
    float3 m0 = c0.xyz;
    float3 m1 = c1.xyz;
    float3 m2 = c2.xyz;
    float3 cof0 = cross(m1, m2);
    float3 cof1 = cross(m2, m0);
    float3 cof2 = cross(m0, m1);
    float det = dot(m0, cof0);
    float det_sign = (det < 0.0) ? -1.0 : 1.0;
    float3 wn = cof0 * i.normal.x + cof1 * i.normal.y + cof2 * i.normal.z;
    float wn_len = length(wn);
    o.world_normal = (wn_len > 1e-8) ? (wn * (det_sign / wn_len)) : float3(0.0, 1.0, 0.0);

    float3 wt = m0 * i.tangent.x + m1 * i.tangent.y + m2 * i.tangent.z;
    float wt_len = length(wt);
    o.world_tangent = float4((wt_len > 1e-8) ? (wt / wt_len) : float3(1.0, 0.0, 0.0),
                             i.tangent.w * det_sign);

    o.uv01 = i.uv01;
    // Vertex color is RGBA8 sRGB-encoded in LnvColor8; convert RGB to linear and multiply instance tint
    o.vert_color = float4(r3d_srgb_to_linear(i.color.rgb), i.color.a) * tint;
    return o;
}

// ---- Fragment Shader (glTF 2.0 PBR & Unlit) ----------------------------------------------------
float2 r3d_xform_uv(float4 uv01, float uv_set, uint slot)
{
    float2 uv = (uv_set > 0.5) ? uv01.zw : uv01.xy;
    float4 m = mat_uv_xform[slot * 2u + 0u];
    float4 t = mat_uv_xform[slot * 2u + 1u];
    return float2(m.x * uv.x + m.y * uv.y + t.x,
                  m.z * uv.x + m.w * uv.y + t.y);
}

float r3d_d_ggx(float NoH, float a)
{
    float a2 = a * a;
    float d = (NoH * a2 - NoH) * NoH + 1.0;
    return a2 / (R3D_PI * max(d * d, 1e-7));
}

float r3d_v_smith_ggx(float NoV, float NoL, float a)
{
    float a2 = a * a;
    float ggxv = NoL * sqrt(NoV * NoV * (1.0 - a2) + a2);
    float ggxl = NoV * sqrt(NoL * NoL * (1.0 - a2) + a2);
    return 0.5 / max(ggxv + ggxl, 1e-5);
}

float3 r3d_f_schlick(float VoH, float3 f0)
{
    float f = pow(saturate(1.0 - VoH), 5.0);
    return f0 + (1.0 - f0) * f;
}

float3 r3d_eval_brdf(float3 N, float3 V, float3 L, float3 albedo, float metallic, float roughness)
{
    float NoL = saturate(dot(N, L));
    if (NoL <= 0.0) return float3(0.0, 0.0, 0.0);
    float NoV = max(dot(N, V), 1e-4);
    float3 H = normalize(V + L);
    float NoH = saturate(dot(N, H));
    float VoH = saturate(dot(V, H));

    float a = max(roughness * roughness, 0.002);
    float3 f0 = lerp(float3(0.04, 0.04, 0.04), albedo, metallic);
    float3 F = r3d_f_schlick(VoH, f0);
    float D = r3d_d_ggx(NoH, a);
    float Vis = r3d_v_smith_ggx(NoV, NoL, a);

    float3 specular = (D * Vis) * F;
    float3 kD = (1.0 - F) * (1.0 - metallic);
    float3 diffuse = kD * albedo * R3D_INV_PI;
    return (diffuse + specular) * NoL;
}

float3 r3d_apply_fog(float3 color, float3 world_pos)
{
    int mode = (int)(fog_params0.w + 0.5);
    if (mode == 0) return color;
    float dist = length(world_pos - camera_pos_time.xyz);
    float factor = 1.0;
    if (mode == 1)
    {
        float denom = max(fog_params1.y - fog_params1.x, 1e-4);
        factor = saturate((fog_params1.y - dist) / denom);
    }
    else if (mode == 2)
    {
        factor = exp(-fog_params1.z * dist);
    }
    else
    {
        float x = fog_params1.z * dist;
        factor = exp(-(x * x));
    }
    return lerp(fog_params0.xyz, color, saturate(factor));
}

float4 ps_pbr(VSOut i, bool is_front_face : SV_IsFrontFace) : SV_Target
{
    float2 uv_base = r3d_xform_uv(i.uv01, mat_uv_select0.x, 0u);
    float4 base_sample = tex_base.Sample(smp_base, uv_base);
    float4 base_col = base_sample * mat_base_color * i.vert_color;

    int alpha_mode = (int)(mat_flags.y + 0.5);
    if (alpha_mode == 1 && base_col.a < mat_emissive_alpha.w)
    {
        discard;
    }
    float out_alpha = (alpha_mode == 2) ? base_col.a : 1.0;

    int mat_kind = (int)(mat_flags.x + 0.5);
    if (mat_kind == 1)
    {
        // KHR_materials_unlit
        float3 col = r3d_apply_fog(base_col.rgb, i.world_pos);
        return float4(col, out_alpha);
    }

    float2 uv_mr = r3d_xform_uv(i.uv01, mat_uv_select0.y, 1u);
    float4 mr_sample = tex_mr.Sample(smp_mr, uv_mr);
    float metallic = saturate(mat_mr_params.x * mr_sample.b);
    float roughness = clamp(mat_mr_params.y * mr_sample.g, 0.045, 1.0);

    float3 N = normalize(i.world_normal);
    if (!is_front_face && mat_flags.w > 0.5)
    {
        N = -N;
    }
    if (mat_flags.z > 0.5)
    {
        float2 uv_norm = r3d_xform_uv(i.uv01, mat_uv_select0.z, 2u);
        float3 map_n = tex_normal.Sample(smp_normal, uv_norm).xyz * 2.0 - 1.0;
        map_n.xy *= mat_mr_params.z;
        float3 T = normalize(i.world_tangent.xyz - N * dot(N, i.world_tangent.xyz));
        float3 B = cross(N, T) * i.world_tangent.w;
        N = normalize(T * map_n.x + B * map_n.y + N * map_n.z);
    }

    float3 V = normalize(camera_pos_time.xyz - i.world_pos);

    // Direct lighting (up to 64 Forward lights)
    float3 Lo = float3(0.0, 0.0, 0.0);
    int light_count = (int)(ambient_ground.w + 0.5);
    [loop]
    for (int li = 0; li < light_count; ++li)
    {
        float4 l0 = lights[li * 4 + 0];
        float4 l1 = lights[li * 4 + 1];
        float4 l2 = lights[li * 4 + 2];
        float4 l3 = lights[li * 4 + 3];
        int lkind = (int)(l0.w + 0.5);

        float3 L;
        float atten = 1.0;
        if (lkind == 0)
        {
            // Directional: l1.xyz is direction light shines toward -> surface-to-light is -l1.xyz
            L = normalize(-l1.xyz);
        }
        else
        {
            float3 to_light = l0.xyz - i.world_pos;
            float dist_sq = dot(to_light, to_light);
            float dist = sqrt(max(dist_sq, 1e-8));
            L = to_light / dist;

            // KHR_lights_punctual inverse-square attenuation with smooth range window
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
                // Spot cone attenuation
                float cd = dot(normalize(l1.xyz), -L);
                float cos_inner = l2.w;
                float cos_outer = l3.x;
                float spot = saturate((cd - cos_outer) / max(cos_inner - cos_outer, 1e-4));
                atten *= spot * spot;
            }
        }
        if (atten > 0.0)
        {
            Lo += r3d_eval_brdf(N, V, L, base_col.rgb, metallic, roughness) * (l2.rgb * atten);
        }
    }

    // Hemisphere ambient fallback (replaced by split-sum IBL when env != {0} in Part 2)
    float2 uv_occ = r3d_xform_uv(i.uv01, mat_uv_select0.w, 3u);
    float ao_sample = tex_occ.Sample(smp_occ, uv_occ).r;
    float ao = lerp(1.0, ao_sample, saturate(mat_mr_params.w));
    float3 hemi = lerp(ambient_ground.rgb, ambient_sky.rgb, N.y * 0.5 + 0.5) * ambient_sky.w;
    float3 f0 = lerp(float3(0.04, 0.04, 0.04), base_col.rgb, metallic);
    float3 amb_diffuse = (1.0 - metallic) * base_col.rgb * hemi * ao;
    float3 amb_spec = f0 * hemi * (1.0 - roughness * 0.7) * ao * 0.35;

    float2 uv_em = r3d_xform_uv(i.uv01, mat_uv_select1.x, 4u);
    float3 emissive = tex_emissive.Sample(smp_emissive, uv_em).rgb * mat_emissive_alpha.rgb;

    float3 color = Lo + amb_diffuse + amb_spec + emissive;
    color = r3d_apply_fog(color, i.world_pos);
    return float4(color, out_alpha);
}

// ---- Full-screen HDR Tone Mapping & Color Grading ----------------------------------------------
struct PostVSOut
{
    float4 pos : SV_Position;
    float2 uv  : TEXCOORD0;
};

PostVSOut vs_fullscreen(uint vid : SV_VertexID)
{
    PostVSOut o;
    float2 uv = float2((vid == 2u) ? 2.0 : 0.0, (vid == 1u) ? 2.0 : 0.0);
    o.pos = float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, 0.0, 1.0);
    o.uv = post_uv.xy + uv * post_uv.zw;
    return o;
}

// Khronos PBR Neutral tone mapper (RFC-0024 OQ-1 default)
float3 r3d_tonemap_neutral(float3 color)
{
    const float start_compression = 0.8 - 0.04;
    const float desaturation = 0.15;
    float x = min(color.r, min(color.g, color.b));
    float offset = (x < 0.08) ? (x - 6.25 * x * x) : 0.04;
    color -= offset;
    float peak = max(color.r, max(color.g, color.b));
    if (peak < start_compression) return color;
    float d = 1.0 - start_compression;
    float new_peak = 1.0 - d * d / (peak + d - start_compression);
    color *= new_peak / peak;
    float g = 1.0 - 1.0 / (desaturation * (peak - new_peak) + 1.0);
    return lerp(color, float3(new_peak, new_peak, new_peak), g);
}

// Narkowicz fitted ACES filmic tone mapper
float3 r3d_tonemap_aces(float3 x)
{
    const float a = 2.51;
    const float b = 0.03;
    const float c = 2.43;
    const float d = 0.59;
    const float e = 0.14;
    return saturate((x * (a * x + b)) / (x * (c * x + d) + e));
}

// AgX default approximation (minimal sigmoid fit in inset working space)
float3 r3d_tonemap_agx(float3 val)
{
    const float3x3 agx_mat = float3x3(
        0.842479062253094,  0.0784335999999992, 0.0792237451477643,
        0.0423282422610123, 0.878468636469772,  0.0791661274605434,
        0.0423756549057051, 0.0784336,          0.879142973793104);
    const float3x3 agx_mat_inv = float3x3(
         1.19687900512017,   -0.0980208811401368, -0.0990297440797205,
        -0.0528968517574562,  1.15190312990417,   -0.0989611768448433,
        -0.0529716355144438, -0.0980434501171241,  1.15107367264116);
    float3 x = mul(agx_mat, max(val, 1e-6));
    x = clamp(log2(x), -12.47393, 4.026069);
    x = (x + 12.47393) / (4.026069 + 12.47393);
    // 6th-order polynomial contrast curve
    float3 x2 = x * x;
    float3 x4 = x2 * x2;
    float3 y = +15.5 * x4 * x2 - 40.14 * x4 * x + 31.96 * x4 - 6.868 * x2 * x + 0.4298 * x2 + 0.1191 * x - 0.00232;
    y = mul(agx_mat_inv, y);
    return pow(saturate(y), 2.2);
}

float4 ps_tonemap(PostVSOut i) : SV_Target
{
    float4 hdr = tex_hdr.Sample(smp_hdr, i.uv);
    float3 col = max(hdr.rgb, 0.0) * post0.y; // exposure

    int tm = (int)(post0.x + 0.5);
    if (tm == 1)
    {
        col = r3d_tonemap_neutral(col);
    }
    else if (tm == 2)
    {
        col = r3d_tonemap_aces(col);
    }
    else if (tm == 3)
    {
        col = r3d_tonemap_agx(col);
    }
    else
    {
        col = saturate(col);
    }

    // Color grading: tint, contrast around 0.5, saturation
    col *= post_tint.rgb;
    col = saturate((col - 0.5) * post1.x + 0.5);
    float luma = dot(col, float3(0.2126, 0.7152, 0.0722));
    col = saturate(lerp(float3(luma, luma, luma), col, post0.w));

    if (post0.z > 0.5)
    {
        col = r3d_linear_to_srgb(col);
    }
    return float4(col, saturate(hdr.a));
}
