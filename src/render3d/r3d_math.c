/*
 * Lunivect Render3D - camera matrices, frustum culling, AABB transforms, and skin packing.
 * SPDX-License-Identifier: MIT
 */
#include "r3d_internal.h"

static bool r3d_isfinite_(float v)
{
    return isfinite(v) != 0;
}

bool lnv_r3d_vec3_is_finite_(LnvVec3 v)
{
    return r3d_isfinite_(v.x) && r3d_isfinite_(v.y) && r3d_isfinite_(v.z);
}

bool lnv_r3d_mat4_is_finite_(const LnvMat4 *m)
{
    int i;
    if (m == NULL) return false;
    for (i = 0; i < 16; ++i) {
        if (!r3d_isfinite_(m->m[i])) return false;
    }
    return true;
}

LnvMat4 lnv_r3d_mat4_look_at(LnvVec3 eye, LnvVec3 target, LnvVec3 up)
{
    LnvVec3 f, s, u;
    LnvMat4 r;
    if (!lnv_r3d_vec3_is_finite_(eye) || !lnv_r3d_vec3_is_finite_(target) || !lnv_r3d_vec3_is_finite_(up)) {
        return lnv_mat4_identity();
    }
    f = lnv_vec3_sub(target, eye);
    if (lnv_vec3_length(f) <= 1e-7f) return lnv_mat4_identity();
    f = lnv_vec3_normalize(f);

    s = lnv_vec3_cross(f, up);
    if (lnv_vec3_length(s) <= 1e-7f) return lnv_mat4_identity();
    s = lnv_vec3_normalize(s);

    u = lnv_vec3_cross(s, f);

    /* Right-handed view matrix: camera looks along -Z, +X right, +Y up. */
    r = lnv_mat4_identity();
    r.m[0] = s.x;   r.m[4] = s.y;   r.m[8]  = s.z;   r.m[12] = -lnv_vec3_dot(s, eye);
    r.m[1] = u.x;   r.m[5] = u.y;   r.m[9]  = u.z;   r.m[13] = -lnv_vec3_dot(u, eye);
    r.m[2] = -f.x;  r.m[6] = -f.y;  r.m[10] = -f.z;  r.m[14] =  lnv_vec3_dot(f, eye);
    r.m[3] = 0.0f;  r.m[7] = 0.0f;  r.m[11] = 0.0f;  r.m[15] = 1.0f;
    return r;
}

static LnvMat4 r3d_proj_perspective_infinite_rev_z_(float fov_y, float aspect, float z_near)
{
    LnvMat4 r;
    float f = 1.0f / tanf(fov_y * 0.5f);
    memset(&r, 0, sizeof(r));
    r.m[0] = f / aspect;
    r.m[5] = f;
    /* Right-handed infinite reverse-Z: z_view = -z_near -> z_ndc = 1.0; z_view -> -inf -> z_ndc = 0.0 */
    r.m[10] = 0.0f;
    r.m[11] = -1.0f;
    r.m[14] = z_near;
    return r;
}

static LnvMat4 r3d_proj_perspective_standard_z_(float fov_y, float aspect, float z_near, float z_far)
{
    LnvMat4 r;
    float f = 1.0f / tanf(fov_y * 0.5f);
    memset(&r, 0, sizeof(r));
    r.m[0] = f / aspect;
    r.m[5] = f;
    /* Right-handed standard-Z [0, 1]: z_view = -z_near -> 0.0; z_view = -z_far -> 1.0 */
    r.m[10] = -z_far / (z_far - z_near);
    r.m[11] = -1.0f;
    r.m[14] = -(z_far * z_near) / (z_far - z_near);
    return r;
}

static LnvMat4 r3d_proj_ortho_rev_z_(float half_w, float half_h, float z_near, float z_far)
{
    LnvMat4 r = lnv_mat4_identity();
    float inv_dz = 1.0f / (z_far - z_near);
    r.m[0] = 1.0f / half_w;
    r.m[5] = 1.0f / half_h;
    /* Right-handed ortho reverse-Z: z_view = -z_near -> 1.0; z_view = -z_far -> 0.0 */
    r.m[10] = inv_dz;
    r.m[14] = z_far * inv_dz;
    return r;
}

LnvMat4 lnv_r3d_proj_matrix_(const LnvR3dCamera *cam, float aspect, bool reverse_z)
{
    float z_near = cam->z_near;
    float z_far = cam->z_far;
    if (cam->projection == LNV_R3D_PROJ_ORTHOGRAPHIC) {
        float w = cam->ortho_width > 0.0f ? cam->ortho_width : 2.0f;
        float h = cam->ortho_height > 0.0f ? cam->ortho_height : (w / aspect);
        float zf = z_far > z_near ? z_far : (z_near + LNV_R3D_STANDARD_Z_FAR_CLAMP);
        if (reverse_z) {
            return r3d_proj_ortho_rev_z_(w * 0.5f, h * 0.5f, z_near, zf);
        }
        return lnv_mat4_ortho(-w * 0.5f, w * 0.5f, -h * 0.5f, h * 0.5f, z_near, zf);
    }

    if (reverse_z) {
        if (z_far <= 0.0f) {
            return r3d_proj_perspective_infinite_rev_z_(cam->fov_y_rad, aspect, z_near);
        }
        return lnv_mat4_perspective_reverse_z(cam->fov_y_rad, aspect, z_near, z_far);
    } else {
        float zf = z_far > 0.0f ? z_far : LNV_R3D_STANDARD_Z_FAR_CLAMP;
        if (zf <= z_near) zf = z_near + LNV_R3D_STANDARD_Z_FAR_CLAMP;
        return r3d_proj_perspective_standard_z_(cam->fov_y_rad, aspect, z_near, zf);
    }
}

static void r3d_norm_plane_(float p[4])
{
    float len = sqrtf(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]);
    if (len > 1e-8f) {
        float inv = 1.0f / len;
        p[0] *= inv;
        p[1] *= inv;
        p[2] *= inv;
        p[3] *= inv;
    } else {
        p[0] = 0.0f;
        p[1] = 0.0f;
        p[2] = 0.0f;
        p[3] = 1.0f; /* degenerate plane (e.g. infinite far): treat everything as inside */
    }
}

void lnv_r3d_extract_frustum_(const LnvMat4 *vp, bool reverse_z, LnvR3dFrustum_ *out)
{
    /* Column-major LnvMat4 rows r = 0..3: row_r = (m[0+r], m[4+r], m[8+r], m[12+r]).
     * Clip space [0, 1] for z and [-w, w] for x, y:
     *   Left:   row3 + row0 >= 0
     *   Right:  row3 - row0 >= 0
     *   Bottom: row3 + row1 >= 0
     *   Top:    row3 - row1 >= 0
     *   z >= 0: row2 >= 0        (far for reverse-Z, near for standard-Z)
     *   z <= w: row3 - row2 >= 0 (near for reverse-Z, far for standard-Z)
     */
    const float *m = vp->m;
    float r0[4], r1[4], r2[4], r3[4];
    int c;
    for (c = 0; c < 4; ++c) {
        r0[c] = m[c * 4 + 0];
        r1[c] = m[c * 4 + 1];
        r2[c] = m[c * 4 + 2];
        r3[c] = m[c * 4 + 3];
    }
    for (c = 0; c < 4; ++c) {
        out->planes[0][c] = r3[c] + r0[c]; /* Left */
        out->planes[1][c] = r3[c] - r0[c]; /* Right */
        out->planes[2][c] = r3[c] + r1[c]; /* Bottom */
        out->planes[3][c] = r3[c] - r1[c]; /* Top */
        if (reverse_z) {
            out->planes[4][c] = r3[c] - r2[c]; /* Near (z <= w) */
            out->planes[5][c] = r2[c];         /* Far  (z >= 0) */
        } else {
            out->planes[4][c] = r2[c];         /* Near (z >= 0) */
            out->planes[5][c] = r3[c] - r2[c]; /* Far  (z <= w) */
        }
    }
    for (c = 0; c < 6; ++c) {
        r3d_norm_plane_(out->planes[c]);
    }
}

LnvR3dBounds lnv_r3d_transform_bounds_(LnvR3dBounds local, const LnvMat4 *world)
{
    /* Arvo's fast O(1) AABB transform by affine/projective upper-3x3 + translation. */
    LnvVec3 center = lnv_vec3((local.min.x + local.max.x) * 0.5f,
                              (local.min.y + local.max.y) * 0.5f,
                              (local.min.z + local.max.z) * 0.5f);
    LnvVec3 extent = lnv_vec3((local.max.x - local.min.x) * 0.5f,
                              (local.max.y - local.min.y) * 0.5f,
                              (local.max.z - local.min.z) * 0.5f);
    const float *m = world->m;
    LnvVec3 wc, we;
    LnvR3dBounds out;

    wc.x = m[0] * center.x + m[4] * center.y + m[8]  * center.z + m[12];
    wc.y = m[1] * center.x + m[5] * center.y + m[9]  * center.z + m[13];
    wc.z = m[2] * center.x + m[6] * center.y + m[10] * center.z + m[14];

    we.x = fabsf(m[0]) * extent.x + fabsf(m[4]) * extent.y + fabsf(m[8])  * extent.z;
    we.y = fabsf(m[1]) * extent.x + fabsf(m[5]) * extent.y + fabsf(m[9])  * extent.z;
    we.z = fabsf(m[2]) * extent.x + fabsf(m[6]) * extent.y + fabsf(m[10]) * extent.z;

    out.min = lnv_vec3_sub(wc, we);
    out.max = lnv_vec3_add(wc, we);
    return out;
}

bool lnv_r3d_frustum_intersects_bounds_(const LnvR3dFrustum_ *frustum, LnvR3dBounds b)
{
    int i;
    for (i = 0; i < 6; ++i) {
        const float *p = frustum->planes[i];
        float px = p[0] >= 0.0f ? b.max.x : b.min.x;
        float py = p[1] >= 0.0f ? b.max.y : b.min.y;
        float pz = p[2] >= 0.0f ? b.max.z : b.min.z;
        if (p[0] * px + p[1] * py + p[2] * pz + p[3] < 0.0f) {
            return false;
        }
    }
    return true;
}

LnvVec3 lnv_r3d_camera_pos_from_view_(const LnvMat4 *view)
{
    LnvMat4 inv;
    if (lnv_mat4_invert(*view, &inv)) {
        return lnv_vec3(inv.m[12], inv.m[13], inv.m[14]);
    }
    return lnv_vec3(0.0f, 0.0f, 0.0f);
}

LnvVec3 lnv_r3d_camera_forward_from_view_(const LnvMat4 *view)
{
    /* Row 2 of view matrix is -forward in world space (camera looks down -Z). */
    LnvVec3 fwd = lnv_vec3(-view->m[2], -view->m[6], -view->m[10]);
    float len = lnv_vec3_length(fwd);
    if (len > 1e-7f) return lnv_vec3_scale(fwd, 1.0f / len);
    return lnv_vec3(0.0f, 0.0f, -1.0f);
}

void lnv_r3d_pack_skin_joints_3x4_(const LnvMat4 *joints, uint32_t count, float *out_floats)
{
    /* RFC-0024 §2.2: pack up to 256 column-major LnvMat4 affine matrices into 3x4 row-major
     * float4[3] blocks (48 bytes/joint; 256 * 48 = 12,288 B <= 16,384 B GLES 3.0 UBO ceiling). */
    uint32_t i;
    if (count > LNV_R3D_MAX_JOINTS) count = LNV_R3D_MAX_JOINTS;
    for (i = 0u; i < count; ++i) {
        const float *m = joints[i].m;
        float *dst = out_floats + (size_t)i * 12u;
        /* Row 0 */
        dst[0] = m[0]; dst[1] = m[4]; dst[2] = m[8];  dst[3] = m[12];
        /* Row 1 */
        dst[4] = m[1]; dst[5] = m[5]; dst[6] = m[9];  dst[7] = m[13];
        /* Row 2 */
        dst[8] = m[2]; dst[9] = m[6]; dst[10] = m[10]; dst[11] = m[14];
    }
}
