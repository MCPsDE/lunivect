// Lunivect Render3D IBL & Skybox shaders (T6-R3D-01 Part 2, RFC-0024):
// BRDF split-sum LUT, equirectangular-to-cubemap, cubemap copy, procedural sky + sun,
// diffuse irradiance convolution, GGX specular prefilter, and HDR skybox rendering.
// SPDX-License-Identifier: MIT

static const float IBL_PI = 3.14159265358979323846;
static const float IBL_TWO_PI = 6.28318530717958647692;

cbuffer R3dIblParamsUBO : register(b0)
{
    float4 ibl_p0;      // x = face (0..5), y = roughness, z = src_size, w = intensity / far_depth
    float4 ibl_sun;     // xyz = sun_dir (normalized), w = sun_intensity
    float4 ibl_zenith;  // xyz = zenith_color, w = 0
    float4 ibl_horizon; // xyz = horizon_color, w = 0
    float4 ibl_ground;  // xyz = ground_color, w = 0
};

cbuffer R3dSkyboxUBO : register(b1)
{
    float4 sky_fwd;   // xyz = camera world forward, w = far_depth (0.0 rev-Z, 1.0 std-Z)
    float4 sky_right; // xyz = camera world right * tan_half_x, w = env_intensity
    float4 sky_up;    // xyz = camera world up * tan_half_y, w = 0
};

Texture2D tex_src_2d     : register(t0);
TextureCube tex_src_cube : register(t1);
SamplerState smp_src     : register(s0);

struct IblVSOut
{
    float4 pos : SV_Position;
    float2 uv  : TEXCOORD0;
};

IblVSOut vs_ibl_quad(uint vid : SV_VertexID)
{
    IblVSOut o;
    float2 uv = float2((vid == 2u) ? 2.0 : 0.0, (vid == 1u) ? 2.0 : 0.0);
    o.pos = float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, 0.0, 1.0);
    o.uv = uv;
    return o;
}

float3 ibl_face_dir(int face, float2 uv)
{
    float sc = uv.x * 2.0 - 1.0;
    float tc = uv.y * 2.0 - 1.0;
    if (face == 0) return normalize(float3( 1.0, -tc, -sc)); // +X
    if (face == 1) return normalize(float3(-1.0, -tc,  sc)); // -X
    if (face == 2) return normalize(float3(  sc, 1.0,  tc)); // +Y
    if (face == 3) return normalize(float3(  sc,-1.0, -tc)); // -Y
    if (face == 4) return normalize(float3(  sc, -tc, 1.0)); // +Z
    return normalize(float3(-sc, -tc, -1.0));                // -Z
}

// Van der Corput radical inverse (pure bit-ops, compatible with FXC SM 5.0 / DXIL / SPIR-V / MSL)
float ibl_radical_inverse(uint bits)
{
    bits = (bits << 16u) | (bits >> 16u);
    bits = ((bits & 0x55555555u) << 1u) | ((bits & 0xAAAAAAAAu) >> 1u);
    bits = ((bits & 0x33333333u) << 2u) | ((bits & 0xCCCCCCCCu) >> 2u);
    bits = ((bits & 0x0F0F0F0Fu) << 4u) | ((bits & 0xF0F0F0F0u) >> 4u);
    bits = ((bits & 0x00FF00FFu) << 8u) | ((bits & 0xFF00FF00u) >> 8u);
    return (float)bits * 2.3283064365386963e-10;
}

float2 ibl_hammersley(uint i, uint N)
{
    return float2((float)i / (float)N, ibl_radical_inverse(i));
}

float3 ibl_importance_sample_ggx(float2 xi, float3 N, float roughness)
{
    float a = roughness * roughness;
    float phi = IBL_TWO_PI * xi.x;
    float cos_theta = sqrt((1.0 - xi.y) / (1.0 + (a * a - 1.0) * xi.y));
    float sin_theta = sqrt(max(1.0 - cos_theta * cos_theta, 0.0));
    float3 H = float3(cos(phi) * sin_theta, sin(phi) * sin_theta, cos_theta);

    float3 up = (abs(N.z) < 0.999) ? float3(0.0, 0.0, 1.0) : float3(1.0, 0.0, 0.0);
    float3 tangent = normalize(cross(up, N));
    float3 bitangent = cross(N, tangent);
    return normalize(tangent * H.x + bitangent * H.y + N * H.z);
}

float ibl_g_schlick_ggx(float NoV, float roughness)
{
    float k = (roughness * roughness) * 0.5;
    return NoV / (NoV * (1.0 - k) + k);
}

float ibl_g_smith(float NoV, float NoL, float roughness)
{
    return ibl_g_schlick_ggx(NoV, roughness) * ibl_g_schlick_ggx(NoL, roughness);
}

// 1. Split-sum BRDF integration LUT (RG = scale, bias)
float4 ps_brdf_lut(IblVSOut i) : SV_Target
{
    float NoV = max(i.uv.x, 1e-4);
    float roughness = clamp(i.uv.y, 0.02, 1.0);
    float3 V = float3(sqrt(max(1.0 - NoV * NoV, 0.0)), 0.0, NoV);
    float3 N = float3(0.0, 0.0, 1.0);
    float A = 0.0;
    float B = 0.0;
    const uint SAMPLE_COUNT = 64u;
    [loop]
    for (uint s = 0u; s < SAMPLE_COUNT; ++s)
    {
        float2 xi = ibl_hammersley(s, SAMPLE_COUNT);
        float3 H = ibl_importance_sample_ggx(xi, N, roughness);
        float3 L = normalize(2.0 * dot(V, H) * H - V);
        float NoL = max(L.z, 0.0);
        float NoH = max(H.z, 0.0);
        float VoH = max(dot(V, H), 0.0);
        if (NoL > 0.0)
        {
            float G = ibl_g_smith(NoV, NoL, roughness);
            float G_vis = (G * VoH) / max(NoH * NoV, 1e-5);
            float Fc = pow(1.0 - VoH, 5.0);
            A += (1.0 - Fc) * G_vis;
            B += Fc * G_vis;
        }
    }
    return float4(A / (float)SAMPLE_COUNT, B / (float)SAMPLE_COUNT, 0.0, 1.0);
}

// 2. Equirectangular 2D -> Cubemap face
float4 ps_equirect_to_cube(IblVSOut i) : SV_Target
{
    int face = (int)(ibl_p0.x + 0.5);
    float3 dir = ibl_face_dir(face, i.uv);
    float u = atan2(dir.z, dir.x) / IBL_TWO_PI + 0.5;
    float v = acos(clamp(dir.y, -1.0, 1.0)) / IBL_PI;
    return float4(tex_src_2d.Sample(smp_src, float2(u, v)).rgb, 1.0);
}

// 3. Cubemap copy
float4 ps_cube_copy(IblVSOut i) : SV_Target
{
    int face = (int)(ibl_p0.x + 0.5);
    float3 dir = ibl_face_dir(face, i.uv);
    return float4(tex_src_cube.SampleLevel(smp_src, dir, 0.0).rgb, 1.0);
}

// 4. Procedural sky + analytic HDR sun disk
float4 ps_procedural_sky(IblVSOut i) : SV_Target
{
    int face = (int)(ibl_p0.x + 0.5);
    float3 dir = ibl_face_dir(face, i.uv);
    float3 col;
    if (dir.y >= 0.0)
    {
        float t = pow(saturate(dir.y), 0.55);
        col = lerp(ibl_horizon.rgb, ibl_zenith.rgb, t);
    }
    else
    {
        float t = pow(saturate(-dir.y), 0.45);
        col = lerp(ibl_horizon.rgb, ibl_ground.rgb, t);
    }
    float3 sun_dir = normalize(ibl_sun.xyz);
    float cos_sun = max(dot(dir, sun_dir), 0.0);
    float sun_glow = pow(cos_sun, 32.0) * 0.25 + pow(cos_sun, 512.0) * 1.5;
    col += float3(1.0, 0.96, 0.88) * (sun_glow * max(ibl_sun.w, 0.0));
    return float4(col, 1.0);
}

// 5. Diffuse irradiance convolution (cosine-weighted hemisphere)
float4 ps_irradiance(IblVSOut i) : SV_Target
{
    int face = (int)(ibl_p0.x + 0.5);
    float3 N = ibl_face_dir(face, i.uv);
    float3 up = (abs(N.y) < 0.999) ? float3(0.0, 1.0, 0.0) : float3(1.0, 0.0, 0.0);
    float3 right = normalize(cross(up, N));
    up = cross(N, right);

    float3 irr = float3(0.0, 0.0, 0.0);
    float sample_count = 0.0;
    const int PHI_STEPS = 24;
    const int THETA_STEPS = 8;
    [loop]
    for (int pi = 0; pi < PHI_STEPS; ++pi)
    {
        float phi = ((float)pi + 0.5) * (IBL_TWO_PI / (float)PHI_STEPS);
        float cp = cos(phi);
        float sp = sin(phi);
        [loop]
        for (int ti = 0; ti < THETA_STEPS; ++ti)
        {
            float theta = ((float)ti + 0.5) * (0.5 * IBL_PI / (float)THETA_STEPS);
            float st = sin(theta);
            float ct = cos(theta);
            float3 tangent_sample = float3(st * cp, st * sp, ct);
            float3 sample_vec = tangent_sample.x * right + tangent_sample.y * up + tangent_sample.z * N;
            irr += tex_src_cube.SampleLevel(smp_src, sample_vec, 0.0).rgb * (ct * st);
            sample_count += 1.0;
        }
    }
    irr = IBL_PI * irr / max(sample_count, 1.0);
    return float4(irr, 1.0);
}

// 6. Specular GGX prefiltered radiance mip
float4 ps_prefilter(IblVSOut i) : SV_Target
{
    int face = (int)(ibl_p0.x + 0.5);
    float roughness = clamp(ibl_p0.y, 0.0, 1.0);
    float3 N = ibl_face_dir(face, i.uv);
    if (roughness < 0.01)
    {
        return float4(tex_src_cube.SampleLevel(smp_src, N, 0.0).rgb, 1.0);
    }
    float3 V = N;
    float3 prefiltered = float3(0.0, 0.0, 0.0);
    float total_weight = 0.0;
    const uint SAMPLE_COUNT = 64u;
    [loop]
    for (uint s = 0u; s < SAMPLE_COUNT; ++s)
    {
        float2 xi = ibl_hammersley(s, SAMPLE_COUNT);
        float3 H = ibl_importance_sample_ggx(xi, N, roughness);
        float3 L = normalize(2.0 * dot(V, H) * H - V);
        float NoL = max(dot(N, L), 0.0);
        if (NoL > 0.0)
        {
            prefiltered += tex_src_cube.SampleLevel(smp_src, L, 0.0).rgb * NoL;
            total_weight += NoL;
        }
    }
    prefiltered /= max(total_weight, 1e-5);
    return float4(prefiltered, 1.0);
}

// 7. HDR Skybox pass (drawn at far depth plane inside main HDR pass)
struct SkyVSOut
{
    float4 pos : SV_Position;
    float3 dir : TEXCOORD0;
};

SkyVSOut vs_skybox(uint vid : SV_VertexID)
{
    SkyVSOut o;
    float2 uv = float2((vid == 2u) ? 2.0 : 0.0, (vid == 1u) ? 2.0 : 0.0);
    float2 ndc = float2(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0);
    o.pos = float4(ndc.x, ndc.y, sky_fwd.w, 1.0);
    o.dir = sky_fwd.xyz + sky_right.xyz * ndc.x + sky_up.xyz * ndc.y;
    return o;
}

float4 ps_skybox(SkyVSOut i) : SV_Target
{
    float3 col = tex_src_cube.SampleLevel(smp_src, normalize(i.dir), 0.0).rgb * sky_right.w;
    return float4(col, 1.0);
}
