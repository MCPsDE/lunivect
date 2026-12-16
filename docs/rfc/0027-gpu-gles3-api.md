# RFC-0027：`include/lunivect/gpu_gles3.h` GLES 3.0 / OpenGL 3.3 嵌入公共 API

> 状态：**Draft（待审定）** · 起草：Neon · 审查：Claude（首席架构师）
> 关联任务：`T7-GPU-01`（`docs/tasks/phase5-7-taskbook.md` §3）
> 上游规范：`ADR-0020`（OpenGL ES 3.0 / 桌面 OpenGL 3.3 共用兼容后端与着色器策略）、`RFC-0021`（C ABI 与结构体演进）、`docs/architecture/05-context-and-embedding.md`、`include/lunivect/gpu_d3d11.h`

---

## 1. 目标

在 `T7-GPU-01` 动工前，完整定义 `include/lunivect/gpu_gles3.h` 的全部公共 C17/C++17 符号（结构体、标志位、函数签名、`@thread`、`@ownership`、`@return` 与稳定性标注），严格对齐已接受的 `ADR-0020` §6 与 §7。

- 不在公共头中引入 `<GLES3/gl3.h>`、`<EGL/egl.h>` 或 `<GL/gl.h>`；使用 `uint32_t` 承载 GL 对象名（`GLuint` 在所有目标平台均为 32 位无符号整数），保持头文件零系统 GL 依赖。
- 结构体首字段均为 `uint32_t size`（遵循 `RFC-0021` §3.2），并提供内联 `*_init()` / `*_default()` 辅助函数。
- 嵌入契约遵循 `ADR-0020` §6.1–§6.2：宿主确保调用任意 `lnv_gpu_*` / `lnv_render2d_*` 前已导入的 GL/GLES3 上下文在 `LnvContext` 属主线程处于 current 状态；Lunivect 在嵌入模式下绝不调用 `eglMakeCurrent` / `wglMakeCurrent` / `glXMakeCurrent`，绝不销毁宿主上下文或宿主传入的 `GLuint` 纹理/FBO。
- **非嵌入（独立窗口）模式**：继续通过 `include/lunivect/gpu.h` 的 `lnv_gpu_device_create` 创建，并在内部通过 `ADR-0020` §2.2 窗口/上下文适配层（Android `ANativeWindow`/EGL 1.4、Linux X11/Wayland EGL、Windows WGL）管理上下文与交换链。
- **`include/lunivect/gpu.h` 增量枚举值**（对齐 `ADR-0020` OQ-1 / OQ-2，仅增量追加、不破坏 `stable` ABI）：
  - `LnvGpuBackend`：`#define LNV_GPU_BACKEND_GLES3 5u`（涵盖 OpenGL ES 3.0+ 与桌面 OpenGL 3.3 Core）；
  - `LnvGpuShaderFormat`：`#define LNV_GPU_SHADER_GLSL_ES3 6u`、`#define LNV_GPU_SHADER_GLSL_330 7u`。
- **设备丢失后零 GL 调用不变量**：一旦触发 `lnv_gpu_device_lost`，GLES3 后端（包括 `lnv_gpu_texture_destroy` 销毁导入纹理/FBO 及 `lnv_gpu_device_destroy`）**绝不再调用任何 GL 函数**，仅丢弃整数对象名与释放 CPU 侧状态（因宿主上下文此时可能已被销毁）。

---

## 2. 公共 C API（`include/lunivect/gpu_gles3.h`，`@stability experimental`）

> 初期标为 `@stability experimental`（跟随 `T7-GPU-01` 首版），经 Phase 7 真机与桌面验证后在发布前评估晋升 `stable`。

```c
/*
 * Lunivect GPU - OpenGL ES 3.0 / Desktop OpenGL 3.3 specifics: importing a host context
 * (Embedded mode), host texture / FBO import, and state-preservation contract.
 * SPDX-License-Identifier: MIT
 *
 * Ownership & current-context rules: ADR-0020 §6 and docs/architecture/05-context-and-embedding.md §3.
 * @stability experimental
 */
#ifndef LUNIVECT_GPU_GLES3_H
#define LUNIVECT_GPU_GLES3_H

#include "lunivect/gpu.h"

LNV_EXTERN_C_BEGIN

typedef uint32_t LnvGpuGles3ImportFlags;
/* Host resets its own GL state after Lunivect submits; skip glGet* save/restore around execute. */
#define LNV_GPU_GLES3_IMPORT_ASSUME_DIRTY 0x1u

typedef void *(*LnvGpuGles3GetProcAddress)(const char *name, void *user);

typedef struct LnvGpuGles3Import {
    uint32_t size;                              /* = sizeof(LnvGpuGles3Import) */
    LnvGpuGles3GetProcAddress get_proc_address; /* required: resolves GL / GLES3 entry points */
    void *get_proc_user;                        /* passed through to get_proc_address */
    LnvGpuGles3ImportFlags flags;               /* 0 = save & restore host GL state */
} LnvGpuGles3Import;

LNV_INLINE LnvGpuGles3Import lnv_gpu_gles3_import_default(void)
{
    LnvGpuGles3Import d;
    d.size = (uint32_t)sizeof(LnvGpuGles3Import);
    d.get_proc_address = NULL;
    d.get_proc_user = NULL;
    d.flags = 0u;
    return d;
}

/**
 * Wrap a host's current OpenGL ES 3.0+ or desktop OpenGL 3.3 Core context.
 * By default saves and restores the host GL state documented in ADR-0020 §6.2 around
 * execute/resource calls; LNV_GPU_GLES3_IMPORT_ASSUME_DIRTY skips state save/restore.
 * @thread owner thread of `ctx` (with the host GL/GLES3 context current)
 * @ownership Borrows `ctx` and `import`; the host MUST keep the GL context alive and current
 *            on this thread until `lnv_gpu_device_destroy` completes.
 * @return LNV_OK, LNV_ERR_INVALID_ARGUMENT, LNV_ERR_UNSUPPORTED (context version below
 *         GLES 3.0 / GL 3.3 Core or required entry points missing), or LNV_ERR_OUT_OF_MEMORY.
 * @stability experimental
 */
LNV_API LnvResult lnv_gpu_device_import_gles3(LnvContext *ctx, const LnvGpuGles3Import *import,
                                              const LnvGpuDeviceDesc *desc, LnvGpuDevice **out_device);

/**
 * Embedded mode, after lnv_gpu_device_lost: adopt the host's new current GL/GLES3 context
 * and recreate live Lunivect objects (RFC-0001). Imported textures/FBOs must be destroyed first.
 * @thread owner thread (with the new host GL/GLES3 context current)
 * @ownership Borrows `device` and `import` under the same rules as `lnv_gpu_device_import_gles3`.
 * @return LNV_OK, LNV_ERR_INVALID_ARGUMENT, LNV_ERR_PRECONDITION (not lost, frame open, or
 *         imported textures/FBOs still alive), or LNV_ERR_UNSUPPORTED.
 * @stability experimental
 */
LNV_API LnvResult lnv_gpu_device_restore_gles3(LnvGpuDevice *device, const LnvGpuGles3Import *import);

typedef struct LnvGpuGles3TextureImport {
    uint32_t size;                 /* = sizeof(LnvGpuGles3TextureImport) */
    uint32_t texture;              /* GLuint 2D texture name owned by host */
    uint32_t width;
    uint32_t height;
    LnvGpuFormat format;
    LnvGpuTextureUsage usage;      /* RENDER_TARGET, SAMPLED, COPY_SRC, COPY_DST */
    bool y_up;                     /* true if GL bottom-left origin (typical host texture); false if top-down */
    const char *debug_name;        /* optional, copied */
} LnvGpuGles3TextureImport;

LNV_INLINE LnvGpuGles3TextureImport lnv_gpu_gles3_texture_import_default(void)
{
    LnvGpuGles3TextureImport d;
    d.size = (uint32_t)sizeof(LnvGpuGles3TextureImport);
    d.texture = 0u;
    d.width = 0u;
    d.height = 0u;
    d.format = LNV_GPU_FORMAT_RGBA8_UNORM;
    d.usage = LNV_GPU_TEXTURE_SAMPLED;
    d.y_up = true;
    d.debug_name = NULL;
    return d;
}

/**
 * Import a host-owned GLuint 2D texture into a GLES3/GL33 LnvGpuDevice.
 * Note: OpenGL ES 3.0 has no `glGetTexLevelParameter`; `width`, `height`, and `format` are
 * guaranteed by the host. A mismatch may produce visual artifacts, never out-of-bounds memory access.
 * @thread owner thread (with the imported GL/GLES3 context current)
 * @ownership Host keeps ownership of `import->texture`; Lunivect does NOT delete it on
 *            `lnv_gpu_texture_destroy` (and calls no GL functions after `lnv_gpu_device_lost`).
 *            Host must keep `texture` alive until `lnv_gpu_texture_destroy`.
 * @return LNV_OK, LNV_ERR_INVALID_ARGUMENT, LNV_ERR_UNSUPPORTED (non-GLES3 device or unsupported
 *         format/usage), or LNV_ERR_OUT_OF_MEMORY.
 * @stability experimental
 */
LNV_API LnvResult lnv_gpu_texture_import_gles3(LnvGpuDevice *device,
                                               const LnvGpuGles3TextureImport *import,
                                               LnvGpuTexture *out_texture);

typedef struct LnvGpuGles3FboImport {
    uint32_t size;                 /* = sizeof(LnvGpuGles3FboImport) */
    uint32_t fbo;                  /* GLuint framebuffer object name owned by host (may be 0 or non-zero e.g. QOpenGLWidget) */
    uint32_t width;
    uint32_t height;
    LnvGpuFormat format;
    uint32_t sample_count;         /* default 1u; > caps.max_msaa_samples returns LNV_ERR_UNSUPPORTED */
    bool y_up;                     /* true for standard GL bottom-left FBOs */
    const char *debug_name;        /* optional, copied */
} LnvGpuGles3FboImport;

LNV_INLINE LnvGpuGles3FboImport lnv_gpu_gles3_fbo_import_default(void)
{
    LnvGpuGles3FboImport d;
    d.size = (uint32_t)sizeof(LnvGpuGles3FboImport);
    d.fbo = 0u;
    d.width = 0u;
    d.height = 0u;
    d.format = LNV_GPU_FORMAT_RGBA8_UNORM;
    d.sample_count = 1u;
    d.y_up = true;
    d.debug_name = NULL;
    return d;
}

/**
 * Wrap a host-owned framebuffer object (e.g. Qt QOpenGLWidget::defaultFramebufferObject() or
 * Android GLSurfaceView FBO) as a color-only, write-only RENDER_TARGET LnvGpuTexture handle (ADR-0020 OQ-4).
 * Rendering that requires depth/stencil must render to a Lunivect-owned target first and composite;
 * pairing an imported FBO with a Lunivect depth texture in the same render pass returns LNV_ERR_UNSUPPORTED.
 * @thread owner thread (with the imported GL/GLES3 context current)
 * @ownership Host keeps ownership of `import->fbo`; Lunivect does NOT delete it on
 *            `lnv_gpu_texture_destroy` (and calls no GL functions after `lnv_gpu_device_lost`).
 * @return LNV_OK, LNV_ERR_INVALID_ARGUMENT, LNV_ERR_UNSUPPORTED (incl. sample_count > max_msaa_samples),
 *         or LNV_ERR_OUT_OF_MEMORY.
 * @stability experimental
 */
LNV_API LnvResult lnv_gpu_texture_import_gles3_fbo(LnvGpuDevice *device,
                                                   const LnvGpuGles3FboImport *import,
                                                   LnvGpuTexture *out_texture);

LNV_EXTERN_C_END

#endif /* LUNIVECT_GPU_GLES3_H */
