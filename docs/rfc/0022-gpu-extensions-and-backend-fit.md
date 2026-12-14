# RFC-0022: GPU API 1.0 冻结前适配修订（B-01 至 B-10）与 Phase 6 3D / 计算 RHI 扩展

- 状态：**Proposed（2026-12-14，待 Claude 审查）**
- 作者：Neon
- 审查者：待 Claude 审查（首席架构师）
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
#define LNV_GPU_FORMAT_FEATURE_STORAGE       0x40u /* usable with LNV_GPU_TEXTURE_STORAGE */
#define LNV_GPU_FORMAT_FEATURE_MSAA          0x80u /* supports sample_count > 1 (up to max_msaa_samples) */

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
2. **`LnvGpuFormatInfo` 布局零变更**：仅修订 `renderable`、`blendable`、`filterable` 字段注释为“D3D11/Vulkan/Metal 桌面基线下的典型能力，不同设备（如移动 Vulkan、Metal 无 D24S8、GLES 3.0）的实际支持以 `lnv_gpu_device_format_features` 为准”。
3. **统一校验收紧**：
   - `lnv_gpu_texture_create` 校验纹理 `usage` 与 `sample_count > 1` 时，从“只查静态 `LnvGpuFormatInfo`”改为查 `lnv_gpu_device_format_features(device, desc->format)`；所需位缺失返回 `LNV_ERR_UNSUPPORTED`；
   - `lnv_gpu_pipeline_create` 校验每个颜色目标具备 `RENDER_TARGET`（启用混合时另需 `BLENDABLE`）、深度附件具备 `DEPTH_STENCIL`、`sample_count > 1` 具备 `MSAA`，缺失返回 `LNV_ERR_UNSUPPORTED`。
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
#define LNV_GPU_FEATURE_INDIRECT_DRAW                  (1ULL << 7)  /* LNV_GPU_BUFFER_INDIRECT & *_indirect commands */
#define LNV_GPU_FEATURE_TEXTURE_CUBE_ARRAY             (1ULL << 8)  /* LNV_GPU_TEXTURE_DIMENSION_CUBE_ARRAY */
#define LNV_GPU_FEATURE_TEXTURE_2D_ARRAY_RENDER_TARGET (1ULL << 9)  /* 2D_ARRAY / CUBE color or depth-stencil attachment */
#define LNV_GPU_FEATURE_MSAA_RESOLVE                   (1ULL << 10) /* LnvGpuColorAttachment::resolve_texture */
#define LNV_GPU_FEATURE_VERTEX_STORAGE_BUFFERS         (1ULL << 11) /* STORAGE_BUFFER_RO bound in vertex stage */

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
    bool compute;                       /* mirrors (features & LNV_GPU_FEATURE_COMPUTE) != 0 */
    bool storage_textures;              /* mirrors (features & LNV_GPU_FEATURE_STORAGE_TEXTURES) != 0 */
    bool timestamp_queries;
    bool bc_compression;
    bool astc_compression;
    bool hdr_output;
    bool external_texture_nv12;
    bool tearing_supported;
    bool present_wait;
    uint64_t dedicated_video_memory;
    uint64_t shared_system_memory;
    /* RFC-0022 (B-07 Option C + Phase 6 3D/compute limits): */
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

LNV_INLINE LnvGpuCaps lnv_gpu_caps_init(void)
{
    LnvGpuCaps c;
    memset(&c, 0, sizeof(c));
    c.size = (uint32_t)sizeof(LnvGpuCaps);
    return c;
}
```

冻结常量与填充规则：
1. 定义 `#define LNV_GPU_CAPS_SIZE_1_0 ((uint32_t)LNV_SIZE_THROUGH(LnvGpuCaps, max_compute_workgroups))`（并遵守 `RFC-0021` §3.3 规则，1.1+ 仅在末尾追加字段且永不修改 `LNV_GPU_CAPS_SIZE_1_0`）。
2. `lnv_gpu_device_caps(const LnvGpuDevice *device, LnvGpuCaps *out_caps)` 保持既有函数签名不变，按 `RFC-0021` 第 ② 类输出结构规则执行：
   - 若 `device == NULL || out_caps == NULL`：直接返回；
   - 若 `out_caps->size < sizeof(uint32_t)`（调用方漏填 `.size`）：Debug 触发 `LNV_ASSERT`，Release 安全返回、绝不写入越界内存（见 OQ-1）；
   - 正常调用：库准备内部完整 `LnvGpuCaps full`（`full.size = sizeof(LnvGpuCaps)`），记 `caller_size = out_caps->size`、`copy_n = caller_size < sizeof(full) ? caller_size : (uint32_t)sizeof(full)`，将 `full` 的前 `copy_n` 字节拷入 `out_caps`；若 `caller_size > sizeof(full)`，将尾部 `[sizeof(full), caller_size)` 清零，最后将 `out_caps->size = copy_n` 写回以报告实际填充的字节数。
   - 这样，未来 1.x 新库面对 1.0 旧二进制传入的较小 `size`，仅写入其能容纳的前缀字节，**绝不越界写**；旧库面对未来新二进制传入的较大 `size`，尾部被安全清零且 `out_caps->size` 准确标明旧库填充范围。
3. 同步修订 `docs/rfc/0021-host-interface-evolution-and-abi.md` §4.2/§5，将 `LnvGpuCaps` 从第 ③ 类迁至第 ② 类（依据 `DECISIONS.md` 2026-12-14 第（5）条）。

### 2.8 B-08 与 B-09：文档契约澄清

- **B-08（`LnvGpuBufferDesc::usage` 注释）**：补充说明 WebGL 2.0 后端下将 `LNV_GPU_BUFFER_VERTEX | LNV_GPU_BUFFER_INDEX` 组合在同一缓冲上可能产生额外拷贝开销或返回 `LNV_ERR_UNSUPPORTED`（`LnvGpuTransient` 的多用途语义仍由后端内部保证）；WebGL 2.0 不在 1.0 范围。
- **B-09（采样器各向异性与设备异步恢复注释）**：
  - `LnvGpuSamplerDesc::max_anisotropy` 注释明确：设备不支持各向异性过滤（`LNV_GPU_FEATURE_ANISOTROPY` 为 0）或超过 `LnvGpuCaps::max_anisotropy` 时，后端静默钳位至 `LnvGpuCaps::max_anisotropy`（最低 `1`），不返回错误；
  - `lnv_gpu_device_recover` 注释明确：除 `LNV_ERR_DEVICE_LOST` 外，当底层平台采用异步恢复或驱动尚未重置完成时，允许返回既有错误码 `LNV_ERR_BUSY`，调用方可稍后重试（无需新增错误码）。

### 2.9 B-10：`SV_VertexID` / `SV_InstanceID` 跨后端语义实测与对齐

#### 锁定工具链实测结果（2026-12-14，实跑验证，非凭记忆）

已在仓库锁定的 `tools/shaderc/toolchain.json` 工具链二进制（**DXC `1.9.2609.5`** 与 **SPIRV-Cross `vulkan-sdk-1.4.363.0`**）上实际编译含 `SV_VertexID` 与 `SV_InstanceID` 的 HLSL 顶点着色器，观测结果如下：

1. **DXC `1.9.2609.5`**：
   - 原生支持 **`-fvk-support-nonzero-base-instance`**（生成 `SV_InstanceID = gl_InstanceIndex - gl_BaseInstance`）与 **`-fvk-support-nonzero-base-vertex`**（生成 `SV_VertexID = gl_VertexIndex - gl_BaseVertex`），两者均输出 SPIR-V 1.3 `OpCapability DrawParameters`；
   - 当前 `tools/shaderc/shaderc.py:87` 的 `DXC_ARGS` **未传**这两个参数，导致 SPIR-V 直接使用含偏移的 `VertexIndex` / `InstanceIndex`。
2. **SPIRV-Cross `vulkan-sdk-1.4.363.0`（MSL 2.1）**：
   - 当输入 SPIR-V 由 DXC 带上述两参数生成时，SPIRV-Cross 转为 `--msl --msl-version 20100` **自动**生成：
     - `uint gl_VertexIndex [[vertex_id]], uint gl_BaseVertex [[base_vertex]]` → `gl_VertexIndex - gl_BaseVertex`；
     - `uint gl_InstanceIndex [[instance_id]], uint gl_BaseInstance [[base_instance]]` → `gl_InstanceIndex - gl_BaseInstance`；
   - 无需额外的 SPIRV-Cross MSL 标志；MSL 2.1 原生支持 `[[base_vertex]]` 与 `[[base_instance]]`。
3. **Vulkan 后端必要前提**：
   - 经查 `src/gpu/vulkan/vulkan.c:2859-2925`，当前 Vulkan 设备创建**尚未**启用 `VkPhysicalDeviceShaderDrawParametersFeatures::shaderDrawParameters`（Vulkan 1.1 核心特性结构）。若启用上述 DXC 参数，**必须在 `T6-GPU-01` 的 Vulkan 后端中查询并启用 `shaderDrawParameters = VK_TRUE`**，否则 Vulkan 验证层会拒绝含 `OpCapability DrawParameters` 的着色器模块。
4. **GLES 300 实测关键发现（留供 `ADR-0020`）**：
   - 将含 `BaseInstance`/`BaseVertex` 的 SPIR-V 传给 `spirv-cross --es --version 300` 会直接报错：`BaseInstance/BaseVertex not supported in ES profile`；
   - 而当输入 SPIR-V 不带这两个参数时，`spirv-cross --es --version 300 --no-support-nonzero-baseinstance` 可正常生成 ESSL 300，且 GLES 3.0 核心的 `gl_InstanceID` 本身即从 `0` 开始（与 D3D 语义天然一致）。因此 `ADR-0020` 在 Phase 7 接入 GLSL ES 300 输出时，将为 GLES 单独保留一份不带 `-fvk-support-nonzero-base-*` 的中间 SPIR-V。

#### 落地步骤（严格“先实测，再改参”）

1. **第 1 步（实测基线）**：在 `T6-GPU-01` 中先新增跨后端测试 `gpu.<backend>.draw_system_ids`，在 D3D11（WARP）、Vulkan（lavapipe）、Metal（Paravirtual）上分别读回 `SV_VertexID` 与 `SV_InstanceID`，覆盖三组非零偏移：`first_vertex = 3`、`base_vertex = 4`、`first_instance = 5`，记录改动前的三后端实际输出；
2. **第 2 步（工具链与后端对齐）**：以实测确认为准，统一对齐 **D3D 语义**（`SV_VertexID` 在非索引绘制中从 `0` 开始不含 `first_vertex`，在索引绘制中等于原始索引值不含 `base_vertex`；`SV_InstanceID` 从 `0` 开始不含 `first_instance`）：
   - 在 `src/gpu/vulkan/vulkan.c` 启用 `shaderDrawParameters`（并验证 lavapipe 与 RTX 4070 支持）；
   - 在 `tools/shaderc/shaderc.py` 的 `DXC_ARGS` 加入 `-fvk-support-nonzero-base-instance` 与 `-fvk-support-nonzero-base-vertex`（仅对真正使用 `SV_VertexID`/`SV_InstanceID` 的着色器产生 `DrawParameters` 能力，重新生成内置着色器头）；
   - 重跑三后端 `gpu.<backend>.draw_system_ids` 确认全部逐像素一致；
3. **第 3 步（固定契约）**：将确认后的 `SV_VertexID` / `SV_InstanceID` 语义写入 `include/lunivect/gpu.h` 中 `lnv_gpu_cmd_draw` 与 `lnv_gpu_cmd_draw_indexed` 的公共注释。

---

## 3. 第二部分：Phase 6 3D 与计算 RHI 扩展设计

### 3.1 深度/模板格式、管线状态、附件、比较采样器与反向 Z

#### 新增深度/模板格式（纯增量追加至 `LnvGpuFormat`）

```c
#define LNV_GPU_FORMAT_D16_UNORM          16u /* 2 BPP depth-only; core on D3D11/D3D12/Vulkan/Metal/GLES3 */
#define LNV_GPU_FORMAT_D24_UNORM_S8_UINT  17u /* 4 BPP depth+stencil; NOT supported on Apple Silicon/Metal (query format_features!) */
#define LNV_GPU_FORMAT_D32_FLOAT          18u /* 4 BPP float depth (recommended for reverse-Z); core on all 5 backends */
#define LNV_GPU_FORMAT_D32_FLOAT_S8_UINT  19u /* 8 BPP logical float depth+stencil; core on all 5 backends */
```

要点：
- **Apple Silicon / Metal 无 `D24_UNORM_S8_UINT`**（Metal 仅有 `MTLPixelFormatDepth32Float_Stencil8`），调用方必须通过 B-01 `lnv_gpu_device_format_features` 检查支持情况，Render3D 优先选用 `D32_FLOAT` / `D32_FLOAT_S8_UINT`；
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
    float depth_bias;             /* constant depth bias units (shadow mapping) */
    float depth_bias_slope_scale; /* slope-scaled depth bias (shadow mapping) */
    float depth_bias_clamp;       /* 0 = unclamped (ignored on GLES 3.0 core) */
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
    bool depth_read_only;         /* read-only depth attachment (depth_write must be false) */
} LnvGpuDepthStencilAttachment;
```

管线、采样器与命令增补：
1. **`LnvGpuPipelineDesc`（已有 `uint32_t size`，尾部追加）**：追加 `const LnvGpuDepthStencilState *depth_stencil;`（`NULL` 或 `format == UNDEFINED` 表示无深度/模板；`LNV_DESC_HAS` 守卫）。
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

- Resolve 校验：当 `resolve_texture.id != 0` 时，需要 `LNV_GPU_FEATURE_MSAA_RESOLVE`、`texture` 的 `sample_count > 1`、`resolve_texture` 的 `sample_count == 1`、两者目标 mip 尺寸与格式完全一致、且 `resolve_texture` 具 `RENDER_TARGET` 用途（或交换链后备缓冲）。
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

### 3.4 `LnvGpuRenderPassDesc` 扩展

```c
typedef struct LnvGpuRenderPassDesc {
    uint32_t size;                                    /* = sizeof(LnvGpuRenderPassDesc); see OQ-2 */
    const LnvGpuColorAttachment *color;               /* may be NULL iff color_count == 0 && depth_stencil != NULL */
    uint32_t color_count;                             /* 0..LNV_GPU_MAX_COLOR_TARGETS */
    const LnvGpuDepthStencilAttachment *depth_stencil;/* NULL = no depth/stencil attachment */
} LnvGpuRenderPassDesc;

LNV_INLINE LnvGpuRenderPassDesc lnv_gpu_render_pass_desc_default(void)
{
    LnvGpuRenderPassDesc d;
    memset(&d, 0, sizeof(d));
    d.size = (uint32_t)sizeof(LnvGpuRenderPassDesc);
    return d;
}
```

（是否趁 1.0 前为 `LnvGpuRenderPassDesc` 加首字段 `uint32_t size` 见 §7 OQ-2。）

### 3.5 计算着色器、计算管线、`STORAGE` 资源与 `dispatch`

#### 句柄、阶段、绑定种类与上限

```c
typedef struct LnvGpuComputePipeline { uint64_t id; } LnvGpuComputePipeline;
#define LNV_HANDLE_TAG_GPU_COMPUTE_PIPELINE 0x26u /* GPU owns 0x20..0x2F (07-memory §1) */

#define LNV_GPU_STAGE_COMPUTE 0x4u

#define LNV_GPU_MAX_STORAGE_SLOTS 8u /* D3D11 FL 11_0 CS UAV registers u0..u7 */

/* LnvGpuBindingKind additions: */
#define LNV_GPU_BINDING_STORAGE_BUFFER_RO 7u /* read-only SRV (t#, shares MAX_TEXTURE_SLOTS); valid in VS/FS/CS */
#define LNV_GPU_BINDING_STORAGE_BUFFER_RW 8u /* read-write UAV (u#, < MAX_STORAGE_SLOTS); valid in CS */
#define LNV_GPU_BINDING_STORAGE_TEXTURE   9u /* read-write UAV (u#, < MAX_STORAGE_SLOTS); valid in CS */
```

设计要点（跨 5 后端关键考量）：
1. **区分 `STORAGE_BUFFER_RO` 与 `STORAGE_BUFFER_RW`**：
   - D3D11 FL 11_0 **不允许**在顶点着色器中绑定 UAV，但允许绑定只读 `t#` SRV；而 3D 渲染（GPU 骨骼蒙皮、批量实例矩阵、Forward+ 光源表）高频需要在顶点/片元阶段只读存储缓冲。拆分 `RO`（`t#`）与 `RW`（`u#`）可令 D3D11、D3D12、Vulkan、Metal 四后端 100% 原生支持；
   - `LNV_GPU_BINDING_STORAGE_BUFFER_RO` 在顶点阶段使用需设备具备 `LNV_GPU_FEATURE_VERTEX_STORAGE_BUFFERS`（D3D11/D3D12/Vulkan/Metal 恒为 1）。
2. **`LNV_GPU_BUFFER_STORAGE` 字节寻址与 D3D11 兼容性（详见 §7 OQ-3）**：
   - 激活已有标志 `LNV_GPU_BUFFER_STORAGE = 0x20u`（需 `LNV_GPU_FEATURE_STORAGE_BUFFERS`），要求 `byte_size` 为 4 的倍数，禁止与 `UNIFORM` 组合，**允许**与 `VERTEX | INDEX | INDIRECT | COPY_SRC | COPY_DST` 组合；
   - 推荐默认采用 **原始字节寻址缓冲**（HLSL `ByteAddressBuffer` / `RWByteAddressBuffer`，D3D11 对应 `D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS`），因为 D3D11 禁止 `RESOURCE_MISC_BUFFER_STRUCTURED` 与 `BIND_VERTEX_BUFFER`/`BIND_INDEX_BUFFER` 同用，而 `ALLOW_RAW_VIEWS` 可与顶点/索引/间接绘制缓冲自由组合且无需在创建缓冲时硬编码元素步长。
3. **`LNV_GPU_TEXTURE_STORAGE` 与 `LnvGpuBindGroupEntry` 扩展**：
   - 激活已有标志 `LNV_GPU_TEXTURE_STORAGE = 0x10u`（需 `LNV_GPU_FEATURE_STORAGE_TEXTURES` 且 `device_format_features` 含 `LNV_GPU_FORMAT_FEATURE_STORAGE`）；不支持 `sample_count > 1`；
   - 在 `LnvGpuBindGroupEntry` 末尾（1.0 前扩充，零初始化默认 0）追加：
     ```c
     uint32_t mip_level;    /* STORAGE_TEXTURE only: target mip level (0 for SAMPLED textures) */
     uint32_t array_layer;  /* STORAGE_TEXTURE only: 0 (reserved for single-slice view; 2D_ARRAY binds full array) */
     ```
   - `LnvGpuBindGroupEntry::offset` 用于 `STORAGE_BUFFER_*` 时须为 `LnvGpuCaps::storage_offset_alignment` 的倍数，`range` 为 4 的倍数（`0` 表示至缓冲末尾）。

#### 计算管线与计算通道 API

```c
typedef struct LnvGpuComputePipelineDesc {
    uint32_t size;                /* = sizeof(LnvGpuComputePipelineDesc) */
    LnvGpuShader compute_shader;  /* stage == LNV_GPU_STAGE_COMPUTE */
    const char *debug_name;
} LnvGpuComputePipelineDesc;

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
- 同一 `dispatch` 中同一资源禁止既作为 `STORAGE_*_RW` / `STORAGE_TEXTURE` 又作为只读输入（公共层校验拒绝并返回 `LNV_ERR_INVALID_ARGUMENT`）；
- 后端自动插入计算屏障：同一计算通道内连续 `dispatch` 之间以及计算通道与后续渲染通道/拷贝之间保证 UAV 写入对后续读取可见（D3D11 绑定 UAV 前清理冲突 SRV 并在 `end_compute_pass` 解绑全部 UAV；Vulkan 插入 `PIPELINE_STAGE_COMPUTE_SHADER_BIT` + `SHADER_WRITE` → 后续阶段屏障；Metal 依赖计算编码器边界与 `memoryBarrierWithScope`；D3D12 插入 `UAV` 与目标状态转换屏障）。

### 3.6 间接绘制（`INDIRECT`）与纹理间拷贝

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
 * Both regions must have equal width/height and compatible identical format and sample_count == 1 (see OQ-4).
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
  - 新增 `compute` 阶段：FXC `cs_5_0`、DXC `cs_6_0`、SPIRV-Cross `--stage comp`；
  - 支持反射 `TextureCube`、`TextureCubeArray`、`ByteAddressBuffer`（`STORAGE_BUFFER_RO`）、`RWByteAddressBuffer`（`STORAGE_BUFFER_RW`）、`RWTexture2D` / `RWTexture2DArray`（`STORAGE_TEXTURE`）；DXC 增加 `-fvk-u-shift 300 0`；
  - 按 B-10 实测结论更新 DXC 参数并扩展 `test_shaderc.py` 覆盖所有新绑定种类与计算着色器。

---

## 4. GLES 3.0 缺失能力降级矩阵（诚实上报，严禁伪装）

下表规定本 RFC 全部特性在 5 个后端上的能力上报与不支持时的公共层强制返回码：

| 能力 / 特性 | D3D11 | D3D12 | Vulkan 1.1+ | Metal 2.1+ | GLES 3.0 核心 | 对应能力查询 | 不支持时错误码 |
|---|---|---|---|---|---|---|---|
| 设备格式能力查询（B-01） | 全支持 | 全支持 | 全支持 | 全支持（无 D24S8） | 全支持（核心仅子集） | `lnv_gpu_device_format_features` | `LNV_ERR_UNSUPPORTED` |
| 独立混合 / 写掩码（B-04） | 1 | 1 | `independentBlend` | 1 | 0（ES 3.2/扩展 1） | `LNV_GPU_FEATURE_INDEPENDENT_BLEND` | `LNV_ERR_UNSUPPORTED` |
| `base_vertex != 0`（B-06） | 1 | 1 | 1 | 1 | 0（ES 3.2/扩展 1） | `LNV_GPU_FEATURE_DRAW_BASE_VERTEX` | `LNV_ERR_UNSUPPORTED` |
| 各向异性过滤（B-09） | 1（16） | 1（16） | `samplerAnisotropy` | 1（16） | 0（`EXT` 扩展 1） | `LNV_GPU_FEATURE_ANISOTROPY` + `max_anisotropy` | 静默钳位至上限（不报错） |
| 深度 `[0,1]` / 反向 Z | 1 | 1 | 1 | 1 | 0（`EXT_clip_control` 1） | `LNV_GPU_FEATURE_DEPTH_CLIP_ZERO_TO_ONE` | 上层按能力位退回常规 Z |
| 深度/模板（`D16`/`D32F`/`D32FS8`） | 1 | 1 | 1 | 1 | 1（核心） | `FORMAT_FEATURE_DEPTH_STENCIL` | `LNV_ERR_UNSUPPORTED` |
| `D24_UNORM_S8_UINT` | 1 | 1 | 视硬件 | **0** | 1（核心） | `FORMAT_FEATURE_DEPTH_STENCIL` | `LNV_ERR_UNSUPPORTED` |
| MSAA + Resolve | 1（≥4x） | 1（≥4x） | 1（≥4x） | 1（≥4x） | 1（≥4x） | `max_msaa_samples` + `MSAA_RESOLVE` + `FORMAT_FEATURE_MSAA` | `LNV_ERR_UNSUPPORTED` |
| `CUBE` 立方体贴图 | 1 | 1 | 1 | 1 | 1（核心） | 恒支持 | — |
| `CUBE_ARRAY` | 1 | 1 | `imageCubeArray` | 1 | 0（ES 3.2/扩展 1） | `LNV_GPU_FEATURE_TEXTURE_CUBE_ARRAY` | `LNV_ERR_UNSUPPORTED` |
| `2D_ARRAY` 渲染目标 | 1 | 1 | 1 | 1 | 1（核心） | `LNV_GPU_FEATURE_TEXTURE_2D_ARRAY_RENDER_TARGET` | `LNV_ERR_UNSUPPORTED` |
| 计算着色器与计算通道 | 1 | 1 | 1 | 1 | **0**（ES 3.1+） | `LNV_GPU_FEATURE_COMPUTE` | `LNV_ERR_UNSUPPORTED` |
| `STORAGE` 缓冲 / 纹理 | 1 | 1 | 1 | 1 | **0**（ES 3.1+） | `STORAGE_BUFFERS` / `STORAGE_TEXTURES` | `LNV_ERR_UNSUPPORTED` |
| 顶点阶段只读存储缓冲 | 1 | 1 | 1 | 1 | **0** | `LNV_GPU_FEATURE_VERTEX_STORAGE_BUFFERS` | `LNV_ERR_UNSUPPORTED` |
| `INDIRECT` 绘制 / 分派 | 1 | 1 | 1 | 1 | **0**（ES 3.1+） | `LNV_GPU_FEATURE_INDIRECT_DRAW` | `LNV_ERR_UNSUPPORTED` |
| UBO 大小 / 槽位上限（B-05） | 64 KiB / 14 | 64 KiB / 14 | ≥ 64 KiB / 14 | 64 KiB / 14 | ≥ 16 KiB / 12 | `max_uniform_block_size` / `max_uniform_blocks_per_stage` | `LNV_ERR_LIMIT_EXCEEDED` |

---

## 5. ABI 基线更新方式（依据 `DECISIONS.md` 2026-12-14 第（5）条）

1.0 发布已顺延至 Phase 5–7 完成后的 Phase R，允许在 1.0 冻结前经已接受 RFC 调整 `gpu.h` / `core/native.h` 并在**同一实现 PR（`T6-GPU-01`）**中同步刷新全部 ABI 门禁基线。`T6-GPU-01` 必须按以下顺序在同一 PR 内完成并提交：

1. **公共头文件与规范同步**：
   - 更新 `include/lunivect/gpu.h` 与 `include/lunivect/core/native.h`（所有新增公共函数带完整 `@thread`、`@ownership`、`@return`、`@stability stable` 注释）；
   - 更新 `docs/architecture/07-memory-and-lifetime.md` §1（在 GPU `0x20..0x2F` 段登记 `LNV_HANDLE_TAG_GPU_COMPUTE_PIPELINE = 0x26u`）；
   - 更新 `docs/rfc/0021-host-interface-evolution-and-abi.md` §4.2 / §5（将 `LnvGpuCaps` 从第 ③ 类迁至第 ② 类，注明依据本 RFC 与 `DECISIONS.md` 2026-12-14）。
2. **元数据与文档生成**：
   - 运行 `tools/metagen` 刷新 `schemas/api.schema.json`、`docs/api/reference/`、`SKILL.md` / `llms.txt` / `llms-full.txt`。
3. **ABI 基线快照刷新**：
   - 运行 `python tools/checks/check_abi.py --export-baseline` 更新 `specs/abi-1.0.json`；
   - PR 描述中**必须逐项核对 `git diff specs/abi-1.0.json`**：仅允许移除 B-03 的 6 个 `*_COUNT` 宏、以及新增本 RFC 声明的函数与常量，禁止出现任何计划外的删减或已有函数改签。
4. **C17 / C++17 布局锁更新（`tests/abi/test_abi_layout.c`）**：
   - 更新 `LnvGpuCaps`（新增首字段 `size` 及全部新字段 `offsetof`、`_Static_assert(LNV_GPU_CAPS_SIZE_1_0 <= sizeof(LnvGpuCaps))` 与 1.0 基线等式断言）；
   - 更新 `LnvGpuColorAttachment`、`LnvGpuRenderPassDesc`、`LnvGpuBindGroupEntry`；
   - 新增 `LnvGpuComputePipeline` 句柄锁、`LnvGpuStencilFaceState`、`LnvGpuDepthStencilState`、`LnvGpuDepthStencilAttachment`、`LnvGpuDrawIndirectArgs`、`LnvGpuDrawIndexedIndirectArgs`、`LnvGpuDispatchIndirectArgs` 的大小、对齐与成员偏移断言（在 Windows MSVC/clang-cl、Linux GCC/Clang、macOS Clang 的 C17 与 C++17 模式下全部一致）。
5. **静态守卫与迁移文档**：
   - 在 `tools/checks/check_repo.py` 规则 11 中登记 `LNV_GPU_CAPS_SIZE_1_0`（防止在源码中直接将外部 `caps->size` 与 `sizeof(LnvGpuCaps)` 硬比较）；
   - 更新 `docs/migration/0.x-to-1.0.md`：记录 `LnvGpuCaps` 必须先用 `lnv_gpu_caps_init()` 或 `.size = sizeof(LnvGpuCaps)` 初始化、`LnvGpuSwapchainDesc::format = 0` 新语义、6 个 `*_COUNT` 宏移除及 `LnvGpuRenderPassDesc` 变化；
   - 确认 `python tools/checks/check_abi.py --check` 与 `python tools/checks/check_repo.py` 全绿。

---

## 6. 测试计划（在 `T6-GPU-01` 实现 PR 中全部落地）

所有测试必须在 **D3D11（Windows WARP）+ Vulkan（Linux/Windows lavapipe + 验证层含同步验证）+ Metal（macOS Paravirtual + `MTL_DEBUG_LAYER=1`）+ 公共层 CPU 测试后端** 上运行并通过，验证层/调试层零错误零警告。

### 6.1 B-01 至 B-10 专项测试

| 编号 | 测试名（拟） | 覆盖要点 |
|---|---|---|
| **B-01** | `gpu.<be>.format_features`、`gpu.common.format_features_gate` | 核对三后端全部 19 种格式的特征位与真实创建/渲染结果一致（特别确认 Metal 对 `D24_UNORM_S8_UINT` 返回 0）；测试后端模拟不支持某格式用途时返回 `LNV_ERR_UNSUPPORTED`；TSan 下多线程并发调用 `lnv_gpu_device_format_features` 无数据竞争 |
| **B-02** | `gpu.<be>.swapchain_format`、`app.swapchain_rgba8_only` | `format = 0` 创建交换链后 `lnv_gpu_swapchain_format` 返回有效非 0 格式；测试后端模拟仅支持 `RGBA8_UNORM` 时，App + Render2D 正常出图且不依赖 `BGRA8_UNORM` |
| **B-03** | `abi.layout_c` / `abi.layout_cpp` | 验证 6 个 `*_COUNT` 宏在 C17/C++17 公共头中已不可见，内部构建正常 |
| **B-04** | `gpu.common.independent_blend_gate` | 测试后端关 `INDEPENDENT_BLEND`：多目标同混合/写掩码成功，异混合或异写掩码返回 `LNV_ERR_UNSUPPORTED` |
| **B-05** | `gpu.common.gles3_min_limits`、`render2d.clip_table_16k` | 测试后端模拟 GLES 3.0 最低上限（`max_uniform_block_size = 16384`、`max_uniform_blocks_per_stage = 12`、`max_sampled_textures_per_stage = 16`）：验证 Render2D（含 > 250 个解析裁剪跨分块场景）、YUV、Custom 着色器管线均创建成功且渲染像素正确；超限着色器返回 `LNV_ERR_LIMIT_EXCEEDED` |
| **B-06** | `gpu.common.base_vertex_gate` | 测试后端关 `DRAW_BASE_VERTEX`：`base_vertex == 0` 正常，`base_vertex != 0` 置命令缓冲错 `LNV_ERR_UNSUPPORTED` |
| **B-07** | `gpu.common.caps_size_compat` | **（必测）**：① 传入旧的较小 `size`（例如仅覆盖到 `shared_system_memory` 或 `features` 之前），前后放哨兵字节，证实库只写入 `min(caller_size, sizeof(LnvGpuCaps))` 字节、尾部哨兵零破坏且写回实际 `size`；② 传入更大 `size`（`sizeof + 32`）且预填 `0xAA`，证实尾部被清零且 `size` 写回 `sizeof(LnvGpuCaps)`；③ 传入 `size == 0`（Release 路径或测试钩子）不越界写入 |
| **B-09** | `gpu.common.aniso_clamp_and_recover_busy` | 模拟 `max_anisotropy == 1` 设备传 `max_anisotropy = 16` 静默成功；模拟 `device_recover` 首次返回 `LNV_ERR_BUSY` 后重试返回 `LNV_OK` |
| **B-10** | `gpu.<be>.draw_system_ids` | **先实测再对齐**：在 D3D11/Vulkan/Metal 上用着色器输出 `(SV_VertexID, SV_InstanceID)` 到回读纹理，分别测试 `first_vertex = 3`、`base_vertex = 4`、`first_instance = 5` 三种情况；对齐 `shaderc` 与 Vulkan `shaderDrawParameters` 后三后端逐像素一致 |

### 6.2 Phase 6 3D 与计算 RHI 扩展测试

1. **深度、反向 Z、模板、阴影仅深度通道与比较采样器（`gpu.<be>.depth_stencil`）**：
   - 常规 Z（`clear = 1.0`, `LESS`）与**反向 Z**（`clear = 0.0`, `GREATER_EQUAL`）重叠两三角形遮挡像素精确断言；
   - 模板写入（`REPLACE`）+ `cmd_set_stencil_reference` 掩码筛选像素断言；
   - 仅深度通道（`color_count == 0`, `fragment_shader == {0}`）+ `depth_bias` 渲染到 `D32_FLOAT` 阴影纹理，下一通道用 `LnvGpuSamplerDesc::compare = LNV_GPU_COMPARE_LESS_EQUAL`（及反向 Z `GREATER_EQUAL`）做 PCF 采样并验证阴影区域与受光区域像素；
   - `depth_read_only = true` 配合 `depth_write = true` 校验返回 `LNV_ERR_INVALID_ARGUMENT`。
2. **MSAA + Resolve（`gpu.<be>.msaa_resolve`）**：
   - 4x MSAA 渲染斜边高对比度三角形，经 `resolve_texture` 解析到 1x 纹理并回读，断言斜边像素出现非 0/255 的抗锯齿中间灰度值（证明真实 MSAA 生效，而非 1x 伪造）；
   - 负面校验：sample_count 不匹配、非 2 的幂、超 `max_msaa_samples`、MSAA + `mip_levels > 1` / `STORAGE` / `2D_ARRAY` 全部返回 `LNV_ERR_INVALID_ARGUMENT` 或 `LNV_ERR_UNSUPPORTED`。
3. **立方体贴图与 `2D_ARRAY` 渲染目标（`gpu.<be>.cube_and_array_rt`）**：
   - 渲染 4 种不同颜色到 4 层 `2D_ARRAY` 的第 0..3 层，下一通道采样验证每层独立无串扰；
   - 渲染 6 种不同颜色到 `CUBE` 的 6 个面（`+X..-Z`），下一通道按 6 个主轴方向向量采样，验证三后端面序完全一致；
   - `CUBE_ARRAY`（2 个立方体 = 12 层）渲染与采样测试（支持 `TEXTURE_CUBE_ARRAY` 的设备上）；
   - 非正方形 `CUBE` 或 `array_layers % 6 != 0` 返回 `LNV_ERR_INVALID_ARGUMENT`。
4. **计算着色器、存储资源与间接绘制（`gpu.<be>.compute_and_indirect`）**：
   - 计算着色器从 `STORAGE_BUFFER_RO` 读输入，写入 `STORAGE_BUFFER_RW` 与 `STORAGE_TEXTURE`（含非 0 `mip_level`），随后渲染通道直接采样该存储纹理并以存储缓冲作顶点/只读缓冲读取（验证计算→图形自动屏障，Vulkan 同步验证层零警告）；
   - 端到端 GPU-driven 链路：计算着色器向 `LNV_GPU_BUFFER_STORAGE | LNV_GPU_BUFFER_INDIRECT` 写入 `LnvGpuDrawIndirectArgs` 与 `LnvGpuDrawIndexedIndirectArgs`，渲染通道立即调用 `cmd_draw_indirect` / `cmd_draw_indexed_indirect` 并回读验证渲染出的三角形像素；另测 `cmd_dispatch_indirect`；
   - 负面校验：测试后端关闭 `COMPUTE` / `STORAGE_BUFFERS` / `STORAGE_TEXTURES` / `INDIRECT_DRAW` / `VERTEX_STORAGE_BUFFERS` 时，所有对应创建与录制调用返回 `LNV_ERR_UNSUPPORTED`；同资源既只读又读写绑定返回 `LNV_ERR_INVALID_ARGUMENT`。
5. **纹理间拷贝、设备丢失恢复、稳态零分配与 `shaderc` 自测**：
   - `cmd_copy_texture` 跨 mip/layer 复制回读验证；
   - 含深度纹理、MSAA 纹理、立方体贴图、存储缓冲/纹理与计算管线的设备模拟丢失恢复测试（D3D11/Vulkan），句柄保持有效且零泄漏；
   - 稳态 3D 帧（含计算通道 + 深度/MSAA 渲染通道）计数分配器验证 0 次堆分配；
   - `tools/shaderc/test_shaderc.py` 新增计算着色器、`TextureCube`/`TextureCubeArray`、`ByteAddressBuffer`/`RWByteAddressBuffer`/`RWTexture2D` 与 B-10 参数反射单元测试。

---

## 7. 待架构师定案的未决问题（OQ-1 至 OQ-4）

1. **OQ-1：`lnv_gpu_device_caps` 遇到 `out_caps->size < sizeof(uint32_t)` 或 `out_caps->size > sizeof(LnvGpuCaps)` 的行为**
   - **方案 A（推荐）**：`size < sizeof(uint32_t)` 时 Debug 触发 `LNV_ASSERT`、Release 静默无操作不越界写；`size > sizeof(LnvGpuCaps)` 时拷贝 `sizeof(LnvGpuCaps)` 字节、将尾部 `[sizeof(LnvGpuCaps), caller_size)` 清零，并写回 `out_caps->size = sizeof(LnvGpuCaps)`（防止新程序未零初始化栈变量时读到垃圾，且能通过 `out_caps->size` 判断运行库版本）。
   - **方案 B**：`size > sizeof(LnvGpuCaps)` 时不触碰尾部字节，仅拷贝前 `sizeof(LnvGpuCaps)` 字节并写回 `out_caps->size = sizeof(LnvGpuCaps)`。
2. **OQ-2：`LnvGpuRenderPassDesc` 是否趁 1.0 前补首字段 `uint32_t size`**
   - **方案 A（推荐）**：趁 1.0 未冻结补首字段 `uint32_t size`（升级为 `RFC-0021` 第 ① 类输入结构，附 `lnv_gpu_render_pass_desc_default()`，与 `LnvGpuPipelineDesc`/`LnvGpuTextureDesc` 风格一致，并同步修订全仓约 30 处调用点与 `RFC-0021` §4.2）；1.x 若追加遮挡查询或调试标记无需另造 `_ex`。
   - **方案 B**：保持无 `size` 第 ③ 类固定布局，仅末尾追加 `const LnvGpuDepthStencilAttachment *depth_stencil`，减少既有调用点改动（零初始化自动兼容）。
3. **OQ-3：`LNV_GPU_BUFFER_STORAGE` 缓冲在 D3D11 上的原始缓冲 vs 结构化缓冲策略**
   - **方案 A（推荐）**：1.0 统一采用原始字节寻址缓冲（HLSL `ByteAddressBuffer` / `RWByteAddressBuffer`，D3D11 使用 `D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS`），无须在 `LnvGpuBufferDesc` 中增设 `structure_stride`，且在 D3D11 上可与 `VERTEX | INDEX | INDIRECT` 任意组合。
   - **方案 B**：在 `LnvGpuBufferDesc` 末尾追加可选 `uint32_t structure_stride`（`0` = 原始字节缓冲，`> 0` = 结构化缓冲 `StructuredBuffer<T>`），并在 D3D11 后端拒绝 `structure_stride > 0` 与 `VERTEX | INDEX` 组合（返回 `LNV_ERR_UNSUPPORTED`）。
4. **OQ-4：是否在本 RFC 一并加入 `lnv_gpu_cmd_copy_texture`**
   - **方案 A（推荐）**：一并加入（4 个后端全原生支持、公共层校验极简，直接服务 Render3D 离屏纹理拷贝、Mip/IBL 搬运与 `Viewport3D`）。
   - **方案 B**：推迟到 Render3D 实现确认需要时再另提小 RFC。
