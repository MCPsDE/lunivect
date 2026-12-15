# RFC-0022: GPU API 1.0 冻结前适配修订（B-01 至 B-10）与 Phase 6 3D / 计算 RHI 扩展

- 状态：**Accepted（2026-12-14，Claude，PR #218；2026-12-15 依 `T6-RFC-01b` 修订 10 项规范核对发现，3 项 Rev-OQ 已由 Claude 定案）**
- 作者：Neon
- 审查者：Claude（首席架构师）
- 关联任务 / ADR / RFC：`T6-RFC-01`、`T6-GPU-01`、`T4S-GPU-01`（PR #216，B-01 至 B-10 定案）、`docs/tasks/phase5-7-taskbook.md`（PR #217 §2 第 1 行）、`docs/rendering/01-rhi.md`、`docs/rendering/03-renderer3d-scene3d.md`、`docs/rendering/04-backend-fit-d3d12-gles3.md`、`docs/rfc/0005-gpu-texture-arrays-and-timing.md`、`docs/rfc/0021-host-interface-evolution-and-abi.md`、`DECISIONS.md`（2026-12-14）

---

## 1. 动机与范围

本 RFC 在 Lunivect 1.0 正式冻结 `include/lunivect/gpu.h` 之前，一次性完成两项紧密关联的 RHI 演进，避免 1.0 发布后因 D3D12、OpenGL ES 3.0 / 桌面 GL 3.3 或 Render3D 被迫破坏 ABI：

1. **落地 `T4S-GPU-01`（PR #216）中架构师对 B-01 至 B-10 的全部定案**：
   - 补齐按设备格式能力查询（B-01）与交换链首选格式查询（B-02），消除静态格式表与硬编码 `BGRA8_UNORM` 对移动端 Vulkan 与 GLES 3.0 的阻塞；
   - 将公开 `*_COUNT` 哨兵宏移入内部头（B-03），为 1.x 格式/后端/表面增量留出无损空间；
   - 明确多目标独立混合（B-04）、运行时槽位/UBO 上限（B-05，含全仓内置着色器实盘核查与 Render2D `ClipTable` ≤ 16 KiB 收敛）、`base_vertex` 能力位（B-06）；
   - 按 **B-07 方案 C** 将 `LnvGpuCaps` 升级为 `RFC-0021` 第 ② 类带首字段 `uint32_t size` 的可扩展输出结构，一次补齐所有已知能力位与 3D/计算上限字段；
   - 补齐文档契约澄清（B-08、B-09）与 **`SV_VertexID` / `SV_InstanceID` 跨后端实测与工具链对齐（B-10）**。
2. **补齐 Phase 6 3D 渲染与计算管线所需的全部 RHI 原语**：
   - 深度/模板格式、附件、管线状态、比较采样器与反向 Z 语义；
   - MSAA 纹理、管线采样数与渲染通道自动 Resolve；
   - 立方体贴图（`CUBE` / `CUBE_ARRAY`）与 `2D_ARRAY` 渲染目标（含附件 `mip_level` / `array_layer` 选择）；
   - 计算着色器、独立 `LnvGpuComputePipeline` 句柄、计算通道、`dispatch` / `dispatch_indirect` 与 `STORAGE` 缓冲/纹理；
   - `INDIRECT` 绘制缓冲与 `draw_indirect` / `draw_indexed_indirect`；
   - 逐项定义在 OpenGL ES 3.0 核心缺失时的能力位与 `LNV_ERR_UNSUPPORTED` 返回契约。

### 非目标（不在本 RFC 范围）

- D3D12 后端具体实现方案、D3D11/D3D12 选择规则与 `gpu_d3d12.h` 嵌入契约：归 `T6-ADR-01`（`ADR-0019`）；
- OpenGL ES 3.0 / 桌面 GL 3.3 后端枚举名（`LNV_GPU_BACKEND_*`、`LNV_GPU_SHADER_*`）、GLSL ES 300 工具链细节与 `gpu_gles3.h` 嵌入契约：归 `T7-ADR-01`（`ADR-0020`）；
- 多队列异步计算、光线追踪、Mesh Shader、Tessellation、Geometry Shader、3D 体积纹理与 WebGL 2.0 后端（1.0 之外）。

---

## 2. 第一部分：`T4S-GPU-01` 适配修订（B-01 至 B-10）

### 2.1 B-01：按设备格式能力查询（`lnv_gpu_device_format_features`）

在 `include/lunivect/gpu.h` 中新增位标志与设备查询函数：

```c
typedef uint32_t LnvGpuFormatFeatures;
#define LNV_GPU_FORMAT_FEATURE_SAMPLED       0x01u /* usable with LNV_GPU_TEXTURE_SAMPLED */
#define LNV_GPU_FORMAT_FEATURE_FILTERABLE    0x02u /* supports LNV_GPU_FILTER_LINEAR sampling & mip filtering */
#define LNV_GPU_FORMAT_FEATURE_RENDER_TARGET 0x04u /* usable with LNV_GPU_TEXTURE_RENDER_TARGET */
#define LNV_GPU_FORMAT_FEATURE_BLENDABLE     0x08u /* supports LnvGpuBlendState::enabled on a render target */
#define LNV_GPU_FORMAT_FEATURE_SWAPCHAIN     0x10u /* supported by this device's default swapchain path */
#define LNV_GPU_FORMAT_FEATURE_DEPTH_STENCIL 0x20u /* usable with LNV_GPU_TEXTURE_DEPTH_STENCIL */
#define LNV_GPU_FORMAT_FEATURE_STORAGE       0x40u  /* usable with LNV_GPU_TEXTURE_STORAGE (write-only UAV in 1.0) */
#define LNV_GPU_FORMAT_FEATURE_MSAA          0x80u  /* supports sample_count > 1 rendering (up to max_msaa_samples) */
#define LNV_GPU_FORMAT_FEATURE_MSAA_RESOLVE  0x100u /* supports average MSAA resolve_texture (never set on integer formats such as R32_UINT) */

/**
 * Query the usages supported for `format` on `device` (RFC-0022 B-01).
 * The feature table is fixed at device creation and never changes until recovery.
 * @return Bitmask of LNV_GPU_FORMAT_FEATURE_*, or 0 if `device` is NULL or `format` is unknown/unsupported.
 * @ownership Borrows `device`.
 * @thread any-thread
 * @stability stable
 */
LNV_API LnvGpuFormatFeatures lnv_gpu_device_format_features(const LnvGpuDevice *device, LnvGpuFormat format);
```

语义与规则：
1. **线程安全**：后端在设备创建（及恢复）期间一次性查出全部受支持格式的能力位，写入设备不可变定长数组；运行期 `lnv_gpu_device_format_features` 纯只读查表，满足 `@thread any-thread`。
2. **`LnvGpuFormatInfo` 布局零变更**：仅修订 `renderable`、`blendable`、`filterable` 字段注释为“D3D11/Vulkan/Metal 桌面基线下的典型能力，不同设备（如移动 Vulkan、Apple Silicon 无 D24S8、GLES 3.0）的实际支持以 `lnv_gpu_device_format_features` 为准”。
3. **统一校验收紧**：
   - `lnv_gpu_texture_create` 校验纹理 `usage` 与 `sample_count > 1` 时，从“只查静态 `LnvGpuFormatInfo`”改为查 `lnv_gpu_device_format_features(device, desc->format)`；所需位缺失返回 `LNV_ERR_UNSUPPORTED`；
   - `lnv_gpu_pipeline_create` 校验每个颜色目标具备 `RENDER_TARGET`（启用混合时另需 `BLENDABLE`）、深度附件具备 `DEPTH_STENCIL`、`sample_count > 1` 具备 `MSAA`，缺失返回 `LNV_ERR_UNSUPPORTED`；
   - `lnv_gpu_cmd_begin_render_pass` 校验 `resolve_texture` 时要求格式具备 `LNV_GPU_FORMAT_FEATURE_MSAA_RESOLVE`（整数颜色格式如 `LNV_GPU_FORMAT_R32_UINT` 永不置该位，尝试均值 Resolve 返回 `LNV_ERR_UNSUPPORTED`）。
4. **深度格式静态信息**：新增的 4 种深度/模板格式（§3.1）在 `LnvGpuFormatInfo` 中 `srgb = false`、`renderable = false`、`blendable = false`、`filterable = false`，其采样/深度用途完全通过 `lnv_gpu_device_format_features` 的 `DEPTH_STENCIL` / `SAMPLED` / `FILTERABLE` / `MSAA` 位表达。

### 2.2 B-02：默认交换链首选格式与 `lnv_gpu_swapchain_format`

```c
/**
 * Return the concrete pixel format chosen for `swapchain` (RFC-0022 B-02).
 * Useful when LnvGpuSwapchainDesc::format was LNV_GPU_FORMAT_UNDEFINED (0).
 * @return A concrete LnvGpuFormat, or LNV_GPU_FORMAT_UNDEFINED if `swapchain` is NULL.
 * @ownership Borrows `swapchain`.
 * @thread any-thread
 * @stability stable
 */
LNV_API LnvGpuFormat lnv_gpu_swapchain_format(const LnvGpuSwapchain *swapchain);
```

语义与规则：
1. **`LnvGpuSwapchainDesc::format = 0`（`LNV_GPU_FORMAT_UNDEFINED`）**：语义由“硬编码 `BGRA8_UNORM`”改为“**选择本设备与该 surface 的首选交换链格式**”：
   - D3D11 / D3D12 / Metal：`BGRA8_UNORM`；
   - Vulkan：查询 `vkGetPhysicalDeviceSurfaceFormatsKHR`，按优先级 `BGRA8_UNORM` → `RGBA8_UNORM` → 首个受支持的非 sRGB 8-bit 交换链格式选择（兼容 Android Vulkan surface 仅暴露 `RGBA8_UNORM` 的情况）；
   - 未来 GLES 3.0：`RGBA8_UNORM`。
2. **显式指定格式**：若调用方显式指定非 0 格式且 surface/后端不支持，返回 `LNV_ERR_UNSUPPORTED`。
3. **上层联动修复（`T6-GPU-01` 必做）**：
   - `src/gpu/common/swapchain.c:53` 不再把 `0` 强改成 `LNV_GPU_FORMAT_BGRA8_UNORM`，而是透传给后端并接收后端选定的实际格式存入 `sc->format`；
   - `src/app/app.c:1191` 改为 `w->format = lnv_gpu_swapchain_format(w->sc);`；
   - Render2D（`src/render2d/render2d.c:61-72` 已支持 `RGBA8_UNORM` 与 `BGRA8_UNORM` 等 5 种用户目标格式）及 `examples/`、`apps/` 一律使用 `lnv_gpu_swapchain_format` 作为主目标管线格式，消除对 `BGRA8_UNORM` 的写死假设。

### 2.3 B-03：公共 `*_COUNT` 哨兵宏移入内部头

- **移出公共头文件**（按定案）：
  - `include/lunivect/gpu.h` 移除：`LNV_GPU_FORMAT_COUNT`、`LNV_GPU_SHADER_FORMAT_COUNT`、`LNV_GPU_PRESENT_MODE_COUNT`、`LNV_GPU_VERTEX_FORMAT_COUNT`、`LNV_GPU_BLEND_FACTOR_COUNT`；
  - `include/lunivect/core/native.h` 移除：`LNV_NATIVE_SURFACE_KIND_COUNT`；
  - 对应内部计数宏迁至 `src/gpu/common/gpu_internal.h`（`LNV_GPU_*_COUNT_`）与 `src/core/native.c`（`LNV_NATIVE_SURFACE_KIND_COUNT_`）。
- **暂不预留 GLES 枚举**：按架构师定案，本 RFC **不**新增 `LNV_GPU_BACKEND_GLES3` 或 `LNV_GPU_SHADER_GLSL_ES3`；GLES 3.0 与桌面 GL 3.3 共用后端的枚举名与数值由 `T7-ADR-01`（`ADR-0020`）定案后纯增量加入。

### 2.4 B-04：多颜色目标独立混合/写掩码

- 在 `LnvGpuCaps::features` 中定义 `LNV_GPU_FEATURE_INDEPENDENT_BLEND`：
  - D3D11 / D3D12 / Metal：恒置 1；
  - Vulkan：反映 `VkPhysicalDeviceFeatures::independentBlend`（`src/gpu/vulkan/vulkan.c:2904` 已采集）；
  - GLES 3.0：无 `GL_EXT_draw_buffers_indexed` / GLES 3.2 时为 0。
- `lnv_gpu_pipeline_create` 校验（提升至公共层）：当 `color_target_count > 1` 且存在 `i > 0` 使 `color_targets[i].blend` 或 `color_targets[i].write_mask` 与 `color_targets[0]` 不同，且设备不含 `LNV_GPU_FEATURE_INDEPENDENT_BLEND` 时，返回 `LNV_ERR_UNSUPPORTED`。

### 2.5 B-05：静态上限常量约束 + 全仓内置着色器资源盘点

1. **API 注释明确**：`LNV_GPU_MAX_UNIFORM_SIZE`（65536）、`LNV_GPU_MAX_UNIFORM_SLOTS`（14）、`LNV_GPU_MAX_TEXTURE_SLOTS`（64）、`LNV_GPU_MAX_SAMPLER_SLOTS`（16）及新增 `LNV_GPU_MAX_STORAGE_SLOTS`（8）均为公共 API 声明上限；实际可用上限受运行时 `LnvGpuCaps` 设备上限约束，超出设备上限时 `shader_create`、`pipeline_create` 或 `cmd_set_bind_group` 返回 `LNV_ERR_LIMIT_EXCEEDED` 或 `LNV_ERR_UNSUPPORTED`。
2. **全仓内置着色器资源实盘盘点（对照 GLES 3.0 最低保证）**：

GLES 3.0 核心最低保证（ES 3.0.6 Table 6.31–6.33，详见 `docs/rendering/04-backend-fit-d3d12-gles3.md` §3.5）：单 UBO **`16,384 B`（16 KiB）**、每阶段 UBO **`12` 个**、片元阶段纹理采样单元 **`16` 个**（合并采样器计次）。实查仓库全部着色器源码（`src/render2d/shaders/`、`include/lunivect/shaders/`、`src/text/`、`src/game2d/`）：

| 内置着色器 / 模块 | 入口阶段 | UBO 数量（上限 12） | 各 UBO 大小（上限 16,384 B） | 独立纹理 × 采样器 | GLES 3.0 合并采样器数（上限 16） | 合规结论 |
|---|---|---|---|---|---|---|
| `render2d.hlsl` | `vs_main` / `vs_path` / `vs_custom` | 1（`FrameParams`） | `32 B` | 0 | 0 | 达标 |
| `render2d.hlsl` | `ps_main`（含 Text 灰/彩字形绘制） | 2（`FrameParams` + `ClipTable`） | `32 B` + **`20,480 B`** | 7 纹理 + 2 采样器 | **12**（`ramp×lin` 1 + `atlas×4×{lin,near}` 8 + `extra×{lin,near}` 2 + `mask×near` 1） | **`ClipTable` 超出 16 KiB！** |
| `render2d.hlsl` | `ps_path` | 2（`FrameParams` + `ClipTable`） | `32 B` + **`20,480 B`** | 2 纹理 + 2 采样器 | **2**（`ramp×lin` + `mask×near`） | **`ClipTable` 超出 16 KiB！** |
| `render2d_yuv.hlsl` | `vs_yuv` | 1（`FrameParams`） | `32 B` | 0 | 0 | 达标 |
| `render2d_yuv.hlsl` | `ps_yuv` | 2（`FrameParams` + `ClipTable`） | `32 B` + **`20,480 B`** | 4 纹理 + 2 采样器 | **7**（`p0/p1/p2×{lin,near}` 6 + `mask×near` 1） | **`ClipTable` 超出 16 KiB！** |
| `render2d_custom.hlsli`（含用户自定义） | `ps_custom` | ≤ 3（`FrameParams` + `ClipTable` + `LnvCustomUniforms`） | `32 B` + **`20,480 B`** + ≤ `256 B` | 3 纹理 + 2 采样器 | **3**（`tex0/tex1×lin` 2 + `mask×near` 1） | **`ClipTable` 超出 16 KiB！** |
| `Text` / `Game2D` | — | 无独立 GPU 着色器 | — | — | — | 均经 `Render2D` 提交，同上 |

**整改方案（纳入 `T6-GPU-01` 同批或紧随小 PR）**：
- `src/render2d/render2d_internal.h:49-50` 原本即按 `LNV_R2D_CLIPS_PER_CHUNK` 自动分块提交 `ClipTable`（每条 5 个 `float4` = 80 B，索引 0 保留）；
- 将 `LNV_R2D_CLIPS_PER_CHUNK` 从 `255u` 调整为 **`203u`**（共 204 槽 = `float4 clip_data[1020]` = **`16,320 B ≤ 16,384 B`**，剩余 64 B 余量；或 `191u` → `15,360 B`），同步修改 `render2d.hlsl`、`render2d_yuv.hlsl`、`render2d_custom.hlsli`（`lnv_clip_data_` 为模板内部下划线字段，不改变用户自定义着色器源码契约）并重生成内置着色器头；
- 整改后，**全仓全部内置着色器的单 UBO 大小、每阶段 UBO 数量、每阶段合并采样器数量 100% 落在 GLES 3.0 核心最低保证之内**。

### 2.6 B-06：`base_vertex` 能力位与 `first_instance` 契约

- 在 `LnvGpuCaps::features` 中定义 `LNV_GPU_FEATURE_DRAW_BASE_VERTEX`（D3D11/D3D12/Vulkan/Metal 恒置 1；GLES 3.0 仅在存在 `GL_EXT/OES_draw_elements_base_vertex` 或 GLES 3.2 时置 1）。
- `lnv_gpu_cmd_draw_indexed`：若 `base_vertex != 0` 且设备不含 `LNV_GPU_FEATURE_DRAW_BASE_VERTEX`，公共层在录制期置命令缓冲错误为 `LNV_ERR_UNSUPPORTED`（不送入后端）。
- `first_instance` 在所有后端（含无扩展 GLES 3.0）均受支持，由 GLES 3.0 后端通过 `LNV_GPU_STEP_INSTANCE` 顶点属性指针基址偏移模拟。

### 2.7 B-07（采纳方案 C）：`LnvGpuCaps` 升级为 `RFC-0021` 第 ② 类带 `size` 输出结构体

按架构师定案，采用**方案 C**：将 `LnvGpuCaps` 转为 `RFC-0021` §4.2 第 ② 类输出查询结构体，首字段为 `uint32_t size`，一次补齐 B-04/B-05/B-06/B-09 与 Phase 6 3D/计算所需的全部能力位与设备上限：

```c
typedef uint64_t LnvGpuFeatureFlags;
#define LNV_GPU_FEATURE_INDEPENDENT_BLEND              (1ULL << 0)  /* B-04: per-target blend/write_mask */
#define LNV_GPU_FEATURE_DRAW_BASE_VERTEX               (1ULL << 1)  /* B-06: non-zero base_vertex in draw_indexed */
#define LNV_GPU_FEATURE_ANISOTROPY                     (1ULL << 2)  /* B-09: max_anisotropy > 1 */
#define LNV_GPU_FEATURE_DEPTH_CLIP_ZERO_TO_ONE         (1ULL << 3)  /* NDC z in [0,1] (enables full-precision reverse-Z) */
#define LNV_GPU_FEATURE_COMPUTE                        (1ULL << 4)  /* compute shaders, compute pipelines & dispatch */
#define LNV_GPU_FEATURE_STORAGE_BUFFERS                (1ULL << 5)  /* LNV_GPU_BUFFER_STORAGE */
#define LNV_GPU_FEATURE_STORAGE_TEXTURES               (1ULL << 6)  /* LNV_GPU_TEXTURE_STORAGE */
#define LNV_GPU_FEATURE_INDIRECT_DRAW                  (1ULL << 7)  /* LNV_GPU_BUFFER_INDIRECT & *_indirect commands (Vulkan requires drawIndirectFirstInstance) */
#define LNV_GPU_FEATURE_TEXTURE_CUBE_ARRAY             (1ULL << 8)  /* LNV_GPU_TEXTURE_DIMENSION_CUBE_ARRAY */
#define LNV_GPU_FEATURE_TEXTURE_2D_ARRAY_RENDER_TARGET (1ULL << 9)  /* 2D_ARRAY / CUBE color or depth-stencil attachment */
#define LNV_GPU_FEATURE_MSAA_RESOLVE                   (1ULL << 10) /* LnvGpuColorAttachment::resolve_texture */
#define LNV_GPU_FEATURE_VERTEX_STORAGE_BUFFERS         (1ULL << 11) /* STORAGE_BUFFER_RO bound in vertex stage */
#define LNV_GPU_FEATURE_DEPTH_BIAS_CLAMP               (1ULL << 12) /* non-zero LnvGpuDepthStencilState::depth_bias_clamp (Vulkan depthBiasClamp; 0 on GLES 3.0 core) */

typedef struct LnvGpuCaps {
    uint32_t size;                      /* = sizeof(LnvGpuCaps); caller MUST set before calling lnv_gpu_device_caps */
    LnvGpuBackend backend;
    uint32_t vendor_id;
    uint32_t device_id;
    char device_name[128];
    char driver_version[64];
    LnvGpuShaderFormat shader_format;   /* bytecode format shaders must use on this device */
    uint32_t max_texture_2d;            /* already clamped to LNV_GPU_TEXTURE_SIZE_LIMIT */
    uint32_t max_texture_array_layers;
    uint32_t max_msaa_samples;          /* 1, 2, 4, or 8 */
    uint32_t uniform_offset_alignment;  /* power of two, <= 256 */
    uint32_t present_modes;             /* bit (1u << LnvGpuPresentMode); FIFO always set */
    bool software;                      /* software rasterizer */
    bool timestamp_queries;
    bool bc_compression;
    bool astc_compression;
    bool hdr_output;
    bool external_texture_nv12;
    bool tearing_supported;
    bool present_wait;
    uint64_t dedicated_video_memory;
    uint64_t shared_system_memory;
    /* RFC-0022 (B-07 Option C + Phase 6 3D/compute limits; compute/storage_textures unified into `features`): */
    LnvGpuFeatureFlags features;
    uint32_t max_uniform_block_size;          /* <= LNV_GPU_MAX_UNIFORM_SIZE; GLES 3.0 >= 16384 */
    uint32_t max_uniform_blocks_per_stage;    /* <= LNV_GPU_MAX_UNIFORM_SLOTS; GLES 3.0 >= 12 */
    uint32_t max_sampled_textures_per_stage;  /* <= LNV_GPU_MAX_TEXTURE_SLOTS; GLES 3.0 >= 16 */
    uint32_t max_samplers_per_stage;          /* <= LNV_GPU_MAX_SAMPLER_SLOTS; <= 16 */
    uint32_t max_anisotropy;                  /* 1 when ANISOTROPY unsupported; else 1..16 */
    uint32_t storage_offset_alignment;        /* power of two <= 256; 0 when STORAGE_BUFFERS unsupported */
    uint32_t max_storage_buffers_per_stage;   /* <= LNV_GPU_MAX_STORAGE_SLOTS; 0 when unsupported */
    uint32_t max_storage_textures_per_stage;  /* <= LNV_GPU_MAX_STORAGE_SLOTS; 0 when unsupported */
    uint32_t max_compute_workgroup_size[3];   /* {0,0,0} when COMPUTE unsupported */
    uint32_t max_compute_workgroup_invocations;/* 0 when COMPUTE unsupported */
    uint32_t max_compute_workgroups[3];       /* max dispatch groups per dimension; {0,0,0} when unsupported */
} LnvGpuCaps;

/**
 * Query device capabilities and runtime limits (RFC-0022 B-07 Option C, OQ-1).
 * Caller MUST initialize `out_caps` via lnv_gpu_caps_init() (or zero it and set `out_caps->size = sizeof(LnvGpuCaps)`).
 * Writes at most min(out_caps->size, sizeof(LnvGpuCaps)) bytes, never touches memory past that range,
 * and writes back the actual byte count to `out_caps->size`.
 * @return LNV_OK, or LNV_ERR_INVALID_ARGUMENT (writes 0 bytes if `device` or `out_caps` is NULL, or
 *         `out_caps->size < LNV_GPU_CAPS_SIZE_1_0`).
 * @ownership Borrows `device` and `out_caps`.
 * @thread any-thread (caps are immutable for the lifetime of a device generation)
 * @stability stable
 */
LNV_API LnvResult lnv_gpu_device_caps(const LnvGpuDevice *device, LnvGpuCaps *out_caps);

LNV_INLINE LnvGpuCaps lnv_gpu_caps_init(void)
{
    LnvGpuCaps c = {0};
    c.size = (uint32_t)sizeof(LnvGpuCaps);
    return c;
}
```

冻结常量与填充规则（OQ-1 已定案，采用方案 B + 返回 `LnvResult`）：
1. 定义冻结的 1.0 基线尺寸常量 `#define LNV_GPU_CAPS_SIZE_1_0 ((uint32_t)LNV_SIZE_THROUGH(LnvGpuCaps, max_compute_workgroups))`（遵守 `RFC-0021` §3.3 规则：1.1+ 仅在末尾追加字段且永不修改 `LNV_GPU_CAPS_SIZE_1_0`）；顺带删除原 `LnvGpuCaps` 中的冗余布尔字段 `bool compute` 与 `bool storage_textures`，统一以 `features` 中的 `LNV_GPU_FEATURE_COMPUTE` 与 `LNV_GPU_FEATURE_STORAGE_TEXTURES` 为唯一事实来源。
2. **`lnv_gpu_device_caps` 签名改为返回 `LnvResult`**（符合 `AGENTS.md` §4，与 `lnv_platform_raw_input_caps` 一致；1.0 发布前改签名走 `DECISIONS.md` 2026-12-14 第（5）条）：
   - 当 `device == NULL || out_caps == NULL || out_caps->size < LNV_GPU_CAPS_SIZE_1_0` 时，直接返回 `LNV_ERR_INVALID_ARGUMENT`，**不写入任何字节**（1.0 是第一个稳定版本，小于 `LNV_GPU_CAPS_SIZE_1_0` 的 `size` 只可能是调用方漏填或传错）；
   - 正常调用：库在内部填充完整 `LnvGpuCaps full`（`full.size = (uint32_t)sizeof(full)`），计算 `uint32_t n = out_caps->size < (uint32_t)sizeof(full) ? out_caps->size : (uint32_t)sizeof(full);`，仅拷贝前 `n` 字节入 `out_caps`，**绝不触碰 `n` 之后的任何字节**（即使调用方忘记初始化 `size` 导致栈上垃圾值很大，最多也只写 `sizeof(LnvGpuCaps)` 字节，不会按垃圾值越界写），最后写回 `out_caps->size = n`；
   - 调用方使用 `lnv_gpu_caps_init()`（已清零）初始化，未来新调用方在旧库上运行读取未知尾部字段时将读到安全的 `0`；未来新库在旧 1.0 二进制上运行（传入 `LNV_GPU_CAPS_SIZE_1_0`）时只写入前 `LNV_GPU_CAPS_SIZE_1_0` 字节，绝不越界。
3. 同步修订 `docs/rfc/0021-host-interface-evolution-and-abi.md` §4.2/§5，将 `LnvGpuCaps` 从第 ③ 类迁至第 ② 类（依据 `DECISIONS.md` 2026-12-14 第（5）条）；同时登记并跟进 `KI-073`（`src/platform/raw_input.c:113` 当前用 `sizeof(LnvPlatformRawInputCaps)` 校验 `size`，需改为与 `LNV_PLATFORM_RAW_INPUT_CAPS_SIZE_1_0` 比较并按同规则前缀写入）。

### 2.8 B-08 与 B-09：文档契约澄清

- **B-08（`LnvGpuBufferDesc::usage` 注释）**：补充说明 WebGL 2.0 后端下将 `LNV_GPU_BUFFER_VERTEX | LNV_GPU_BUFFER_INDEX` 组合在同一缓冲上可能产生额外拷贝开销或返回 `LNV_ERR_UNSUPPORTED`（`LnvGpuTransient` 的多用途语义仍由后端内部保证）；WebGL 2.0 不在 1.0 范围。
- **B-09（采样器各向异性与设备异步恢复注释）**：
  - `LnvGpuSamplerDesc::max_anisotropy` 注释明确：设备不支持各向异性过滤（`LNV_GPU_FEATURE_ANISOTROPY` 为 0）或超过 `LnvGpuCaps::max_anisotropy` 时，后端静默钳位至 `LnvGpuCaps::max_anisotropy`（最低 `1`），不返回错误；
  - `lnv_gpu_device_recover` 注释明确：除 `LNV_ERR_DEVICE_LOST` 外，当底层平台采用异步恢复或驱动尚未重置完成时，允许返回既有错误码 `LNV_ERR_BUSY`，调用方可稍后重试（无需新增错误码）。

### 2.9 B-10：`SV_VertexID` / `SV_InstanceID` 跨后端语义实测与对齐

#### 锁定工具链实测结果（2026-12-14，实跑验证，非凭记忆）

已在仓库锁定的 `tools/shaderc/toolchain.json` 工具链二进制（**DXC `1.9.2609.5`** 与 **SPIRV-Cross `vulkan-sdk-1.4.363.0`**）上实际编译含 `SV_VertexID` 与 `SV_InstanceID` 的 HLSL 顶点着色器，观测结果如下：

1. **DXC `1.9.2609.5`**：
   - 原生支持 **`-fvk-support-nonzero-base-instance`**（生成 `SV_InstanceID = gl_InstanceIndex - gl_BaseInstance`）与 **`-fvk-support-nonzero-base-vertex`**（生成 `SV_VertexID = gl_VertexIndex - gl_BaseVertex`），两者均输出 SPIR-V 1.3 `OpCapability DrawParameters`（能力编码 `4427`）；
   - 实跑同时证实：**只有着色器源码真正读取了 `SV_VertexID` 或 `SV_InstanceID` 时，DXC 才会发射 `OpCapability DrawParameters (4427)`**；不读取这两个系统值的着色器仅发射 `OpCapability Shader (1)`；
   - 当前 `tools/shaderc/shaderc.py:87` 的 `DXC_ARGS` **未传**这两个参数，导致 SPIR-V 直接使用含偏移的 `VertexIndex` / `InstanceIndex`。
2. **SPIRV-Cross `vulkan-sdk-1.4.363.0`（MSL 2.1）**：
   - 当输入 SPIR-V 由 DXC 带上述两参数生成时，SPIRV-Cross 转为 `--msl --msl-version 20100` **自动**生成：
     - `uint gl_VertexIndex [[vertex_id]], uint gl_BaseVertex [[base_vertex]]` → `gl_VertexIndex - gl_BaseVertex`；
     - `uint gl_InstanceIndex [[instance_id]], uint gl_BaseInstance [[base_instance]]` → `gl_InstanceIndex - gl_BaseInstance`；
   - 无需额外的 SPIRV-Cross MSL 标志；MSL 2.1 原生支持 `[[base_vertex]]` 与 `[[base_instance]]`。
3. **Vulkan `shaderDrawParameters` 可选特性与 Android 支持调研（2026-12-14 核对）**：
   - 经查 Vulkan 1.1 规范，`VkPhysicalDeviceShaderDrawParametersFeatures::shaderDrawParameters` 是核心结构体中的**可选**特性；当前 `src/gpu/vulkan/vulkan.c:2859-2925` 尚未查询并启用它；
   - **Android 生态覆盖实查（2026-12-14 核对）**：
     - Khronos Vulkan Hardware Database（`vulkan.gpuinfo.org` Android Vulkan 1.1+）：`shaderDrawParameters` 支持率为 **99.89%**（仅 **0.11%** 不支持；出处：<https://vulkan.gpuinfo.org/listfeaturescore11.php?platform=android>）；
     - Khronos Android Baseline Profile **`VP_ANDROID_baseline_2022`** 明确要求 `"VkPhysicalDeviceShaderDrawParametersFeatures": { "shaderDrawParameters": true }`（出处：<https://raw.githubusercontent.com/KhronosGroup/Vulkan-Profiles/main/profiles/VP_ANDROID_baseline_2022.json>）；更早的 **`VP_ANDROID_baseline_2021`** 未将其列为必需（出处：<https://raw.githubusercontent.com/KhronosGroup/Vulkan-Profiles/main/profiles/VP_ANDROID_baseline_2021.json>）；
   - **不支持 `shaderDrawParameters` 的 Vulkan 设备处置规则（0.11% 老设备及桌面老驱动）**：
     - `src/gpu/vulkan/vulkan.c` 在设备创建时查询 `VkPhysicalDeviceShaderDrawParametersFeatures::shaderDrawParameters`，若支持则启用（`d->shader_draw_parameters = true`），**不强制拒绝设备创建**；
     - 当 `d->shader_draw_parameters == false` 时，在 `vulkan.c` 的 `shader_create` 中扫描传入 SPIR-V 指令头的 `OpCapability`：若模块声明了 `DrawParameters (4427)`（即开启了 `-fvk-support-nonzero-base-*` 且使用了 `SV_VertexID`/`SV_InstanceID` 的着色器），**在加载着色器时直接返回 `LNV_ERR_UNSUPPORTED` 并记录清晰诊断**（绝不送入 `vkCreateShaderModule` 引发未定义行为或验证层错误）；不含能力 `4427` 的着色器（包括全部内置 Render2D/YUV/Custom 着色器）仍可正常加载；
     - **与 UI/Render2D 解耦**：因下述按着色器开关规则保证全部内置着色器不带 `DrawParameters` 能力，UI 渲染不依赖 `shaderDrawParameters`（桌面老驱动与老 Android 设备的 Vulkan 路径均可正常绘制 UI）；回退仅对读取了 `SV_VertexID`/`SV_InstanceID` 的用户着色器有意义，Android 上缺少 `shaderDrawParameters` 时 `AUTO` 是否回退至 GLES 3.0 交由 `ADR-0020` 决定。
4. **GLES 300 实测关键发现（留供 `ADR-0020`）**：
   - 将含 `BaseInstance`/`BaseVertex` 的 SPIR-V 传给 `spirv-cross --es --version 300` 会直接报错：`BaseInstance/BaseVertex not supported in ES profile`；
   - 而当输入 SPIR-V 不带这两个参数时，`spirv-cross --es --version 300 --no-support-nonzero-baseinstance` 可正常生成 ESSL 300，且 GLES 3.0 核心的 `gl_InstanceID` 本身即从 `0` 开始（与 D3D 语义天然一致）。因此 `ADR-0020` 在 Phase 7 接入 GLSL ES 300 输出时，将为 GLES 单独保留一份不带 `-fvk-support-nonzero-base-*` 的中间 SPIR-V。

#### 按着色器开关规则与落地步骤（严格“先实测，再改参”）

1. **第 1 步（实测基线）**：在 `T6-GPU-01` 中先新增跨后端测试 `gpu.<backend>.draw_system_ids`，在 D3D11（WARP）、Vulkan（lavapipe）、Metal（Paravirtual）上分别读回 `SV_VertexID` 与 `SV_InstanceID`，覆盖三组非零偏移：`first_vertex = 3`、`base_vertex = 4`、`first_instance = 5`，记录改动前的三后端实际输出；
2. **第 2 步（工具链按着色器开关与后端对齐）**：以实测确认为准，统一对齐 **D3D 语义**（`SV_VertexID` 在非索引绘制中从 `0` 开始不含 `first_vertex`，在索引绘制中等于原始索引值不含 `base_vertex`；`SV_InstanceID` 从 `0` 开始不含 `first_instance`）：
   - 在 `src/gpu/vulkan/vulkan.c` 查询并启用 `shaderDrawParameters`（支持时开启，不支持时按上述规则在 `shader_create` 拒绝含 `DrawParameters (4427)` 能力的 SPIR-V）；
   - **`tools/shaderc/shaderc.py` 将 `-fvk-support-nonzero-base-instance` 与 `-fvk-support-nonzero-base-vertex` 改为按着色器可配置开关**（`.shader.json` 字段如 `"nonzero_base_ids": true/false` 及命令行开关 `--no-nonzero-base-ids`）：
     - **内置着色器（Render2D `render2d.hlsl`、YUV `render2d_yuv.hlsl`、自定义着色器模板 `render2d_custom.hlsli`）一律关闭（不传这两个参数）**，确保生成的内置 SPIR-V **不带 `OpCapability DrawParameters (4427)`**（Render2D 只传非零 `first_instance` 且从不读 `SV_InstanceID`，`first_vertex` 与 `base_vertex` 恒为 0，偏移为 0 时 `SV_VertexID` 行为完全一致），从而保证全部 UI 在无 `shaderDrawParameters` 的 Vulkan 设备上正常渲染；
     - **用户通过 `shaderc` 编译的自定义着色器默认开启**（获得跨 D3D11/D3D12/Vulkan/Metal 一致的 D3D 语义），同时提供显式关闭开关供不依赖非零起始偏移且希望兼容无 `shaderDrawParameters` 设备的场景选用；
   - **Render2D 防回归断言**：在 `src/render2d/render2d.c` 所有提交绘制处添加 Debug 断言，确保 `first_vertex == 0u` 且 `base_vertex == 0`，防止后续改动悄悄引入非零顶点偏移破坏内置着色器的假设；
   - 重跑三后端 `gpu.<backend>.draw_system_ids` 确认全部逐像素一致，并校验全部内置着色器 SPIR-V 不含 `OpCapability DrawParameters (4427)`；
3. **第 3 步（固定契约）**：将确认后的 `SV_VertexID` / `SV_InstanceID` 语义（含 `shaderc` 开关说明）写入 `include/lunivect/gpu.h` 中 `lnv_gpu_cmd_draw` 与 `lnv_gpu_cmd_draw_indexed` 的公共注释。

---

## 3. 第二部分：Phase 6 3D 与计算 RHI 扩展设计

### 3.1 深度/模板格式、管线状态、附件、比较采样器与反向 Z

#### 新增深度/模板格式（纯增量追加至 `LnvGpuFormat`）

```c
#define LNV_GPU_FORMAT_D16_UNORM          16u /* 2 BPP depth-only; query lnv_gpu_device_format_features */
#define LNV_GPU_FORMAT_D24_UNORM_S8_UINT  17u /* 4 BPP depth+stencil; query lnv_gpu_device_format_features */
#define LNV_GPU_FORMAT_D32_FLOAT          18u /* 4 BPP float depth (preferred for reverse-Z); query lnv_gpu_device_format_features */
#define LNV_GPU_FORMAT_D32_FLOAT_S8_UINT  19u /* 8 BPP logical float depth+stencil; query lnv_gpu_device_format_features */
```

要点与运行时选型规则：
- **各平台必需格式差异（2026-12-14 对照官方规范核验）**：
  - **Vulkan**（[Vulkan Specification — Required Format Support](https://docs.vulkan.org/spec/latest/chapters/formats.html#features-required-format-support)）：仅 `VK_FORMAT_D16_UNORM` 无条件强制支持；纯深度至少须支持 `VK_FORMAT_X8_D24_UNORM_PACK32` 与 `VK_FORMAT_D32_SFLOAT` 之一；深度+模板至少须支持 `VK_FORMAT_D24_UNORM_S8_UINT` 与 `VK_FORMAT_D32_SFLOAT_S8_UINT` 之一。因此 **Vulkan 上没有任何单一“深度+模板”格式在所有设备上都保证存在**；
  - **Metal（macOS / iOS）**：Apple Silicon 与 iOS 无 `D24_UNORM_S8_UINT`（仅提供 `Depth16Unorm`、`Depth32Float`、`Depth32Float_Stencil8`），Intel Mac（x86_64 macOS）通过运行时 `MTLDevice::isDepth24Stencil8PixelFormatSupported` 查询决定；
  - **结论**：所有深度/模板格式的可用性**一律以 `lnv_gpu_device_format_features(device, format)` 实时查询为准**，严禁假定某一种格式在全部设备上必然存在。
- **Render3D 运行时格式选择策略（强制写入 `Render3D` 实现约束）**：
  - **纯深度（含反向 Z 主深度与 CSM 阴影贴图）**：优先查 `LNV_GPU_FORMAT_D32_FLOAT`（需具备 `DEPTH_STENCIL`，阴影贴图另需 `SAMPLED`），不支持时回退至 `LNV_GPU_FORMAT_D16_UNORM`；
  - **深度 + 模板**：优先查 `LNV_GPU_FORMAT_D32_FLOAT_S8_UINT`（需具备 `DEPTH_STENCIL`），不支持时回退至 `LNV_GPU_FORMAT_D24_UNORM_S8_UINT`。
- 激活 `LNV_GPU_TEXTURE_DEPTH_STENCIL`（`0x20u`）：允许与 `LNV_GPU_TEXTURE_SAMPLED` 组合（供阴影贴图采样；D3D11/D3D12 后端自动以对应 `*_TYPELESS` 格式建资源并分别建深度 DSV 与单通道深度 SRV；Vulkan/Metal 绑定 `VK_IMAGE_ASPECT_DEPTH_BIT` 视图）。不允许与 `RENDER_TARGET` 或 `STORAGE` 组合；深度纹理不支持 CPU `lnv_gpu_texture_update` 与 `lnv_gpu_cmd_copy_texture_to_buffer`（返回 `LNV_ERR_UNSUPPORTED` / `LNV_ERR_INVALID_ARGUMENT`）。

#### 新增比较运算、模板状态与深度模板状态

```c
typedef uint32_t LnvGpuCompareOp;
#define LNV_GPU_COMPARE_NONE          0u /* sampler: comparison disabled; depth_test: defaults to LESS */
#define LNV_GPU_COMPARE_NEVER         1u
#define LNV_GPU_COMPARE_LESS          2u
#define LNV_GPU_COMPARE_EQUAL         3u
#define LNV_GPU_COMPARE_LESS_EQUAL    4u
#define LNV_GPU_COMPARE_GREATER       5u
#define LNV_GPU_COMPARE_NOT_EQUAL     6u
#define LNV_GPU_COMPARE_GREATER_EQUAL 7u
#define LNV_GPU_COMPARE_ALWAYS        8u

typedef uint32_t LnvGpuStencilOp;
#define LNV_GPU_STENCIL_KEEP       0u
#define LNV_GPU_STENCIL_ZERO       1u
#define LNV_GPU_STENCIL_REPLACE    2u
#define LNV_GPU_STENCIL_INCR_CLAMP 3u
#define LNV_GPU_STENCIL_DECR_CLAMP 4u
#define LNV_GPU_STENCIL_INVERT     5u
#define LNV_GPU_STENCIL_INCR_WRAP  6u
#define LNV_GPU_STENCIL_DECR_WRAP  7u

typedef struct LnvGpuStencilFaceState {
    LnvGpuCompareOp compare;      /* 0 = ALWAYS */
    LnvGpuStencilOp fail_op;
    LnvGpuStencilOp depth_fail_op;
    LnvGpuStencilOp pass_op;
} LnvGpuStencilFaceState;

typedef struct LnvGpuDepthStencilState {
    LnvGpuFormat format;          /* UNDEFINED = no depth/stencil attachment */
    bool depth_test;
    bool depth_write;
    LnvGpuCompareOp depth_compare;/* 0 = LNV_GPU_COMPARE_LESS (for reverse-Z set GREATER or GREATER_EQUAL) */
    bool stencil_test;
    uint8_t stencil_read_mask;    /* 0xFF recommended when stencil_test is true */
    uint8_t stencil_write_mask;
    LnvGpuStencilFaceState stencil_front;
    LnvGpuStencilFaceState stencil_back;
    int32_t depth_bias;           /* constant depth bias units (matches D3D11/D3D12 INT; cast to float on Vulkan/Metal/GLES) */
    float depth_bias_slope_scale; /* slope-scaled depth bias (shadow mapping) */
    float depth_bias_clamp;       /* 0 = unclamped; when LNV_GPU_FEATURE_DEPTH_BIAS_CLAMP is 0 (Vulkan without depthBiasClamp or GLES 3.0 core), backend silently treats as 0.0f */
} LnvGpuDepthStencilState;

typedef struct LnvGpuDepthStencilAttachment {
    LnvGpuTexture texture;        /* DEPTH_STENCIL usage */
    uint32_t mip_level;           /* 0 = mip 0 */
    uint32_t array_layer;         /* 0 = layer 0 (CSM cascade / cubemap face) */
    LnvGpuLoadOp depth_load;
    LnvGpuStoreOp depth_store;
    float clear_depth;            /* [0.0, 1.0]; 0.0 for reverse-Z, 1.0 for standard-Z */
    LnvGpuLoadOp stencil_load;    /* ignored on depth-only formats */
    LnvGpuStoreOp stencil_store;
    uint32_t clear_stencil;       /* low 8 bits used */
    bool depth_read_only;         /* read-only depth attachment (forbids depth_write == true and depth_load == LNV_GPU_LOAD_CLEAR) */
} LnvGpuDepthStencilAttachment;
```

管线、采样器与命令增补：
1. **`LnvGpuPipelineDesc`（已有 `uint32_t size`，尾部追加）**：追加 `const LnvGpuDepthStencilState *depth_stencil;`（`NULL` 或 `format == UNDEFINED` 表示无深度/模板；`LNV_DESC_HAS` 守卫）。
   - **纯深度格式与模板状态校验**：当 `depth_stencil->format` 为纯深度格式（`LNV_GPU_FORMAT_D16_UNORM` 或 `LNV_GPU_FORMAT_D32_FLOAT`）且 `depth_stencil->stencil_test == true` 时，`lnv_gpu_pipeline_create` 返回 `LNV_ERR_INVALID_ARGUMENT`。
   - **只读深度附件校验**：当 `LnvGpuDepthStencilAttachment::depth_read_only == true` 时，若 `depth_load == LNV_GPU_LOAD_CLEAR`（清除本身为写操作，在 Vulkan 只读深度布局与 D3D11/D3D12 `D3D11_DSV_READ_ONLY_DEPTH` 下均不合法），`lnv_gpu_cmd_begin_render_pass` 置命令缓冲错误为 `LNV_ERR_INVALID_ARGUMENT`；若通道内绑定的管线设 `depth_write == true`，同样置 `LNV_ERR_INVALID_ARGUMENT`。
   - **Vulkan `depthBiasClamp` 可选特性**：`src/gpu/vulkan/vulkan.c` 在设备创建时查询并按支持情况启用 `VkPhysicalDeviceFeatures::depthBiasClamp`，并据实填充 `LNV_GPU_FEATURE_DEPTH_BIAS_CLAMP`；当该特性未启用（无该特性的 Vulkan 设备或 GLES 3.0 核心）时，后端将 `depth_bias_clamp` 静默视为 `0.0f`（不送入非零值触发 Vulkan 验证错误；§8 Rev-OQ-2 已定案）。
2. **仅深度通道（Shadow Pass）**：当 `depth_stencil != NULL`（管线与渲染通道均含深度附件）时，**允许 `color_target_count == 0` 且 `color_count == 0`**，此时 `LnvGpuPipelineDesc::fragment_shader` 可为 `{0}`（仅光栅化深度，如 CSM 阴影通道；带 alpha-test 的阴影通道仍可绑定片元着色器）。无深度附件时仍要求 `color_target_count >= 1`。
3. **模板参考值命令**：
   `LNV_API void lnv_gpu_cmd_set_stencil_reference(LnvGpuCommandBuffer *cmd, uint32_t reference);`（在渲染通道内调用，仅取低 8 位；每个渲染通道开始默认复位为 `0u`；通道外调用为录制错误 `LNV_ERR_PRECONDITION`）。
4. **比较采样器（PCF 阴影）**：在 `LnvGpuSamplerDesc` 末尾（已有 `uint32_t size`，`LNV_DESC_HAS` 守卫）追加 `LnvGpuCompareOp compare;`（`0 = LNV_GPU_COMPARE_NONE` 为普通采样器；非 0 启用硬件比较采样，可与 `LINEAR` 配合实现 2×2 硬件 PCF，绑定槽位沿用 `LNV_GPU_BINDING_SAMPLER`）。
5. **反向 Z 语义**：
   - 当 `LNV_GPU_FEATURE_DEPTH_CLIP_ZERO_TO_ONE` 为 1（D3D11/D3D12/Vulkan/Metal 恒为 1）时，NDC Z 固定 `[0, 1]`，Render3D 反向 Z 使用 `clear_depth = 0.0f`、`depth_compare = LNV_GPU_COMPARE_GREATER_EQUAL`（近平面 `z = 1`、远平面 `z = 0`）；
   - 当该位为 0（无 `GL_EXT_clip_control` 的纯 GLES 3.0）时，Render3D 按能力位退回常规 Z（`clear_depth = 1.0f`、`LESS_EQUAL`），由 SPIRV-Cross `--fixup-clipspace` 映射 `[0, w]` → `[-w, w]`。

### 3.2 MSAA 与渲染通道 Resolve

1. **纹理创建规则（`LnvGpuTextureDesc::sample_count`）**：
   - `0` 或 `1` 表示非多重采样；`> 1` 必须为 2 的幂（2、4、8）、`<= LnvGpuCaps::max_msaa_samples` 且 `device_format_features` 含 `LNV_GPU_FORMAT_FEATURE_MSAA`；
   - MSAA 纹理限制：`dimension == LNV_GPU_TEXTURE_DIMENSION_2D`、`mip_levels <= 1`、`initial == NULL`、`usage` 仅允许 `RENDER_TARGET` 或 `DEPTH_STENCIL`（不可含 `STORAGE`、`COPY_SRC`、`COPY_DST`；不允许 CPU `texture_update` 与 `copy_texture_to_buffer`）。
2. **管线匹配规则**：`LnvGpuPipelineDesc::sample_count`（`0` 视同 `1`）必须与渲染通道所有颜色与深度附件的 `sample_count` 完全一致。
3. **颜色附件扩展（1.0 前扩充 `LnvGpuColorAttachment`，零初始化保持 2D 行为不变）**：

```c
typedef struct LnvGpuColorAttachment {
    LnvGpuTexture texture;         /* RENDER_TARGET usage */
    LnvGpuLoadOp load;
    LnvGpuStoreOp store;
    float clear[4];
    /* RFC-0022 (zero-initialized defaults match Phase 1-4 behavior): */
    uint32_t mip_level;            /* 0 = mip 0 */
    uint32_t array_layer;          /* 0 = layer 0 (2D_ARRAY layer / CUBE face 0..5) */
    LnvGpuTexture resolve_texture; /* {0} = no MSAA resolve */
    uint32_t resolve_mip;          /* 0 = mip 0 */
    uint32_t resolve_layer;        /* 0 = layer 0 */
} LnvGpuColorAttachment;
```

- Resolve 校验：当 `resolve_texture.id != 0` 时，需要 `LNV_GPU_FEATURE_MSAA_RESOLVE`、`lnv_gpu_device_format_features(device, format)` 含 **`LNV_GPU_FORMAT_FEATURE_MSAA_RESOLVE`**（显式拒绝整数颜色格式如 `LNV_GPU_FORMAT_R32_UINT`，返回 `LNV_ERR_UNSUPPORTED`）、`texture` 的 `sample_count > 1`、`resolve_texture` 的 `sample_count == 1`、两者目标 mip 尺寸与格式完全一致、且 `resolve_texture` 具 `RENDER_TARGET` 用途（或交换链后备缓冲）。
- 后端映射：Vulkan 用 `VkRenderingAttachmentInfo::resolveImageView`（`VK_RESOLVE_MODE_AVERAGE_BIT`）；Metal 用 `MTLStoreActionMultisampleResolve` / `StoreAndMultisampleResolve`；D3D11 / D3D12 在 `END_PASS` 执行 `ResolveSubresource`；GLES 3.0 在 `END_PASS` 用 `glBlitFramebuffer`。

### 3.3 立方体贴图（`CUBE` / `CUBE_ARRAY`）与 `2D_ARRAY` 渲染目标

```c
/* LnvGpuTextureDimension additions: */
#define LNV_GPU_TEXTURE_DIMENSION_CUBE       2u /* width == height; array_layers == 0 or 6 (+X,-X,+Y,-Y,+Z,-Z) */
#define LNV_GPU_TEXTURE_DIMENSION_CUBE_ARRAY 3u /* width == height; array_layers = 6*N; requires TEXTURE_CUBE_ARRAY */

/* LnvGpuBindingKind additions (share LNV_GPU_MAX_TEXTURE_SLOTS / D3D t#): */
#define LNV_GPU_BINDING_TEXTURE_CUBE         5u /* HLSL TextureCube */
#define LNV_GPU_BINDING_TEXTURE_CUBE_ARRAY   6u /* HLSL TextureCubeArray */
```

语义与规则：
1. **面序约定**：`0=+X, 1=-X, 2=+Y, 3=-Y, 4=+Z, 5=-Z`（D3D11/D3D12/Vulkan/Metal/GLES 3.0 五后端完全一致）；`CUBE_ARRAY` 中第 `c` 个立方体的第 `f` 个面位于 `layer = c * 6 + f`。
2. **初始数据与上传**：`initial` 非 NULL 时，`CUBE` 指向 6 个 `LnvGpuTextureData`，`CUBE_ARRAY` 指向 `array_layers` 个；`texture_update` / `copy_texture_to_buffer` 使用 `region.mip` 与 `region.layer`。
3. **解除 `2D_ARRAY` / `CUBE` 渲染目标限制**：允许 `2D_ARRAY`、`CUBE`、`CUBE_ARRAY` 带 `RENDER_TARGET` 或 `DEPTH_STENCIL` 用途创建（受 `LNV_GPU_FEATURE_TEXTURE_2D_ARRAY_RENDER_TARGET` 守卫），在渲染通道中通过 `LnvGpuColorAttachment::{mip_level, array_layer}` 与 `LnvGpuDepthStencilAttachment::{mip_level, array_layer}` 逐层/逐面/逐 mip 渲染（支撑 CSM 级联阴影与 IBL 环境图预过滤）。
4. **渲染通道内尺寸对齐**：同一渲染通道内所有颜色与深度附件在该附件所选 `mip_level` 下的尺寸 `max(1, width >> mip)` × `max(1, height >> mip)` 必须完全一致。

### 3.4 `LnvGpuRenderPassDesc` 扩展（OQ-2 已定案：采用方案 A）

```c
typedef struct LnvGpuRenderPassDesc {
    uint32_t size;                                    /* = sizeof(LnvGpuRenderPassDesc) */
    const LnvGpuColorAttachment *color;               /* may be NULL iff color_count == 0 && depth_stencil != NULL */
    uint32_t color_count;                             /* 0..LNV_GPU_MAX_COLOR_TARGETS */
    const LnvGpuDepthStencilAttachment *depth_stencil;/* NULL = no depth/stencil attachment */
} LnvGpuRenderPassDesc;

#define LNV_GPU_RENDER_PASS_DESC_SIZE_1_0 ((uint32_t)LNV_SIZE_THROUGH(LnvGpuRenderPassDesc, depth_stencil))

LNV_INLINE LnvGpuRenderPassDesc lnv_gpu_render_pass_desc_default(void)
{
    LnvGpuRenderPassDesc d = {0};
    d.size = (uint32_t)sizeof(LnvGpuRenderPassDesc);
    return d;
}
```

按 OQ-2 定案，`LnvGpuRenderPassDesc` 升级为 `RFC-0021` 第 ① 类输入结构体（首字段 `uint32_t size` + 冻结常量 `LNV_GPU_RENDER_PASS_DESC_SIZE_1_0`），便于 1.x 按需追加遮挡查询或调试标记等可安全忽略字段；公共层校验 `desc->size >= LNV_GPU_RENDER_PASS_DESC_SIZE_1_0`，同步更新全仓既有调用点与 `RFC-0021` §4.2。

### 3.5 计算着色器、计算管线、`STORAGE` 资源与 `dispatch`

#### 句柄、阶段、绑定种类与上限

```c
typedef struct LnvGpuComputePipeline { uint64_t id; } LnvGpuComputePipeline;
#define LNV_HANDLE_TAG_GPU_COMPUTE_PIPELINE 0x26u /* GPU owns 0x20..0x2F (07-memory §1) */

#define LNV_GPU_STAGE_COMPUTE 0x4u

#define LNV_GPU_MAX_STORAGE_SLOTS 8u /* D3D11 FL 11_0 CS UAV registers u0..u7 */

/* LnvGpuBindingKind additions: */
#define LNV_GPU_BINDING_STORAGE_BUFFER_RO     7u  /* read-only SRV (t#, shares MAX_TEXTURE_SLOTS); valid in VS/FS/CS */
#define LNV_GPU_BINDING_STORAGE_BUFFER_RW     8u  /* read-write UAV (u#, < MAX_STORAGE_SLOTS); valid in CS */
#define LNV_GPU_BINDING_STORAGE_TEXTURE       9u  /* RWTexture2D UAV (u#, < MAX_STORAGE_SLOTS); 2D texture only; valid in CS */
#define LNV_GPU_BINDING_STORAGE_TEXTURE_ARRAY 10u /* RWTexture2DArray UAV (u#, < MAX_STORAGE_SLOTS); 2D_ARRAY texture only; valid in CS */
```

设计要点（跨 5 后端关键考量）：
1. **区分 `STORAGE_BUFFER_RO` 与 `STORAGE_BUFFER_RW`**：
   - D3D11 FL 11_0 **不允许**在顶点着色器中绑定 UAV，但允许绑定只读 `t#` SRV；而 3D 渲染（GPU 骨骼蒙皮、批量实例矩阵、Forward+ 光源表）高频需要在顶点/片元阶段只读存储缓冲。拆分 `RO`（`t#`）与 `RW`（`u#`）可令 D3D11、D3D12、Vulkan、Metal 四后端 100% 原生支持；
   - `LNV_GPU_BINDING_STORAGE_BUFFER_RO` 在顶点阶段使用需设备具备 `LNV_GPU_FEATURE_VERTEX_STORAGE_BUFFERS`（D3D11/D3D12/Vulkan/Metal 恒为 1）。
2. **`LNV_GPU_BUFFER_STORAGE` 原始字节寻址与 1.x 结构化缓冲扩展规则（OQ-3 已定案：采用方案 A）**：
   - 激活已有标志 `LNV_GPU_BUFFER_STORAGE = 0x20u`（需 `LNV_GPU_FEATURE_STORAGE_BUFFERS`），要求 `byte_size` 为 4 的倍数，禁止与 `UNIFORM` 组合，**允许**与 `VERTEX | INDEX | INDIRECT | COPY_SRC | COPY_DST` 组合；
   - 1.0 统一采用 **原始字节寻址缓冲**（HLSL `ByteAddressBuffer` / `RWByteAddressBuffer`，D3D11 对应 `D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS`），因为 D3D11 禁止 `RESOURCE_MISC_BUFFER_STRUCTURED` 与 `BIND_VERTEX_BUFFER`/`BIND_INDEX_BUFFER` 同用，而 `ALLOW_RAW_VIEWS` 可与顶点/索引/间接绘制缓冲自由组合且无需在创建缓冲时硬编码元素步长；
   - **1.x 扩展硬性约束（遵守 `RFC-0021` §4.2 “可安全忽略”规则）**：若 1.x 未来需要新增结构化缓冲支持，**禁止**仅在 `LnvGpuBufferDesc` 末尾追加 `structure_stride` 字段（旧库会忽略尾部未知字段并静默建成原始缓冲，造成静默行为错误）；必须同时新增一个 `LnvGpuBufferUsage` 标志位（如 `LNV_GPU_BUFFER_STRUCTURED`），确保旧库遇到不认识的 `usage` 位时安全返回 `LNV_ERR_INVALID_ARGUMENT`。
3. **`LNV_GPU_TEXTURE_STORAGE` 与 `LnvGpuBindGroupEntry` 扩展**：
   - 激活已有标志 `LNV_GPU_TEXTURE_STORAGE = 0x10u`（需 `LNV_GPU_FEATURE_STORAGE_TEXTURES` 且 `device_format_features` 含 `LNV_GPU_FORMAT_FEATURE_STORAGE`）；
   - **纹理维度限制**：`LNV_GPU_TEXTURE_STORAGE` 仅允许用于 `LNV_GPU_TEXTURE_DIMENSION_2D` 与 `LNV_GPU_TEXTURE_DIMENSION_2D_ARRAY`（与 `CUBE` / `CUBE_ARRAY` 或 `sample_count > 1` 组合返回 `LNV_ERR_INVALID_ARGUMENT`）；公共层在 `lnv_gpu_cmd_set_bind_group` 中校验：`LNV_GPU_BINDING_STORAGE_TEXTURE` 必须绑定 `2D` 纹理、`LNV_GPU_BINDING_STORAGE_TEXTURE_ARRAY` 必须绑定 `2D_ARRAY` 纹理，维度不匹配置 `LNV_ERR_INVALID_ARGUMENT`；
   - **1.0 存储纹理只写不读与强制拦截机制（Rev-OQ-3 已定案：采用方案 B）**：
     - 1.0 的 `LNV_GPU_TEXTURE_STORAGE` 仅支持**只写（write-only）**存储纹理，不新增 `LNV_GPU_FORMAT_FEATURE_STORAGE_RW`；需要读取纹理数据的计算着色器可将同一张纹理另作为采样纹理（`SAMPLED`）绑定读取，或使用两张纹理做乒乓（ping-pong）；
     - **编译期与运行期双重强制**：
       1. `shaderc` 在反射存储纹理绑定时，若发现着色器读取了存储纹理（SPIR-V 上存储图像变量缺少 `NonReadable` 修饰；HLSL 对 `RWTexture*` 做了 `Load` 或下标读），直接以**编译错误**拒绝，并在生成的着色器反射数据中写入存储纹理访问标记（标明该着色器已通过只写校验、不读存储纹理）；
       2. 运行期 `lnv_gpu_compute_pipeline_create`（及含存储纹理绑定的管线创建）核对 `shaderc` 写入反射数据的该标志：缺失该标志或标志表明着色器会读取存储纹理时，一律返回 `LNV_ERR_UNSUPPORTED`；
     - **Vulkan**：设备创建时仅查询并按支持情况启用 `VkPhysicalDeviceFeatures::shaderStorageImageWriteWithoutFormat`（**不再**查询或启用 `shaderStorageImageReadWithoutFormat`）；`LNV_GPU_FORMAT_FEATURE_STORAGE` 要求 `VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT` 且（若 SPIR-V 使用 `Image Format = Unknown`）已启用 `shaderStorageImageWriteWithoutFormat`（或由着色器显式声明 `[[vk::image_format(...)]]`）；
     - **Metal / D3D11 / D3D12**：Metal 按像素格式的写入能力逐格式填充 `LNV_GPU_FORMAT_FEATURE_STORAGE`；D3D11 / D3D12 查 `D3D11_FORMAT_SUPPORT_TYPED_UNORDERED_ACCESS_VIEW` / `D3D12_FORMAT_SUPPORT1_TYPED_UNORDERED_ACCESS_VIEW`；
     - **1.x 扩展方向**：后续如需支持同着色器读写存储纹理，可追加新格式能力位与绑定访问标志，不破坏 1.0 ABI；
   - 在 `LnvGpuBindGroupEntry` 末尾（1.0 前扩充，零初始化默认 0）追加：
     ```c
     uint32_t mip_level;    /* STORAGE_TEXTURE[_ARRAY] only: target mip level (0 for SAMPLED textures) */
     uint32_t array_layer;  /* STORAGE_TEXTURE only: 0 (reserved for single-slice view; STORAGE_TEXTURE_ARRAY binds full array) */
     ```
   - `LnvGpuBindGroupEntry::offset` 用于 `STORAGE_BUFFER_*` 时须为 `LnvGpuCaps::storage_offset_alignment` 的倍数，`range` 为 4 的倍数（`0` 表示至缓冲末尾）。

#### 计算着色器线程组尺寸（`LnvGpuShaderDesc` 扩展，Metal 必需）

Metal 的 `MTLComputeCommandEncoder::dispatchThreadgroups(_:threadsPerThreadgroup:)` 与 `dispatchThreadgroupsWithIndirectBuffer:indirectBufferOffset:threadsPerThreadgroup:` 均要求在 CPU 录制期显式传入线程组尺寸 `MTLSize`（计算管线本身不携带 `[numthreads]`）。为此，在已有首字段 `uint32_t size` 的 `LnvGpuShaderDesc` 末尾（1.0 冻结前，`LNV_DESC_HAS` 守卫）追加：

```c
/* Appended to LnvGpuShaderDesc (pre-1.0); populated by shaderc from [numthreads(x, y, z)]: */
uint32_t workgroup_size[3]; /* LNV_GPU_STAGE_COMPUTE: each >= 1, <= max_compute_workgroup_size[i],
                             * x*y*z <= max_compute_workgroup_invocations; non-CS: {0, 0, 0} */
```

- `lnv_gpu_shader_create` 与 `lnv_gpu_compute_pipeline_create` 校验：对 `LNV_GPU_STAGE_COMPUTE` 着色器，若 `LNV_DESC_HAS(desc, LnvGpuShaderDesc, workgroup_size)` 为假或任一维为 `0`，返回 `LNV_ERR_INVALID_ARGUMENT`；若任一维超出 `LnvGpuCaps::max_compute_workgroup_size[i]` 或三轴乘积（溢出检查）超出 `LnvGpuCaps::max_compute_workgroup_invocations`，返回 `LNV_ERR_LIMIT_EXCEEDED`；非计算阶段须为 `{0, 0, 0}`（否则返回 `LNV_ERR_INVALID_ARGUMENT`）。
- 后端缓存该 `workgroup_size[3]` 至着色器/计算管线对象，Metal 在 `DISPATCH` 与 `DISPATCH_INDIRECT` 录制时原样传入 `threadsPerThreadgroup`。

#### 计算管线与计算通道 API

```c
typedef struct LnvGpuComputePipelineDesc {
    uint32_t size;                /* = sizeof(LnvGpuComputePipelineDesc) */
    LnvGpuShader compute_shader;  /* stage == LNV_GPU_STAGE_COMPUTE */
    const char *debug_name;
} LnvGpuComputePipelineDesc;

#define LNV_GPU_COMPUTE_PIPELINE_DESC_SIZE_1_0 \
    ((uint32_t)LNV_SIZE_THROUGH(LnvGpuComputePipelineDesc, debug_name))

LNV_INLINE LnvGpuComputePipelineDesc lnv_gpu_compute_pipeline_desc_default(void)
{
    LnvGpuComputePipelineDesc d = {0};
    d.size = (uint32_t)sizeof(LnvGpuComputePipelineDesc);
    return d;
}

/**
 * Create a compute pipeline. The shader handle may be destroyed afterwards.
 * @return LNV_OK, LNV_ERR_UNSUPPORTED (no COMPUTE), LNV_ERR_INVALID_ARGUMENT, LNV_ERR_STALE_HANDLE,
 *         LNV_ERR_OUT_OF_MEMORY, LNV_ERR_DEVICE_LOST, LNV_ERR_WRONG_THREAD.
 * @ownership Caller owns the handle; destroy with lnv_gpu_compute_pipeline_destroy.
 * @thread owner thread
 * @stability stable
 */
LNV_API LnvResult lnv_gpu_compute_pipeline_create(LnvGpuDevice *device,
                                                  const LnvGpuComputePipelineDesc *desc,
                                                  LnvGpuComputePipeline *out_pipeline);

/** Invalidate the handle now; native object released after last possible GPU use. @thread owner thread @stability stable */
LNV_API void lnv_gpu_compute_pipeline_destroy(LnvGpuDevice *device, LnvGpuComputePipeline pipeline);

/** Begin a compute pass (outside any render or compute pass). @thread owner thread @stability stable */
LNV_API void lnv_gpu_cmd_begin_compute_pass(LnvGpuCommandBuffer *cmd);
/** End the open compute pass. @thread owner thread @stability stable */
LNV_API void lnv_gpu_cmd_end_compute_pass(LnvGpuCommandBuffer *cmd);
/** Bind a compute pipeline inside an open compute pass. @thread owner thread @stability stable */
LNV_API void lnv_gpu_cmd_set_compute_pipeline(LnvGpuCommandBuffer *cmd, LnvGpuComputePipeline pipeline);
/**
 * Dispatch `groups_x * groups_y * groups_z` workgroups inside an open compute pass.
 * Each dimension must be in 1..LnvGpuCaps::max_compute_workgroups[i] (0 is a valid no-op or rejected:
 * if any dimension is 0, no-op; exceeding caps sets LNV_ERR_LIMIT_EXCEEDED).
 * @thread owner thread @stability stable
 */
LNV_API void lnv_gpu_cmd_dispatch(LnvGpuCommandBuffer *cmd, uint32_t groups_x, uint32_t groups_y, uint32_t groups_z);
/**
 * Indirect compute dispatch reading LnvGpuDispatchIndirectArgs from `buffer` at `offset` (multiple of 4).
 * Requires LNV_GPU_FEATURE_INDIRECT_DRAW and LNV_GPU_BUFFER_INDIRECT usage on `buffer`.
 * @thread owner thread @stability stable
 */
LNV_API void lnv_gpu_cmd_dispatch_indirect(LnvGpuCommandBuffer *cmd, LnvGpuBuffer buffer, uint64_t offset);
```

同步与约束：
- 计算通道内复用的绑定命令：`lnv_gpu_cmd_set_bind_group` 与 `lnv_gpu_cmd_push_uniforms`；
- **计算通道状态机与命令边界（严格匹配 `gpu.h` 既有编码器约束）**：
  - `lnv_gpu_cmd_begin_compute_pass` 仅可在无打开渲染通道且无打开计算通道时调用；嵌套或于渲染通道内调用置 `LNV_ERR_PRECONDITION`；
  - 计算通道打开期间，禁止调用 `lnv_gpu_cmd_begin_render_pass`、`lnv_gpu_cmd_begin_compute_pass`、全部图形命令（`set_pipeline`、`set_vertex_buffer`、`set_index_buffer`、`set_viewport`、`set_scissor`、`set_stencil_reference`、`draw`、`draw_indexed`、`draw_indirect`、`draw_indexed_indirect`）、全部拷贝命令（`cmd_copy_buffer`、`cmd_copy_texture_to_buffer`、`cmd_copy_texture`）以及 GPU 计时命令（`cmd_begin_timing`、`cmd_end_timing`，兼容 Metal 编码器外计数器采样约束）；违例一律置命令缓冲错误 `LNV_ERR_PRECONDITION`；
  - 计算通道未关闭时调用 `lnv_gpu_submit` 返回 `LNV_ERR_PRECONDITION`；`T6-GPU-01` 同步更新 `include/lunivect/gpu.h` 中上述函数的公共注释；
- 同一 `dispatch` 中同一资源禁止既作为 `STORAGE_*_RW` / `STORAGE_TEXTURE[_ARRAY]` 又作为只读输入（公共层校验拒绝并返回 `LNV_ERR_INVALID_ARGUMENT`）；
- 后端自动插入计算屏障：同一计算通道内连续 `dispatch` 之间以及计算通道与后续渲染通道/拷贝之间保证 UAV 写入对后续读取可见（D3D11 绑定 UAV 前清理冲突 SRV 并在 `end_compute_pass` 解绑全部 UAV；Vulkan 插入 `PIPELINE_STAGE_COMPUTE_SHADER_BIT` + `SHADER_WRITE` → 后续阶段屏障；Metal 依赖计算编码器边界与 `memoryBarrierWithScope`；D3D12 插入 `UAV` 与目标状态转换屏障）。

### 3.6 间接绘制（`INDIRECT`）与纹理间拷贝

- **Vulkan `drawIndirectFirstInstance` 门控**：Vulkan 规范（`VUID-VkDrawIndirectCommand-firstInstance-00501`）规定未启用可选特性 `VkPhysicalDeviceFeatures::drawIndirectFirstInstance` 时，间接绘制缓冲中的 `firstInstance` 必须为 `0`（而间接缓冲可由 GPU 计算着色器写入，CPU 无法可靠拦截）。`src/gpu/vulkan/vulkan.c` 在设备创建时查询并启用 `drawIndirectFirstInstance`；**本 RFC 规定 Vulkan 后端仅在 `drawIndirectFirstInstance` 受支持并已启用时才置位 `LNV_GPU_FEATURE_INDIRECT_DRAW`**，确保所有报告 `INDIRECT_DRAW` 的设备无条件支持完整的 `LnvGpuDrawIndirectArgs` / `LnvGpuDrawIndexedIndirectArgs` 语义（含非零 `first_instance`；§8 Rev-OQ-1 已定案）。

```c
/* Standard indirect command layouts (byte-identical across D3D11, D3D12, Vulkan, Metal): */
typedef struct LnvGpuDrawIndirectArgs {
    uint32_t vertex_count;
    uint32_t instance_count;
    uint32_t first_vertex;
    uint32_t first_instance;
} LnvGpuDrawIndirectArgs;

typedef struct LnvGpuDrawIndexedIndirectArgs {
    uint32_t index_count;
    uint32_t instance_count;
    uint32_t first_index;
    int32_t  base_vertex;
    uint32_t first_instance;
} LnvGpuDrawIndexedIndirectArgs;

typedef struct LnvGpuDispatchIndirectArgs {
    uint32_t groups_x;
    uint32_t groups_y;
    uint32_t groups_z;
} LnvGpuDispatchIndirectArgs;

/**
 * Draw primitives with arguments read from `buffer` (LNV_GPU_BUFFER_INDIRECT) at `offset` (multiple of 4).
 * Requires LNV_GPU_FEATURE_INDIRECT_DRAW and an open render pass.
 * @thread owner thread @stability stable
 */
LNV_API void lnv_gpu_cmd_draw_indirect(LnvGpuCommandBuffer *cmd, LnvGpuBuffer buffer, uint64_t offset);

/**
 * Indexed draw with arguments read from `buffer` (LNV_GPU_BUFFER_INDIRECT) at `offset` (multiple of 4).
 * Requires LNV_GPU_FEATURE_INDIRECT_DRAW, an open render pass, and a bound index buffer.
 * @thread owner thread @stability stable
 */
LNV_API void lnv_gpu_cmd_draw_indexed_indirect(LnvGpuCommandBuffer *cmd, LnvGpuBuffer buffer, uint64_t offset);

/**
 * Outside any render/compute pass: copy a rectangular region from `src` (COPY_SRC) to `dst` (COPY_DST).
 * `src_region` and `dst_region` must be non-NULL with equal positive width/height within their target
 * mip dimensions; `src` and `dst` must have identical format (e.g. RGBA8_UNORM != RGBA8_UNORM_SRGB)
 * and sample_count == 1 (OQ-4). Overlapping source and destination rectangles on the same
 * `(texture, mip, layer)` subresource are forbidden and record LNV_ERR_INVALID_ARGUMENT.
 * On GLES 3.0 without GLES 3.2 / GL_EXT_copy_image / GL_OES_copy_image, only renderable color formats
 * are supported via glBlitFramebuffer; depth/stencil and non-renderable formats set LNV_ERR_UNSUPPORTED.
 * @thread owner thread @stability stable
 */
LNV_API void lnv_gpu_cmd_copy_texture(LnvGpuCommandBuffer *cmd,
                                      LnvGpuTexture src, const LnvGpuTextureRegion *src_region,
                                      LnvGpuTexture dst, const LnvGpuTextureRegion *dst_region);
```

### 3.7 后端 SPI（`include/lunivect/backend/gpu.h`）与 `tools/shaderc` 扩展

- **`include/lunivect/backend/gpu.h`（`@stability experimental`）**：
  - `LnvGpuObjectType` 新增 `LNV_GPU_OBJECT_COMPUTE_PIPELINE = 7u`；
  - `LnvGpuCmdType` 新增：`SET_STENCIL_REF (15u)`、`BEGIN_COMPUTE_PASS (16u)`、`END_COMPUTE_PASS (17u)`、`SET_COMPUTE_PIPELINE (18u)`、`DISPATCH (19u)`、`DISPATCH_INDIRECT (20u)`、`DRAW_INDIRECT (21u)`、`DRAW_INDEXED_INDIRECT (22u)`、`COPY_TEXTURE (23u)`；
  - `LnvGpuPassAttachment` 增补 `mip_level`、`array_layer`、`resolve_texture`、`resolve_mip`、`resolve_layer`；新增 `LnvGpuPassDepthAttachment` 并接入 `LnvGpuCmd::begin_pass`；
  - `LnvGpuResolvedBinding` 增补 `mip_level`、`array_layer`；
  - `LnvGpuBackendInterface` 末尾追加可选成员：`format_features`、`compute_pipeline_create`、`compute_pipeline_destroy`；`swapchain_create` 回填实际选定格式（增加 `LnvGpuFormat *out_format` 参数，SPI 属 `experimental`）。
- **`tools/shaderc/shaderc.py`**：
  - 新增 `compute` 阶段：FXC `cs_5_0`、DXC `cs_6_0`、SPIRV-Cross `--stage comp`；从计算着色器反射 `[numthreads(x, y, z)]` 并写入生成的 `LnvGpuShaderDesc::workgroup_size[3]`；
  - 支持反射 `TextureCube`、`TextureCubeArray`、`ByteAddressBuffer`（`STORAGE_BUFFER_RO`）、`RWByteAddressBuffer`（`STORAGE_BUFFER_RW`）、`RWTexture2D`（`STORAGE_TEXTURE`）、`RWTexture2DArray`（`STORAGE_TEXTURE_ARRAY`）；DXC 增加 `-fvk-u-shift 300 0`；
  - 按 B-10 实测结论更新 DXC 参数并扩展 `test_shaderc.py` 覆盖所有新绑定种类、计算着色器与 `workgroup_size[3]` 反射。

---

## 4. GLES 3.0 缺失能力降级矩阵（诚实上报，严禁伪装）

下表规定本 RFC 全部特性在 5 个后端上的能力上报与不支持时的公共层强制返回码：

| 能力 / 特性 | D3D11 | D3D12 | Vulkan 1.1+ | Metal 2.1+ | GLES 3.0 核心 | 对应能力查询 | 不支持时错误码 |
|---|---|---|---|---|---|---|---|
| 设备格式能力查询（B-01） | 全支持 | 全支持 | 全支持 | 全支持（`D24S8` 按 `isDepth24Stencil8PixelFormatSupported` 查询） | 全支持（核心仅子集） | `lnv_gpu_device_format_features` | `LNV_ERR_UNSUPPORTED` |
| 独立混合 / 写掩码（B-04） | 1 | 1 | `independentBlend` | 1 | 0（ES 3.2/扩展 1） | `LNV_GPU_FEATURE_INDEPENDENT_BLEND` | `LNV_ERR_UNSUPPORTED` |
| `base_vertex != 0`（B-06） | 1 | 1 | 1 | 1 | 0（ES 3.2/扩展 1） | `LNV_GPU_FEATURE_DRAW_BASE_VERTEX` | `LNV_ERR_UNSUPPORTED` |
| 各向异性过滤（B-09） | 1（16） | 1（16） | `samplerAnisotropy` | 1（16） | 0（`EXT` 扩展 1） | `LNV_GPU_FEATURE_ANISOTROPY` + `max_anisotropy` | 静默钳位至上限（不报错） |
| 深度偏移钳位 `depth_bias_clamp` | 1 | 1 | `depthBiasClamp` | 1 | 0 | `LNV_GPU_FEATURE_DEPTH_BIAS_CLAMP` | 静默视为 `0.0f`（Rev-OQ-2 已定案） |
| 深度 `[0,1]` / 反向 Z | 1 | 1 | 1 | 1 | 0（`EXT_clip_control` 1） | `LNV_GPU_FEATURE_DEPTH_CLIP_ZERO_TO_ONE` | 上层按能力位退回常规 Z |
| 深度/模板（`D16_UNORM`） | 1 | 1 | 1（规范必选） | 1 | 1（核心） | `FORMAT_FEATURE_DEPTH_STENCIL` | `LNV_ERR_UNSUPPORTED` |
| 深度（`D32_FLOAT`） | 1 | 1 | 按设备查询（与 D24 至少择一） | 1 | 1（核心） | `FORMAT_FEATURE_DEPTH_STENCIL` | `LNV_ERR_UNSUPPORTED` |
| 深度+模板（`D32_FLOAT_S8_UINT` / `D24_UNORM_S8_UINT`） | 均支持 | 均支持 | 按设备查询（两者至少择一） | `D32FS8` 恒支持；`D24S8` 按 `isDepth24Stencil8PixelFormatSupported`（Apple Silicon 为 0，Intel Mac 可为 1） | 均核心 | `FORMAT_FEATURE_DEPTH_STENCIL` | `LNV_ERR_UNSUPPORTED` |
| MSAA + Resolve | 1（≥4x，整数格式无 Resolve） | 1（≥4x，整数格式无 Resolve） | 1（≥4x，整数格式无 Resolve） | 1（≥4x，整数格式无 Resolve） | 1（≥4x，整数格式无 Resolve） | `max_msaa_samples` + `MSAA_RESOLVE` + `FORMAT_FEATURE_MSAA` / `FORMAT_FEATURE_MSAA_RESOLVE` | `LNV_ERR_UNSUPPORTED` |
| `CUBE` 立方体贴图 | 1 | 1 | 1 | 1 | 1（核心） | 恒支持 | — |
| `CUBE_ARRAY` | 1 | 1 | `imageCubeArray` | 1 | 0（ES 3.2/扩展 1） | `LNV_GPU_FEATURE_TEXTURE_CUBE_ARRAY` | `LNV_ERR_UNSUPPORTED` |
| `2D_ARRAY` 渲染目标 | 1 | 1 | 1 | 1 | 1（核心） | `LNV_GPU_FEATURE_TEXTURE_2D_ARRAY_RENDER_TARGET` | `LNV_ERR_UNSUPPORTED` |
| `cmd_copy_texture`（纹理间拷贝，OQ-4） | 1（全格式） | 1（全格式） | 1（全格式） | 1（全格式） | 可渲染颜色格式走 [`glBlitFramebuffer`](https://registry.khronos.org/OpenGL-Refpages/es3.0/html/glBlitFramebuffer.xhtml)；深度及不可渲染格式缺 [`glCopyImageSubData`](https://registry.khronos.org/OpenGL-Refpages/es3/html/glCopyImageSubData.xhtml)（ES 3.2）/[`GL_EXT_copy_image`](https://registry.khronos.org/OpenGL/extensions/EXT/EXT_copy_image.txt)/[`GL_OES_copy_image`](https://registry.khronos.org/OpenGL/extensions/OES/OES_copy_image.txt) 时不支持 | `FORMAT_FEATURE_RENDER_TARGET`（或后端扩展） | `LNV_ERR_UNSUPPORTED` |
| 计算着色器与计算通道 | 1 | 1 | 1 | 1 | **0**（ES 3.1+） | `LNV_GPU_FEATURE_COMPUTE` | `LNV_ERR_UNSUPPORTED` |
| `STORAGE` 缓冲 | 1 | 1 | 1 | 1 | **0**（ES 3.1+） | `LNV_GPU_FEATURE_STORAGE_BUFFERS` | `LNV_ERR_UNSUPPORTED` |
| `STORAGE` 纹理（1.0 只写） | 逐格式（`TYPED_UAV`） | 逐格式（`TYPED_UAV`） | 逐格式（`STORAGE_IMAGE_BIT` + `shaderStorageImageWriteWithoutFormat`） | 逐格式（可写像素格式） | **0**（ES 3.1+） | `STORAGE_TEXTURES` + `FORMAT_FEATURE_STORAGE`（`shaderc` 拦截读取 + 运行期核对反射标志） | `LNV_ERR_UNSUPPORTED` |
| 顶点阶段只读存储缓冲 | 1 | 1 | 1 | 1 | **0** | `LNV_GPU_FEATURE_VERTEX_STORAGE_BUFFERS` | `LNV_ERR_UNSUPPORTED` |
| `INDIRECT` 绘制 / 分派 | 1 | 1 | `drawIndirectFirstInstance` | 1 | **0**（ES 3.1+） | `LNV_GPU_FEATURE_INDIRECT_DRAW` | `LNV_ERR_UNSUPPORTED` |
| UBO 大小 / 槽位上限（B-05） | 64 KiB / 14 | 64 KiB / 14 | ≥ 64 KiB / 14 | 64 KiB / 14 | ≥ 16 KiB / 12 | `max_uniform_block_size` / `max_uniform_blocks_per_stage` | `LNV_ERR_LIMIT_EXCEEDED` |

---

## 5. ABI 基线更新方式（依据 `DECISIONS.md` 2026-12-14 第（5）条）

1.0 发布已顺延至 Phase 5–7 完成后的 Phase R，允许在 1.0 冻结前经已接受 RFC 调整 `gpu.h` / `core/native.h` 并在**同一实现 PR（`T6-GPU-01`）**中同步刷新全部 ABI 门禁基线。`T6-GPU-01` 必须按以下顺序在同一 PR 内完成并提交：

1. **公共头文件与规范同步**：
   - 更新 `include/lunivect/gpu.h` 与 `include/lunivect/core/native.h`（所有新增公共函数带完整 `@thread`、`@ownership`、`@return`、`@stability stable` 注释）；
   - 更新 `docs/architecture/07-memory-and-lifetime.md` §1（在 GPU `0x20..0x2F` 段登记 `LNV_HANDLE_TAG_GPU_COMPUTE_PIPELINE = 0x26u`）；
   - 更新 `docs/rfc/0021-host-interface-evolution-and-abi.md` §4.2 / §4.3 / §5（将 `LnvGpuCaps` 从第 ③ 类迁至第 ② 类、`LnvGpuRenderPassDesc` 与 `LnvGpuComputePipelineDesc` 纳入第 ① 类；§4.3 补充允许超过 32 位的能力掩码使用 `uint64_t`，如 `LnvGpuFeatureFlags`；注明依据本 RFC 与 `DECISIONS.md` 2026-12-14）。
2. **元数据与文档生成**：
   - 运行 `tools/metagen` 刷新 `schemas/api.schema.json`、`docs/api/reference/`、`SKILL.md` / `llms.txt` / `llms-full.txt`。
3. **ABI 基线快照刷新**：
   - 运行 `python tools/checks/check_abi.py --export-baseline` 更新 `specs/abi-1.0.json`；
   - PR 描述中**必须逐项核对 `git diff specs/abi-1.0.json`**：仅允许移除 B-03 的 6 个 `*_COUNT` 宏、变更 `lnv_gpu_device_caps` 返回类型（`void` → `LnvResult`，OQ-1 定案）、以及新增本 RFC 声明的函数与常量，禁止出现任何计划外的删减或改签。
4. **C17 / C++17 布局锁更新（`tests/abi/test_abi_layout.c`）**：
   - 更新 `LnvGpuCaps`（新增首字段 `size`、删除冗余 `bool compute`/`storage_textures`、全部新字段 `offsetof`、`_Static_assert(LNV_GPU_CAPS_SIZE_1_0 <= sizeof(LnvGpuCaps))` 与 1.0 基线等式断言）；
   - 更新 `LnvGpuColorAttachment`、`LnvGpuRenderPassDesc`（首字段 `size` + `LNV_GPU_RENDER_PASS_DESC_SIZE_1_0`）、`LnvGpuShaderDesc`（尾部追加 `workgroup_size[3]`）、`LnvGpuBindGroupEntry`；
   - 新增 `LnvGpuComputePipeline` 句柄锁、`LnvGpuComputePipelineDesc`（首字段 `size` + `LNV_GPU_COMPUTE_PIPELINE_DESC_SIZE_1_0`）、`LnvGpuStencilFaceState`、`LnvGpuDepthStencilState`（含 `int32_t depth_bias`）、`LnvGpuDepthStencilAttachment`、`LnvGpuDrawIndirectArgs`、`LnvGpuDrawIndexedIndirectArgs`、`LnvGpuDispatchIndirectArgs` 的大小、对齐与成员偏移断言（在 Windows MSVC/clang-cl、Linux GCC/Clang、macOS Clang 的 C17 与 C++17 模式下全部一致）。
5. **静态守卫、`KI-073` 联动与迁移文档**：
   - 在 `tools/checks/check_repo.py` 规则 11 中登记 `LNV_GPU_CAPS_SIZE_1_0`、`LNV_GPU_RENDER_PASS_DESC_SIZE_1_0` 与 `LNV_GPU_COMPUTE_PIPELINE_DESC_SIZE_1_0`（防止在源码中直接将外部 `size` 与 `sizeof(T)` 硬比较）；
   - 联动修复或以独立小 PR 修复 `KI-073`（`src/platform/raw_input.c:113` 改用 `LNV_PLATFORM_RAW_INPUT_CAPS_SIZE_1_0` 与 OQ-1 前缀拷贝规则，并补较旧 `size` 兼容测试）；
   - 更新 `docs/migration/0.x-to-1.0.md`：记录 `lnv_gpu_device_caps` 返回 `LnvResult`、`LnvGpuCaps` 须以 `lnv_gpu_caps_init()` 初始化且删除冗余 `compute`/`storage_textures` 布尔字段、`LnvGpuRenderPassDesc` 新增首字段 `size`、`LnvGpuSwapchainDesc::format = 0` 新语义及 6 个 `*_COUNT` 宏移除；
   - 确认 `python tools/checks/check_abi.py --check` 与 `python tools/checks/check_repo.py` 全绿。

---

## 6. 测试计划（在 `T6-GPU-01` 实现 PR 中全部落地）

所有测试必须在 **D3D11（Windows WARP）+ Vulkan（Linux/Windows lavapipe + 验证层含同步验证）+ Metal（macOS Paravirtual + `MTL_DEBUG_LAYER=1`）+ 公共层 CPU 测试后端** 上运行并通过，验证层/调试层零错误零警告。

### 6.1 B-01 至 B-10 专项测试

| 编号 | 测试名（拟） | 覆盖要点 |
|---|---|---|
| **B-01** | `gpu.<be>.format_features`、`gpu.common.format_features_gate` | 核对三后端全部 19 种格式的特征位与真实创建/渲染结果一致（`R32_UINT` 永不置 `MSAA_RESOLVE`；Metal 的 `D24_UNORM_S8_UINT` 断言与 `texture_create` 结果一致，且在 Apple Silicon / arm64 macOS 上断言为 0）；测试后端模拟不支持某格式用途时返回 `LNV_ERR_UNSUPPORTED`；TSan 下多线程并发调用 `lnv_gpu_device_format_features` 无数据竞争 |
| **B-02** | `gpu.<be>.swapchain_format`、`app.swapchain_rgba8_only` | `format = 0` 创建交换链后 `lnv_gpu_swapchain_format` 返回有效非 0 格式；测试后端模拟仅支持 `RGBA8_UNORM` 时，App + Render2D 正常出图且不依赖 `BGRA8_UNORM` |
| **B-03** | `abi.layout_c` / `abi.layout_cpp` | 验证 6 个 `*_COUNT` 宏在 C17/C++17 公共头中已不可见，内部构建正常 |
| **B-04** | `gpu.common.independent_blend_gate` | 测试后端关 `INDEPENDENT_BLEND`：多目标同混合/写掩码成功，异混合或异写掩码返回 `LNV_ERR_UNSUPPORTED` |
| **B-05** | `gpu.common.gles3_min_limits`、`render2d.clip_table_16k` | 测试后端模拟 GLES 3.0 最低上限（`max_uniform_block_size = 16384`、`max_uniform_blocks_per_stage = 12`、`max_sampled_textures_per_stage = 16`）：验证 Render2D（含 > 250 个解析裁剪跨分块场景）、YUV、Custom 着色器管线均创建成功且渲染像素正确；超限着色器返回 `LNV_ERR_LIMIT_EXCEEDED` |
| **B-06** | `gpu.common.base_vertex_gate` | 测试后端关 `DRAW_BASE_VERTEX`：`base_vertex == 0` 正常，`base_vertex != 0` 置命令缓冲错 `LNV_ERR_UNSUPPORTED` |
| **B-07** | `gpu.common.caps_size_compat` | **（必测，OQ-1 方案 B）**：① `device == NULL`、`out_caps == NULL` 或 `out_caps->size < LNV_GPU_CAPS_SIZE_1_0`（含 `size == 0`）均返回 `LNV_ERR_INVALID_ARGUMENT` 且验证哨兵字节证实写入 0 字节；② 模拟 1.1 扩展结构场景（传入较小旧 `LNV_GPU_CAPS_SIZE_1_0`），前后置哨兵字节，证实仅写 `min(caller_size, sizeof(LnvGpuCaps))` 字节、尾部哨兵零破坏且写回 `out_caps->size`；③ 传入更大 `size`（`sizeof + 32`）且尾部预填 `0xAA`，证实库仅写前 `sizeof(LnvGpuCaps)` 字节、**尾部 `0xAA` 哨兵保持原样不被清零**且写回 `out_caps->size = sizeof(LnvGpuCaps)`（证明即使未初始化大垃圾 `size` 也不会越界写） |
| **B-09** | `gpu.common.aniso_clamp_and_recover_busy` | 模拟 `max_anisotropy == 1` 设备传 `max_anisotropy = 16` 静默成功；模拟 `device_recover` 首次返回 `LNV_ERR_BUSY` 后重试返回 `LNV_OK` |
| **B-10** | `gpu.<be>.draw_system_ids`、`gpu.vulkan.no_draw_parameters_reject` | **先实测再对齐**：在 D3D11/Vulkan/Metal 上用着色器输出 `(SV_VertexID, SV_InstanceID)` 到回读纹理，分别测试 `first_vertex = 3`、`base_vertex = 4`、`first_instance = 5` 三种情况；对齐 `shaderc`（按着色器开关：用户默认开、内置着色器一律关）与 Vulkan `shaderDrawParameters` 后三后端逐像素一致；另测模拟 `shader_draw_parameters == false` 时，含 `OpCapability DrawParameters (4427)` 的用户 SPIR-V 在 `shader_create` 返回 `LNV_ERR_UNSUPPORTED`，而全部内置 Render2D/YUV/Custom 着色器不含能力 `4427` 可正常加载绘制，且 Render2D 提交绘制处含 `first_vertex == 0` / `base_vertex == 0` Debug 断言 |

### 6.2 Phase 6 3D 与计算 RHI 扩展测试

1. **深度、反向 Z、模板、阴影仅深度通道与比较采样器（`gpu.<be>.depth_stencil`）**：
   - 常规 Z（`clear = 1.0`, `LESS`）与**反向 Z**（`clear = 0.0`, `GREATER_EQUAL`）重叠两三角形遮挡像素精确断言；
   - 模板写入（`REPLACE`）+ `cmd_set_stencil_reference` 掩码筛选像素断言；
   - 仅深度通道（`color_count == 0`, `fragment_shader == {0}`）+ `depth_bias` 渲染到 `D32_FLOAT` 阴影纹理，下一通道用 `LnvGpuSamplerDesc::compare = LNV_GPU_COMPARE_LESS_EQUAL`（及反向 Z `GREATER_EQUAL`）做 PCF 采样并验证阴影区域与受光区域像素；
   - `depth_read_only = true` 配合 `depth_write = true` 或 `depth_load = LNV_GPU_LOAD_CLEAR` 均返回/置 `LNV_ERR_INVALID_ARGUMENT`；纯深度格式（`D16_UNORM`/`D32_FLOAT`）配合 `stencil_test = true` 返回 `LNV_ERR_INVALID_ARGUMENT`。
2. **MSAA + Resolve（`gpu.<be>.msaa_resolve`）**：
   - 4x MSAA 渲染斜边高对比度三角形，经 `resolve_texture` 解析到 1x 纹理并回读，断言斜边像素出现非 0/255 的抗锯齿中间灰度值（证明真实 MSAA 生效，而非 1x 伪造）；
   - 负面校验：整数格式 `LNV_GPU_FORMAT_R32_UINT` 做 MSAA Resolve 返回 `LNV_ERR_UNSUPPORTED`；sample_count 不匹配、非 2 的幂、超 `max_msaa_samples`、MSAA + `mip_levels > 1` / `STORAGE` / `2D_ARRAY` 全部返回 `LNV_ERR_INVALID_ARGUMENT` 或 `LNV_ERR_UNSUPPORTED`。
3. **立方体贴图与 `2D_ARRAY` 渲染目标（`gpu.<be>.cube_and_array_rt`）**：
   - 渲染 4 种不同颜色到 4 层 `2D_ARRAY` 的第 0..3 层，下一通道采样验证每层独立无串扰；
   - 渲染 6 种不同颜色到 `CUBE` 的 6 个面（`+X..-Z`），下一通道按 6 个主轴方向向量采样，验证三后端面序完全一致；
   - `CUBE_ARRAY`（2 个立方体 = 12 层）渲染与采样测试（支持 `TEXTURE_CUBE_ARRAY` 的设备上）；
   - 非正方形 `CUBE`、`array_layers % 6 != 0`、`CUBE`/`CUBE_ARRAY` 组合 `LNV_GPU_TEXTURE_STORAGE` 返回 `LNV_ERR_INVALID_ARGUMENT`。
4. **计算着色器、存储资源与间接绘制（`gpu.<be>.compute_and_indirect`）**：
   - 计算着色器从 `STORAGE_BUFFER_RO` 读输入，写入 `STORAGE_BUFFER_RW` 与 `STORAGE_TEXTURE`（`2D`，含非 0 `mip_level`）及 `STORAGE_TEXTURE_ARRAY`（`2D_ARRAY`），随后渲染通道直接采样该存储纹理并以存储缓冲作顶点/只读缓冲读取（验证计算→图形自动屏障与 Metal `workgroup_size[3]` 传入，Vulkan 同步验证层零警告）；
   - 端到端 GPU-driven 链路：计算着色器向 `LNV_GPU_BUFFER_STORAGE | LNV_GPU_BUFFER_INDIRECT` 写入 `LnvGpuDrawIndirectArgs`（含非零 `first_instance`）与 `LnvGpuDrawIndexedIndirectArgs`，渲染通道立即调用 `cmd_draw_indirect` / `cmd_draw_indexed_indirect` 并回读验证渲染出的三角形像素；另测 `cmd_dispatch_indirect`；
   - 负面校验：测试后端关闭 `COMPUTE` / `STORAGE_BUFFERS` / `STORAGE_TEXTURES` / `INDIRECT_DRAW` / `VERTEX_STORAGE_BUFFERS` 时，所有对应创建与录制调用返回 `LNV_ERR_UNSUPPORTED`；计算着色器 `workgroup_size` 含 0 或超限、`STORAGE_TEXTURE` 与 `STORAGE_TEXTURE_ARRAY` 维度错配、同资源既只读又读写绑定返回 `LNV_ERR_INVALID_ARGUMENT`；计算通道内调用绘制/拷贝/`begin_timing`/`end_timing`/嵌套通道或未关闭计算通道直接 `submit` 均返回/置 `LNV_ERR_PRECONDITION`。
5. **纹理间拷贝、设备丢失恢复、稳态零分配与 `shaderc` 自测**：
   - `cmd_copy_texture` 跨 mip/layer 复制回读验证；负面校验：`NULL` 区域、尺寸不相等、格式不一致（如 `RGBA8_UNORM` vs `RGBA8_UNORM_SRGB`）、同 `(texture, mip, layer)` 矩形重叠均置 `LNV_ERR_INVALID_ARGUMENT`；
   - 含深度纹理、MSAA 纹理、立方体贴图、存储缓冲/纹理与计算管线的设备模拟丢失恢复测试（D3D11/Vulkan），句柄保持有效且零泄漏；
   - 稳态 3D 帧（含计算通道 + 深度/MSAA 渲染通道）计数分配器验证 0 次堆分配；
   - `tools/shaderc/test_shaderc.py` 新增计算着色器（含 `workgroup_size[3]` 反射）、`TextureCube`/`TextureCubeArray`、`ByteAddressBuffer`/`RWByteAddressBuffer`/`RWTexture2D`/`RWTexture2DArray`（含读取存储纹理被 `shaderc` 拒绝与只写反射标志校验）与 B-10 参数反射单元测试。

---

## 7. 已定案的决策（OQ-1 至 OQ-4，2026-12-14，Claude）

1. **OQ-1（`lnv_gpu_device_caps` 与 `LnvGpuCaps::size`）：采纳方案 B，并将签名改为返回 `LnvResult`。**
   - `LnvResult lnv_gpu_device_caps(const LnvGpuDevice *device, LnvGpuCaps *out_caps)`：`device == NULL`、`out_caps == NULL` 或 `out_caps->size < LNV_GPU_CAPS_SIZE_1_0` 时返回 `LNV_ERR_INVALID_ARGUMENT` 且不写入任何字节；
   - 否则最多写入 `n = min(out_caps->size, sizeof(LnvGpuCaps))` 字节，绝不触碰 `n` 之后的内容（避免调用方漏初始化 `size` 为巨大垃圾值时发生越界清零），最后写回 `out_caps->size = n`；
   - 删除原 `LnvGpuCaps` 中的冗余 `bool compute` 与 `bool storage_textures`，统一以 `features` 为唯一来源；
   - 同步登记 `KI-073` 追踪 `src/platform/raw_input.c:113` 改用 `LNV_PLATFORM_RAW_INPUT_CAPS_SIZE_1_0` 与相同前缀拷贝规则。
2. **OQ-2（`LnvGpuRenderPassDesc` 首字段 `size`）：采纳方案 A。** 趁 1.0 前补首字段 `uint32_t size`（升级为 `RFC-0021` 第 ① 类结构，附 `LNV_GPU_RENDER_PASS_DESC_SIZE_1_0` 与 `lnv_gpu_render_pass_desc_default()`），为 1.x 追加查询/调试标记留出无 `_ex` 演进空间。
3. **OQ-3（`LNV_GPU_BUFFER_STORAGE` 原始缓冲 vs 结构化缓冲）：采纳方案 A。** 1.0 仅提供原始字节寻址缓冲（`ByteAddressBuffer` / `RWByteAddressBuffer`）；未来 1.x 若新增结构化缓冲，禁止仅在 `LnvGpuBufferDesc` 尾部追加 `structure_stride`（违反 `RFC-0021` §4.2“可安全忽略”规则），必须配新 `LnvGpuBufferUsage` 标志位使旧库返回 `LNV_ERR_INVALID_ARGUMENT`。
4. **OQ-4（`lnv_gpu_cmd_copy_texture`）：采纳方案 A。** 纳入本 RFC；§4 降级矩阵已明确 GLES 3.0 核心无 `glCopyImageSubData`（可渲染颜色走 `glBlitFramebuffer`，深度与不可渲染格式缺扩展时返回 `LNV_ERR_UNSUPPORTED`）并附官方规范出处。

---

## 8. `T6-RFC-01b` 修订记录与定案（2026-12-15）

对照跨规范核对清单（10 项发现），本修订稿已完成以下 10 项补正：
1. `LnvGpuShaderDesc` 尾部追加 `uint32_t workgroup_size[3]`（Metal `threadsPerThreadgroup` 必需，由 `shaderc` 从 `[numthreads]` 反射填充）；
2. Vulkan 查询并启用 `drawIndirectFirstInstance`，并由其门控 `LNV_GPU_FEATURE_INDIRECT_DRAW`（Rev-OQ-1 已定案）；
3. `LnvGpuDepthStencilState::depth_bias` 改为 `int32_t`（对齐 D3D11/D3D12），并补充 Vulkan `depthBiasClamp` 启用与 `LNV_GPU_FEATURE_DEPTH_BIAS_CLAMP` 降级规则（Rev-OQ-2 已定案）；
4. 1.0 存储纹理收紧为只写不读（不增 `STORAGE_RW`）：`shaderc` 在反射时拦截对存储纹理的读取并写入只写校验标志，运行期管线创建核对标志缺失或含读操作返回 `LNV_ERR_UNSUPPORTED`；Vulkan 仅需 `shaderStorageImageWriteWithoutFormat`（Rev-OQ-3 已定案）；
5. 新增 `LNV_GPU_FORMAT_FEATURE_MSAA_RESOLVE` 并显式拒绝整数颜色格式（`R32_UINT`）的 MSAA Resolve；
6. 拆分 `LNV_GPU_BINDING_STORAGE_TEXTURE`（`2D`）与 `LNV_GPU_BINDING_STORAGE_TEXTURE_ARRAY`（`2D_ARRAY`），禁止 `CUBE`/`CUBE_ARRAY` 使用 `STORAGE`；
7. 为 `LnvGpuComputePipelineDesc` 补齐 `LNV_GPU_COMPUTE_PIPELINE_DESC_SIZE_1_0`、`lnv_gpu_compute_pipeline_desc_default()` 及 §5.4/§5.5 门禁登记；
8. 补全计算通道与图形命令、拷贝命令、GPU Timing 及 `lnv_gpu_submit` 的 `LNV_ERR_PRECONDITION` 状态机约束；
9. 补全 `depth_read_only` 禁止 `LOAD_CLEAR`、纯深度格式禁止 `stencil_test`，以及 `cmd_copy_texture` 要求 `identical format`、非 NULL 区域与禁止同 subresource 重叠拷贝；
10. Metal `D24_UNORM_S8_UINT` 改为按 `isDepth24Stencil8PixelFormatSupported` 查询（避免在 Intel Mac 误报），并同步 `RFC-0021` §4.3 允许 64 位能力位掩码使用 `uint64_t`。

### 已定案的修订决策（Rev-OQ-1 至 Rev-OQ-3，Claude，2026-12-15）

- **Rev-OQ-1（Vulkan `drawIndirectFirstInstance`）：已定案（Claude，2026-12-15）— 采用方案 A。**
  - Vulkan 仅在支持并启用 `drawIndirectFirstInstance` 时置位 `LNV_GPU_FEATURE_INDIRECT_DRAW`。间接缓冲可由 GPU 写入，CPU 无法校验 `first_instance == 0`，方案 B 等价于把未定义行为交给调用方；且缺该特性的多为老移动 GPU，GLES 3.0 后端本来就无间接绘制，上层 Render3D 无论如何需提供无间接绘制路径，方案 A 不增加额外工作量。
- **Rev-OQ-2（无 `depthBiasClamp` 时传入非零 `depth_bias_clamp`）：已定案（Claude，2026-12-15）— 采用方案 A。**
  - 不支持时静默按 `0.0f` 处理，并提供 `LNV_GPU_FEATURE_DEPTH_BIAS_CLAMP` 供查询；与本 RFC 对各向异性过滤的静默钳位策略一致（仅影响画质的参数不报错），且 GLES 3.0 核心本无 clamp。
- **Rev-OQ-3（`STORAGE_TEXTURE` 读写能力表达）：已定案（Claude，2026-12-15）— 采用方案 B。**
  - 1.0 存储纹理**只写不读**，不新增 `LNV_GPU_FORMAT_FEATURE_STORAGE_RW`，由 `shaderc` 反射拦截读取（SPIR-V 缺少 `NonReadable` 或 HLSL 对 `RWTexture*` 做 `Load`/下标读即报编译错误）并在运行期管线创建核对反射标志（缺失或表明会读则返回 `LNV_ERR_UNSUPPORTED`）；Vulkan 仅启用 `shaderStorageImageWriteWithoutFormat`。
  - 理由：方案 A 仅靠查询位无法拦截误读，会导致 Vulkan 违反 `shaderStorageImageReadWithoutFormat` 触发未定义行为（D3D11 FL11_0 与 Metal Tier1 也仅极少数格式可读），而逐格式读写校验属 Phase 6 用不上的额外工作量；需要读取的场景可将同一纹理另绑为采样纹理或用双纹理乒乓。
  - **1.x 扩展方向（原方案 A）**：后续如需同着色器读写存储纹理，可追加新的格式能力位与绑定访问标志，属于纯增量扩展，不破坏 1.0 ABI。
