# Rendering 04 · GPU API 后端适配审查：D3D12 与 OpenGL ES 3.0（含 WebGL 2.0 差异）

> 状态：**审查报告（T4S-GPU-01，2026-12-14）** · 作者：Neon · 审定：待 Claude 审查
> 目的：在 Lunivect 1.0 冻结 `include/lunivect/gpu.h`（`@stability stable`，依据 `specs/1.0-stable-scope.md` 与 `RFC-0021`）之前，逐项核查现有 GPU API 的全部语义能否在未来新增的 **Direct3D 12** 与 **OpenGL ES 3.0**（以及 **WebGL 2.0**）后端上实现，识别必须在 1.0 冻结前消除的 ABI/语义阻塞项。
> 边界：本报告**不修改** `gpu.h` 或任何源码；结论中的最小改动建议待首席架构师批准后，另开 RFC 修订与实现 PR。

---

## 1. 审查范围与分类标准

### 1.1 审查对象

1. **公共 GPU API**：`include/lunivect/gpu.h`（全部 856 行：上限常量、枚举、位标志、全部结构体字段、61 个 `LNV_API` 函数及其注释中声明的契约）与 `include/lunivect/core/native.h`（`LnvNativeSurface`）。
2. **既有后端嵌入头与公共层校验**：`include/lunivect/gpu_d3d11.h`、`include/lunivect/gpu_vulkan.h`、`include/lunivect/gpu_metal.h`、`src/gpu/common/{format,device,resources,commands,swapchain,recovery}.c` 与 `specs/abi-1.0.json`。
3. **上层模块隐含假设**：`src/render2d/`（含 `render2d.hlsl`、`render2d_yuv.hlsl`、`include/lunivect/shaders/render2d_custom.hlsli`）、`src/text/`、`src/media/media_player.c`、`src/ui/widgets/widget_video_view.c`、`src/app/app.c`、`src/game2d/` 与 `tools/shaderc/shaderc.py`。
4. **架构约束**：`docs/architecture/00-requirements-review.md`（R-13、R-22）、`docs/rendering/01-rhi.md`、`docs/rendering/03-renderer3d-scene3d.md`、`docs/rfc/0021-host-interface-evolution-and-abi.md`。

### 1.2 分类定义

每一项分别对 **D3D12** 与 **GLES 3.0**（并单独注明 **WebGL 2.0** 差异）归类为以下四档之一：

| 分类 | 含义 |
|---|---|
| **直接实现** | 目标后端原生提供等价语义，可直接映射。 |
| **后端内部模拟** | 目标后端核心无直接等价原语，但后端可在不改公共语义的前提下内部模拟；注明实现方式与成本。 |
| **需要能力位** | 目标后端仅在部分硬件/扩展或更高版本（如 GLES 3.2）支持；需通过已有或新增能力位向调用方报告，并在不支持时定义明确的降级或错误返回。 |
| **阻塞** | 现有 `gpu.h` 语义、静态约定或 1.0 ABI 冻结约束与目标后端冲突，1.0 冻结后若不破坏 ABI 将无法合理实现；**必须在 1.0 冻结前调整**。 |

---

## 2. `include/lunivect/gpu.h` 逐项适配矩阵

### 2.1 上限常量与枚举

| API 项（`gpu.h` 行号） | 现有契约 | D3D12 | GLES 3.0 | WebGL 2.0 差异与说明 |
|---|---|---|---|---|
| `LNV_GPU_MAX_FRAMES_IN_FLIGHT = 3u` (`:54`) | 1..3 帧在途 | 直接实现 | 直接实现 | GLES 3.0 / WebGL 2 用每帧 `GLsync` 环形槽追踪；WebGL 2 注意主线程不可同步死等（§3.6）。 |
| `LNV_GPU_MAX_COLOR_TARGETS = 4u` (`:56`) | 每通道 1..4 颜色附件 | 直接实现（上限 8） | 直接实现（`GL_MAX_DRAW_BUFFERS` / `GL_MAX_COLOR_ATTACHMENTS` ≥ 4，[ES 3.0.6 Table 6.28][es30-spec]） | 同 GLES 3.0。 |
| `LNV_GPU_MAX_VERTEX_BUFFERS = 4u` (`:57`) | 0..3 顶点缓冲槽 | 直接实现（IA 16 槽） | 直接实现（VAO 最多 16 属性，可映射 4 逻辑槽） | 同 GLES 3.0。 |
| `LNV_GPU_MAX_VERTEX_ATTRIBUTES = 8u` (`:58`) | 最多 8 属性，location 0..15（`resources.c:893`） | 直接实现（上限 32） | 直接实现（`GL_MAX_VERTEX_ATTRIBS` ≥ 16，[ES 3.0.6 Table 6.31][es30-spec]） | 同 GLES 3.0。 |
| `LNV_GPU_MAX_UNIFORM_SIZE = 65536u` (`:62`) | 单个 uniform 范围最大 64 KiB | 直接实现（CBV 64 KiB = 4096 float4） | **阻塞（B-05）** / 需要能力位：`GL_MAX_UNIFORM_BLOCK_SIZE` 最低仅 **16384 B（16 KiB）**（[ES 3.0.6 Table 6.33][es30-spec]） | 同 GLES 3.0；需允许驱动上报实际上限或规定最低硬件基线（§3.5）。 |
| `LNV_GPU_MAX_BIND_GROUPS = 4u`、`MAX_BINDINGS_PER_GROUP = 16u` (`:60-61`) | 4 组 × 16 绑定 | 直接实现（根签名 64 DWORD 足够） | 后端内部模拟（按 `LnvGpuBindingDecl::slot` 展平到 GL 绑定点） | 同 GLES 3.0。 |
| `LNV_GPU_MAX_UNIFORM_SLOTS = 14u`、`MAX_TEXTURE_SLOTS = 64u`、`MAX_SAMPLER_SLOTS = 16u` (`:525-527`) | 每阶段寄存器号上限（`resources.c:719-722` 校验） | 直接实现（Resource Binding Tier 1：14 CBV / 128 SRV / 16 Sampler，[Hardware Tiers][ms-tiers]） | **阻塞（B-05）** / 需要能力位：核心最低保证仅每阶段 12 UBO（`GL_MAX_VERTEX/FRAGMENT_UNIFORM_BLOCKS` ≥ 12）、16 纹理单元（`GL_MAX_TEXTURE_IMAGE_UNITS` ≥ 16）、合并 32（[ES 3.0.6 Table 6.31–6.33][es30-spec]） | 同 GLES 3.0，且合并采样器消耗组合数（§3.5）。 |
| `LNV_GPU_COPY_PITCH_ALIGNMENT = 256u`、`COPY_OFFSET_ALIGNMENT = 512u` (`:65-66`) | 纹理拷贝行距 256 B、偏移 512 B | 直接实现（精确匹配 `D3D12_TEXTURE_DATA_PITCH_ALIGNMENT = 256`、`PLACEMENT_ALIGNMENT = 512`，[D3D12 Constants][ms-const]） | 直接实现（GL PBO 仅要求 1–8 B 对齐，256/512 为更严格超集） | 同 GLES 3.0。 |
| `LnvGpuBackend` (`:71-77`) | `AUTO=0`、`D3D11=1`、`VULKAN=2`、`METAL=3`、`D3D12=4`、`CUSTOM=100` | 直接实现（已预留 `D3D12=4`） | **需要新增枚举值**（`GLES3 = 5u`，纯增量、不破 ABI，因无 `LNV_GPU_BACKEND_COUNT`） | 可与 `GLES3` 共用或另增枚举值。 |
| `LnvGpuFormat` (`:79-96`) 与 `LNV_GPU_FORMAT_COUNT = 16u` | 15 种颜色格式 + `LNV_GPU_FORMAT_COUNT` 锁在 `abi-1.0.json` | 全部 15 种格式直接实现（FL 11.0+ 全部支持，[FL 11.0 Format Support][ms-fl11-fmt]）；但 **`LNV_GPU_FORMAT_COUNT` 阻塞 3D 深度/模板格式增量（B-03）** | **阻塞（B-01、B-03）**：4 种格式不在核心表、6 种浮点格式核心不可渲染（详见 §3.2）；`COUNT` 锁死阻碍增量 | 与 GLES 3.0 一致（§3.2）。 |
| `LnvGpuFormatInfo` 与 `lnv_gpu_format_info` (`:100-111`) | 设备无关静态表，全局声明 `renderable`/`blendable`/`filterable` | 直接实现（FL 11.0+ 与静态表一致） | **阻塞（B-01）**：设备/扩展差异无法通过无 `device` 参数的静态表表达 | 同 GLES 3.0（§3.2）。 |
| `LnvGpuShaderFormat` (`:115-122`) 与 `LNV_GPU_SHADER_FORMAT_COUNT = 6u` | `DXBC`/`SPIRV`/`MSL`/`DXIL=4`/`METALLIB` + `COUNT=6u` 锁在 `abi-1.0.json` | 直接实现（已预留 `LNV_GPU_SHADER_DXIL = 4u`，`resources.c:651` 已校验 `"DXBC"` 容器头） | **阻塞（B-03）**：缺 `GLSL_ES3` 枚举值，且 `LNV_GPU_SHADER_FORMAT_COUNT = 6u` 已被 `abi-1.0.json` 冻结、并被 `device.c:579` 用作上界 | 同 GLES 3.0。 |
| `LnvGpuPresentMode` (`:124-128`) 与 `LNV_GPU_PRESENT_MODE_COUNT = 3u` | `FIFO=0`、`MAILBOX=1`、`IMMEDIATE=2` | 直接实现（Flip Model + `ALLOW_TEARING`，§3.8） | `FIFO`/`IMMEDIATE` 直接实现（`eglSwapInterval(dpy, 1 / 0)`）；`MAILBOX` 通过 `caps.present_modes` 报不支持 | WebGL 2 由浏览器合成器控制呈现节奏，仅能通过 `caps.present_modes` 报告 `FIFO`（受浏览器帧同步约束）。 |
| `LnvNativeSurfaceKind` (`core/native.h:18-27`) 与 `KIND_COUNT = 8u` | Win32 / Cocoa / UIKit / Android / Wayland / Xlib / XCB | 直接实现（`WIN32`） | 直接实现（`ANDROID`、`WAYLAND`（内部 `wl_egl_window`）、`XLIB`、`WIN32`（ANGLE/WGL）） | WebGL 2 缺 Web Canvas 种类；受 `LNV_NATIVE_SURFACE_KIND_COUNT = 8u` 冻结影响（归入 B-03）。 |

### 2.2 设备、能力、帧生命周期与恢复

| API 项（`gpu.h` 行号） | 现有契约 | D3D12 | GLES 3.0 | WebGL 2.0 差异与说明 |
|---|---|---|---|---|
| `LnvGpuDeviceDesc` (`:137-143`) & `LNV_GPU_DEVICE_*` (`:132-135`) | `DEBUG` / `PREFER_LOW_POWER` / `REQUIRE_HARDWARE` / `SOFTWARE`、`frames_in_flight`、`upload_ring_size` | 直接实现（`D3D12GetDebugInterface`、DXGI 适配器首选项 + WARP 软件适配器） | `DEBUG` 靠 `GL_KHR_debug` / `EGL_CONTEXT_OPENGL_DEBUG`；`PREFER_LOW_POWER`/`SOFTWARE` 在 EGL 上无统一标准，依赖平台/驱动或软件渲染器（SwiftShader/Mesa llvmpipe） | WebGL 2 创建属性支持 `powerPreference: "low-power" | "high-performance"` 与 `failIfMajorPerformanceCaveat`（近似映射 `REQUIRE_HARDWARE`）。 |
| `LnvGpuCaps` (`:156-180`) & `lnv_gpu_device_caps` (`:200`) | 固定布局无 `size`（`RFC-0021` 第 ③ 类）；`uniform_offset_alignment <= 256`；`timestamp_queries` 等布尔能力 | 直接实现（`uniform_offset_alignment = 256`、`max_texture_2d = 16384`、`max_texture_array_layers = 2048`） | **阻塞（B-07）**：无法在 1.0 冻结后向 `LnvGpuCaps` 追加 GLES 3.0 必需的新能力位与上限字段；`uniform_offset_alignment <= 256` 在 ES 3.0.6+ 已由规范封顶（§3.5） | 同 GLES 3.0；WebGL 2 另规定 `UNIFORM_BUFFER_OFFSET_ALIGNMENT` 为 4 的倍数。 |
| `lnv_gpu_device_create` / `_destroy` / `_backend` / `_context` / `_is_lost` / `_generation` (`:191-214`) | `[owner-thread]` | 直接实现 | 直接实现（上下文在属主线程 `MakeCurrent`，§3.3） | 同 GLES 3.0（单线程事件循环即属主线程）。 |
| `lnv_gpu_device_recover` / `lnv_gpu_device_lost` / `lnv_gpu_device_simulate_loss` (`:222-254`) | 丢失后释放全部原生对象并同步重建（`RFC-0001`） | 直接实现（`GetDeviceRemovedReason` 检测后重建设备与对象） | 直接实现（检测 `EGL_CONTEXT_LOST` / `glGetGraphicsResetStatus` 后重建 EGLContext 与对象，§3.7） | **差异**：WebGL 2 上下文恢复是异步浏览器事件（`webglcontextrestored`），恢复前 `recover` 只能返回 `LNV_ERR_BUSY`（§3.7）。 |
| `lnv_gpu_begin_frame` / `end_frame` / `current_frame` / `completed_frame` / `frame_completed` / `wait_idle` (`:262-298`) | 帧槽节流、完成帧号查询、宿主回报完成 | 直接实现（每帧单调 `ID3D12Fence` 信号与 `GetCompletedValue` / `SetEventOnCompletion`） | 直接实现（每帧 `glFenceSync` + `glFlush` + `glClientWaitSync`，§3.6） | WebGL 2 禁止在主线程长时间同步等待 `glClientWaitSync`（§3.6）。 |
| `lnv_gpu_set_timing` / `lnv_gpu_frame_timing` / `cmd_begin_timing` / `cmd_end_timing` (`:812-852`) | 需 `caps.timestamp_queries == true`；否则 `set_timing(true)` 返回 `UNSUPPORTED` | 直接实现（`D3D12_QUERY_HEAP_TYPE_TIMESTAMP` + `GetTimestampFrequency`，[D3D12 Timing][ms-timing]） | **需要能力位（已有 `timestamp_queries`）**：依赖 [`GL_EXT_disjoint_timer_query`][ext-timer]，无扩展时 `timestamp_queries = false` | 依赖 [`EXT_disjoint_timer_query_webgl2`][webgl-timer]，隐私受限浏览器常禁用，同样置 `timestamp_queries = false`。 |

### 2.3 资源（缓冲、纹理、采样器、着色器、管线）

| API 项（`gpu.h` 行号） | 现有契约 | D3D12 | GLES 3.0 | WebGL 2.0 差异与说明 |
|---|---|---|---|---|
| `LnvGpuBufferDesc` / `buffer_create` / `_destroy` / `_update` / `_desc` (`:331-370`) | 4 B 倍数（`UNIFORM` 16 B 倍数），`UNIFORM` 不可与 `VERTEX`/`INDEX` 混用；`VERTEX\|INDEX` 允许 | 直接实现（`UNIFORM` 底层资源向上补齐至 256 B；`buffer_update` 经公共层上传缓冲 `CopyBufferRegion`） | 直接实现（`glBufferData` / `glCopyBufferSubData`） | **差异（B-08）**：WebGL 2 §5.1 禁止同一缓冲既绑 `ELEMENT_ARRAY_BUFFER` 又绑其他目标，对 `VERTEX\|INDEX` 需后端内部双缓冲影子模拟或明确限制。 |
| `LnvGpuTransient` / `lnv_gpu_frame_alloc` (`:300-314`) | 同一句柄可作 `VERTEX`/`INDEX`/`UNIFORM`/`COPY_SRC`，`align` 为 ≤ 256 的 2 的幂 | 直接实现（`D3D12_HEAP_TYPE_UPLOAD` 持久映射，单块支持全部只读/复制源用途） | 后端内部模拟（CPU 影子缓冲 + `upload_flush` 用 `glBufferSubData`/`glMapBufferRange(GL_MAP_UNSYNCHRONIZED_BIT)` 上传，或持久映射需 [`GL_EXT_buffer_storage`][ext-buf-storage]） | **后端内部模拟**：WebGL 2 无 `glMapBufferRange` 且禁止 `ELEMENT_ARRAY_BUFFER` 混绑，按现有 D3D11 方式以 CPU 影子缓冲在 `execute` 前拆分为独立 GL 缓冲上传。 |
| `LNV_GPU_MEMORY_READBACK` / `lnv_gpu_buffer_read` (`:329, 361-368`) | 写入帧完成后方可读，否则公共层返回 `LNV_ERR_BUSY` | 直接实现（`D3D12_HEAP_TYPE_READBACK` + `Map`/`memcpy`/`Unmap`） | 直接实现（`GL_PIXEL_PACK_BUFFER` / `glMapBufferRange(GL_MAP_READ_BIT)`） | 后端内部模拟：WebGL 2 无 `glMapBufferRange`，改用 `glGetBufferSubData`。 |
| `LnvGpuTextureDesc` / `texture_create` / `_destroy` / `_update` / `_desc` (`:385-430`) | `2D` 与 `2D_ARRAY`、mip、4 项 usage；`RENDER_TARGET` 依赖 `format_info->renderable` | 直接实现（`CreateCommittedResource` + `CopyTextureRegion`） | `2D` 与 `2D_ARRAY` 核心支持（`glTexStorage2D` / `glTexStorage3D`）；但格式支持与 `RENDER_TARGET` 判定为 **阻塞（B-01）** | 同 GLES 3.0。 |
| `LnvGpuSamplerDesc` / `sampler_create` / `_destroy` (`:495-512`) | filter、address（3 种）、`min_lod`/`max_lod`、`max_anisotropy` 1..16 | 直接实现（`D3D12_SAMPLER_DESC`，注意 Shader-Visible Sampler 堆总上限 2048，需去重） | filter / address / `min_lod` / `max_lod` 直接实现（`glGenSamplers` 为 GLES 3.0 核心）；`max_anisotropy > 1` **需要能力位**（[`GL_EXT_texture_filter_anisotropic`][ext-aniso]），未支持时需明确钳位策略（见 B-09） | 依赖 [`EXT_texture_filter_anisotropic`][webgl-aniso]；其余同 GLES 3.0。 |
| `LnvGpuShaderDesc` / `shader_create` / `_destroy` (`:524-560`) | 每阶段字节码 + `LnvGpuBindingDecl`（`group`/`binding`/`kind`/`slot`/`min_size`） | 直接实现（DXIL 字节码直接传 `D3D12_SHADER_BYTECODE`；`slot` 直接对应 HLSL `b#`/`t#`/`s#`） | 后端内部模拟：GLES 3.0 仅在链接 `GLProgram` 时合并 VS+FS，故 `shader_create` 保存 GLSL ES 300 源码与绑定声明，`pipeline_create` 负责编译链接并映射合并采样器（§3.5）；格式枚举与槽位上限见 **B-03 / B-05** | 同 GLES 3.0。 |
| `LnvGpuPipelineDesc` / `pipeline_create` / `_destroy` (`:562-674`) | 顶点布局（`VERTEX`/`INSTANCE`）、拓扑、面剔除、多颜色目标独立混合与写掩码 | 直接实现（`CreateGraphicsPipelineState`；`topology`、`cull_mode`、`front_face`、每目标 `D3D12_RENDER_TARGET_BLEND_DESC` 全部原生） | 顶点布局（`glVertexAttribDivisor`）、拓扑、剔除直接实现；单目标混合与写掩码直接实现；**多目标独立混合与写掩码为阻塞（B-04）**（GLES 3.0 核心仅全局混合/写掩码，GLES 3.2 或 [`GL_EXT_draw_buffers_indexed`][ext-dbi] 才支持独立配置） | 依赖 [`OES_draw_buffers_indexed`][webgl-dbi]；其余同 GLES 3.0。 |
| `LnvGpuSwapchainDesc` / `swapchain_{create,destroy,resize,wait,acquire,present}` (`:676-713`) | `format = 0` 硬编码 `BGRA8_UNORM`；`resize(0,0)` 暂停；`wait` 可选 | 直接实现（DXGI 1.4 Flip Model + Waitable Object + Tearing，§3.8） | **阻塞（B-02）**：默认 `format = 0` 应为 `RGBA8_UNORM` 而非 `BGRA8_UNORM`；`swapchain_wait` 可留空（公共层直接返 `LNV_OK`） | WebGL 2 为单一 Canvas drawing buffer（`RGBA8_UNORM`），不支持多窗口交换链与显式 `swapchain_wait`。 |

### 2.4 命令录制与提交

| API 项（`gpu.h` 行号） | 现有契约 | D3D12 | GLES 3.0 | WebGL 2.0 差异与说明 |
|---|---|---|---|---|
| `acquire_command_buffer` / `cmd_error` / `submit` (`:758-768`) | 录制在公共层 `LnvGpuCmd` 数组，`submit` 调 `backend->execute` | 直接实现（将已校验命令流翻译录制到 `ID3D12GraphicsCommandList` 并提交） | 后端内部模拟（公共层已做离队录制，后端在 `execute` 中顺序回放到 GL 立即模式状态机，§3.3） | 同 GLES 3.0。 |
| `cmd_begin_render_pass` / `cmd_end_render_pass` (`:770-771`) | 1..4 颜色附件、`LOAD`/`CLEAR`/`DONT_CARE`、`STORE`/`DONT_CARE`；进入 pass 重置全部状态 | 直接实现（过渡屏障 → `OMSetRenderTargets` → `ClearRenderTargetView` / `DiscardResource`；可选 Render Pass API） | 后端内部模拟（按附件组合哈希缓存 `GLuint fbo`；`CLEAR` 用 `glClearBufferfv`/`glClearBufferuiv`；`DONT_CARE` 配合 `glInvalidateFramebuffer`；默认帧缓冲 `fbo = 0` 与离屏 FBO 按 §3.4 分路径处理） | 同 GLES 3.0。 |
| `cmd_set_pipeline` / `set_viewport` / `set_scissor` (`:772-775`) | 左上原点，深度 `[0, 1]`，进入 pass 默认全附件 | 直接实现（`SetPipelineState` / `RSSetViewports` / `RSSetScissorRects`） | 后端内部模拟（绑定 `GLProgram`、配置混合/剔除/写掩码；对默认帧缓冲翻转 viewport/scissor Y、对离屏 FBO 翻转 `gl_Position.y` 与 `glFrontFace`，§3.4） | 同 GLES 3.0。 |
| `cmd_set_vertex_buffer` / `set_index_buffer` (`:776-778`) | `offset` 为 4 B / 索引尺寸倍数；`U16`/`U32` | 直接实现（`IASetVertexBuffers` / `IASetIndexBuffer`） | 直接实现（延迟到绘制时结合管线属性布局与 `first_instance` 应用到 VAO；注意 `GL_MAX_ELEMENT_INDEX` 最低为 $2^{24}-1$） | 同 GLES 3.0（索引缓冲绑定受 §5.1 限制）。 |
| `cmd_set_bind_group` / `cmd_push_uniforms` (`:779-782`) | 按 `(group, binding)` 绑定 UBO / 纹理 / 采样器 | 直接实现（写入每帧 CBV/SRV 描述符环或 Root CBV + `SetGraphicsRootDescriptorTable`） | 后端内部模拟（`glBindBufferRange` 绑 UBO；按着色器合并映射表将 `(texture, sampler)` 对绑定到对应纹理单元，§3.5） | 同 GLES 3.0。 |
| `cmd_draw` (`:785-786`) | `vertex_count`, `instance_count`, `first_vertex`, `first_instance` | 直接实现（`DrawInstanced`） | `first_instance == 0` 直接实现（`glDrawArraysInstanced`）；`first_instance != 0` 在有 [`GL_EXT_base_instance`][ext-base-inst] 时直接实现，无扩展时**后端内部模拟**（偏移 `STEP_INSTANCE` 属性指针，§3.1） | 有 [`WEBGL_draw_instanced_base_vertex_base_instance`][webgl-bvbi] 时直接实现，无扩展时同 GLES 3.0 后端内部模拟。 |
| `cmd_draw_indexed` (`:787-788`) | `index_count`, `instance_count`, `first_index`, `int32_t base_vertex`, `first_instance` | 直接实现（`DrawIndexedInstanced`） | `first_instance` 同上；**`base_vertex != 0` 为阻塞（B-06） / 需要能力位**（GLES 3.0 核心缺失，需 GLES 3.2 或 [`GL_EXT_draw_elements_base_vertex`][ext-bv] / [`GL_OES_draw_elements_base_vertex`][oes-bv]；负 `base_vertex` 与 `gl_VertexID` 无法通用模拟，§3.1） | 依赖 [`WEBGL_draw_instanced_base_vertex_base_instance`][webgl-bvbi]（草案扩展），无扩展时同样受限（§3.1）。 |
| `cmd_copy_buffer` (`:790-791`) | 4 B 对齐、同缓冲不重叠 | 直接实现（`CopyBufferRegion`） | 直接实现（`glCopyBufferSubData`，绑定至 `GL_COPY_READ_BUFFER`/`GL_COPY_WRITE_BUFFER`） | 同 GLES 3.0（WebGL 2 允许对任意缓冲使用 `COPY_READ_BUFFER`/`COPY_WRITE_BUFFER`）。 |
| `cmd_copy_texture_to_buffer` (`:798-799`) | 仅 `COPY_SRC` 纹理 → `READBACK` 缓冲，行距 256 B、偏移 512 B、顶行优先 | 直接实现（`CopyTextureRegion` 到 `READBACK` 堆缓冲） | 后端内部模拟（临时 FBO + PBO + `glReadPixels`；非 `RGBA8` 格式按需解包或 blit 转换，§3.6） | 同 GLES 3.0。 |

*(注：6 处 Phase 6 预留 `LNV_ERR_NOT_IMPLEMENTED` 项——`STORAGE`/`INDIRECT` 缓冲、`STORAGE`/`DEPTH_STENCIL` 纹理、MSAA、`2D_ARRAY` 渲染目标、`BACKEND_D3D12`——已由 `specs/1.0-stable-scope.md` OQ-6 明确归入 1.0 合法保留，不在本节重复判定为阻塞；但其中深度/模板格式受 B-03 `LNV_GPU_FORMAT_COUNT` 影响。)*

---

## 3. 核心风险点深度剖析

### 3.1 `first_instance` 与 `base_vertex`

- **规范事实**：
  - **D3D12**：[`ID3D12GraphicsCommandList::DrawInstanced` / `DrawIndexedInstanced`][ms-draw-idx] 原生支持 `StartInstanceLocation` 与有符号 `BaseVertexLocation`（`INT`），无限制。
  - **GLES 3.0 核心**：仅提供 [`glDrawArraysInstanced`][es30-draw-arr] 与 [`glDrawElementsInstanced`][es30-draw-elem]，**既没有 `basevertex` 也没有 `baseinstance`**。
  - **GLES 3.2 核心**：在核心中新增 [`glDrawElementsInstancedBaseVertex`][es32-draw-bv]（对应 GLES 3.0 扩展 [`GL_EXT_draw_elements_base_vertex`][ext-bv] / [`GL_OES_draw_elements_base_vertex`][oes-bv]），但 **`baseinstance` 直到 GLES 3.2 仍未进入核心**，必须依赖扩展 [`GL_EXT_base_instance`][ext-base-inst]。
  - **WebGL 2.0**：核心同样缺失两者，合并由草案扩展 [`WEBGL_draw_instanced_base_vertex_base_instance`][webgl-bvbi] 提供。
- **模拟可行性精析**：
  1. **`first_instance` 可以完整后端内部模拟（非阻塞）**：
     - 查阅 [`GL_EXT_base_instance`][ext-base-inst] 规范原文，`<baseinstance>` 仅偏移 `glVertexAttribDivisor > 0` 的实例属性缓冲读取位置，**不影响 `gl_InstanceID`**（`gl_InstanceID` 始终从 `0` 开始）。但既有 D3D11 / Vulkan / Metal 三后端在 `first_instance != 0`（及 `base_vertex != 0`）时对 `SV_InstanceID` / `SV_VertexID` 的实际语义**待实测**（MSL `[[instance_id]]` 规范包含 base instance；`tools/shaderc/shaderc.py` 当前未向 DXC 传 `-fvk-support-nonzero-base-instance`，SPIR-V `InstanceIndex` 包含 `firstInstance`），见 §5.3 **B-10**。
     - 因此在无扩展的 GLES 3.0 / WebGL 2.0 上，后端在发射绘制前只需将管线中所有 `LNV_GPU_STEP_INSTANCE` 槽位对应的属性指针改为 `vb_offset + (uint64_t)first_instance * stride + attr.offset`，再调 `glDrawArraysInstanced` / `glDrawElementsInstanced` 即可得到与原生完全等价的像素与内存语义。
     - 这一点对 Render2D 至关重要：`src/render2d/render2d.c:1978, 1984` 的每个实例化批次都传入非零 `first_instance = item_gpu_off[i]`（且 `render2d.hlsl` / `render2d_yuv.hlsl` 不使用 `SV_InstanceID`）。模拟开销仅在 `first_instance` 变化时多调 4–8 次 `glVertexAttribPointer`。
  2. **`base_vertex` 无法在无扩展 GLES 3.0 / WebGL 2.0 上完整模拟（构成 B-06 阻塞）**：
     - `gpu.h:788` 将 `base_vertex` 定义为有符号 `int32_t`。当 `base_vertex < 0` 且 `vb_offset < (uint64_t)(-base_vertex) * stride` 时（例如索引值 ≥ 100、`base_vertex = -100`、`vb_offset = 0`），属性指针基址将下溢为负数，无法通过 `glVertexAttribPointer` 表达；
     - 更重要的是，[`GL_EXT_draw_elements_base_vertex`][ext-bv] Issue (5) 明确规定 `gl_VertexID = indices[i] + basevertex`；若靠移动顶点属性指针模拟，`gl_VertexID` 将丢失 `base_vertex` 偏移，语义与 D3D12/Vulkan/Metal 不一致。
     - 结论：`base_vertex != 0` 必须作为可选能力（`draw_base_vertex`）对待，在无支持设备上由 `lnv_gpu_cmd_draw_indexed` 置命令缓冲错误为 `LNV_ERR_UNSUPPORTED`。

### 3.2 `LnvGpuFormat`（全部 15 种格式）、`LnvGpuFormatInfo` 与默认交换链 `BGRA8_UNORM`

下表逐项核对 `include/lunivect/gpu.h:81-96` 与 `src/gpu/common/format.c:8-25` 中全部 15 种格式在 D3D12（FL 11.0+）、GLES 3.0 核心（[`es_spec_3.0.pdf` Table 3.12][es30-spec] / [`glTexStorage2D`][es30-texstorage]）、GLES 3.2 核心（[`glTexStorage2D` (ES 3.2)][es32-texstorage]）与 WebGL 2.0 中的支持情况：

| `LnvGpuFormat` | `format.c` 静态宣称 (R/B/F) | D3D12 (FL 11.0+) | GLES 3.0 核心 (R/B/F) | GLES 3.0 所需扩展 / GLES 3.2 变化 | WebGL 2.0 差异 |
|---|---|---|---|---|---|
| `R8_UNORM` | Y / Y / Y | 直接实现 | `GL_R8`：Y / Y / Y | 核心 | 核心 |
| `RG8_UNORM` | Y / Y / Y | 直接实现 | `GL_RG8`：Y / Y / Y | 核心 | 核心 |
| `RGBA8_UNORM` | Y / Y / Y | 直接实现 | `GL_RGBA8`：Y / Y / Y | 核心（默认帧缓冲首选格式） | 核心（Canvas 默认格式） |
| `RGBA8_UNORM_SRGB` | Y / Y / Y | 直接实现 | `GL_SRGB8_ALPHA8`：Y / Y / Y | 核心 | 核心 |
| `BGRA8_UNORM` | Y / Y / Y | 直接实现（`B8G8R8A8_UNORM`） | **无此格式** | 需 [`GL_EXT_texture_format_BGRA8888`][ext-bgra]（`GL_BGRA8_EXT` 含 color-renderable + filterable）或 [`GL_APPLE_texture_format_BGRA8888`][apple-bgra]；GLES 3.2 仍非核心 | **无官方 BGRA8 纹理扩展**（不提供 `BGRA8_UNORM`） |
| `BGRA8_UNORM_SRGB` | Y / Y / Y | 直接实现（`B8G8R8A8_UNORM_SRGB`） | **无此格式** | **无单一标准 Khronos GLES 扩展提供 `GL_BGRA8_SRGB`**（[`EXT_texture_format_BGRA8888`][ext-bgra] 仅定义线性 `BGRA8_EXT`，[`EXT_sRGB`][ext-srgb] 仅定义 `SRGB8`/`SRGB8_ALPHA8`） | 无 |
| `R16_FLOAT` | Y / Y / Y | 直接实现 | `GL_R16F`：**N / N / Y** | 渲染与 16F 混合需 [`GL_EXT_color_buffer_float`][ext-cbf]（或 [`GL_EXT_color_buffer_half_float`][ext-cbhf]）；GLES 3.2 核心升为 color-renderable | 需 [`EXT_color_buffer_float`][webgl-cbf] 或 [`EXT_color_buffer_half_float`][webgl-cbhf] |
| `RG16_FLOAT` | Y / Y / Y | 直接实现 | `GL_RG16F`：**N / N / Y** | 同上 | 同上 |
| `RGBA16_FLOAT` | Y / Y / Y | 直接实现 | `GL_RGBA16F`：**N / N / Y** | 同上（Render2D 线性 HDR 目标受影响） | 同上 |
| `R32_FLOAT` | Y / N / N | 直接实现 | `GL_R32F`：**N** / N / N | 渲染需 [`GL_EXT_color_buffer_float`][ext-cbf]（GLES 3.2 核心支持）；若未来启用 32F 混合另需 [`GL_EXT_float_blend`][ext-fb]，线性过滤另需 [`GL_OES_texture_float_linear`][oes-fl] | 渲染需 [`EXT_color_buffer_float`][webgl-cbf]；混合需 [`EXT_float_blend`][webgl-fb]；过滤需 [`OES_texture_float_linear`][webgl-fl] |
| `RG32_FLOAT` | Y / N / N | 直接实现 | `GL_RG32F`：**N** / N / N | 同上 | 同上 |
| `RGBA32_FLOAT` | Y / N / N | 直接实现 | `GL_RGBA32F`：**N** / N / N | 同上 | 同上 |
| `R32_UINT` | Y / N / N | 直接实现 | `GL_R32UI`：Y / N / N | 核心（整型不可混合、不可过滤，与 `format.c` 一致） | 核心 |
| `R16_UNORM` | Y / Y / Y | 直接实现 | **无此格式** | 需 [`GL_EXT_texture_norm16`][ext-norm16]（`GL_R16_EXT` 为 color-renderable + filterable）；GLES 3.2 仍非核心 | 需 [`EXT_texture_norm16`][webgl-norm16]（浏览器支持有限） |
| `RG16_UNORM` | Y / Y / Y | 直接实现 | **无此格式** | 需 [`GL_EXT_texture_norm16`][ext-norm16]（`GL_RG16_EXT`）；GLES 3.2 仍非核心 | 同上 |

*(表注：R = Color-Renderable，B = Blendable，F = Texture-Filterable。D3D12 Feature Level 11.0+ 对上表全部 15 种格式均满足 `format.c` 宣称的 R/B/F 能力，见 [Format support for Direct3D Feature Level 11.0 hardware][ms-fl11-fmt] 与 [`D3D12_FORMAT_SUPPORT1`][ms-fmt-sup1]。)*

**由此直接暴露两项 1.0 阻塞（B-01 与 B-02）**：
1. **B-01**：`src/gpu/common/resources.c:368, 810, 820` 仅依据设备无关的 `lnv_gpu_format_info(f)` 校验 `RENDER_TARGET` 与 `blend.enabled`，且 API 没有按设备查询格式能力的入口。在 GLES 3.0 / WebGL 2.0 上，同一程序无法预先知道 `RGBA16_FLOAT` 能否做渲染目标、`R16_UNORM` 能否做 10-bit 视频平面、`BGRA8_UNORM` 是否存在。
2. **B-02**：`gpu.h:680`、`src/gpu/common/swapchain.c:53` 与 `src/app/app.c:1191` 将 `LnvGpuSwapchainDesc::format = 0` 硬编码为 `LNV_GPU_FORMAT_BGRA8_UNORM`。而 Metal 仅支持 `BGRA8_*`/`RGBA16F`（`src/gpu/metal/metal.m:1462`），GLES 3.0 / Android / WebGL 2.0 的默认帧缓冲则是 `RGBA8_UNORM`。冻结“`0 = BGRA8_UNORM`”会使跨平台应用在 GLES 3.0 上默认创建交换链即失败。

### 3.3 命令录制/提交模型与 GL 上下文线程绑定

- **录制模型映射（后端内部模拟，低成本、非阻塞）**：
  - Lunivect 公共层（`src/gpu/common/commands.c`）本身已经把命令录制为线性数组 `LnvGpuCmd[]`，在 `lnv_gpu_submit` 时一次性送入 `backend->execute(self, frame, cmds, count)`。
  - 这对 GLES 3.0 极其有利：应用侧仍按现代 RHI 的“获取命令缓冲 → 录制 → 提交”模型编码，GLES 3.0 后端只需在 `execute` 中顺序翻译为 GL 立即模式调用，并通过本地状态镜像（缓存已绑定 program/FBO/VAO/blend/scissor/UBO/纹理单元）消除冗余 GL 状态切换。
- **`[owner-thread]` 与 GL 上下文当前线程绑定（直接实现）**：
  - `gpu.h` 全文件严格要求全部调用都在 `LnvContext` 属主线程执行（`lnv_context_check_thread`），且禁止跨线程并发录制。
  - 这与 OpenGL ES 线程局部 current context（[EGL 1.5 Spec §3.7.3][egl15-spec] `eglMakeCurrent`）天然吻合：
    - 独立设备在 `device_create` 创建上下文并在属主线程 `eglMakeCurrent`（无窗口时绑定 1×1 Pbuffer 或利用 `EGL_KHR_surfaceless_context`）；多窗口时按 `swapchain_acquire` / `swapchain_present` 切换 `EGLSurface`；
    - 嵌入设备由宿主在进入 Lunivect 调用前确保上下文已在当前线程绑定（见 §3.9）。

### 3.4 裁剪空间深度 `[0, 1]`、帧缓冲 Y 原点翻转与回读行序

- **深度范围 `[0, 1]` vs GL `[-1, 1]`（后端内部模拟 + 未来 3D 需要能力位）**：
  - `gpu.h:68`、`cmd_set_viewport`（`0 <= min_depth <= max_depth <= 1`）与 `docs/rendering/03-renderer3d-scene3d.md:12`（3D 默认反向 Z，NDC $z \in [0, 1]$）均采用 $[0, 1]$ 深度约定。
  - **D3D12**：原生 $[0, 1]$，直接实现。
  - **GLES 3.0**：核心默认 NDC $z \in [-1, 1]$。
    - 若设备支持 [`GL_EXT_clip_control`][ext-clip]（WebGL 2 为 [`EXT_clip_control`][webgl-clip]），调用 `glClipControlEXT(..., GL_ZERO_TO_ONE_EXT)` 即可原生 $[0, 1]$，完整保留 3D 反向 Z 的浮点精度优势；
    - 无该扩展时，离线工具链 SPIRV-Cross 开启 [`CompilerGLSL::Options::vertex::fixup_clipspace = true`][spirv-cross-glsl]，在顶点着色器尾部注入 `gl_Position.z = 2.0 * gl_Position.z - gl_Position.w`。对 2D 零影响；对未来 3D 反向 Z 会因重映射到 $[-1, 1]$ 损失远裁剪面精度，因此未来 3D 需能力位（`clip_control_zero_to_one`）决定是否启用反向 Z 或退回常规 Z。
- **帧缓冲原点左上 vs GL 左下（后端内部模拟，关键区分默认帧缓冲与离屏 FBO）**：
  - OpenGL ES 纹理内存以 $v = 0$（第 0 行）为起点；当 Lunivect 将顶行优先的像素直接传入 `glTexSubImage2D` 时，第 0 行存入 GL 纹理的 $v = 0$，因此采样坐标 $v = 0$ 即对应图像顶部，与 D3D11/D3D12/Vulkan/Metal 完全一致。
  - 然而在光栅化阶段，GL 的 NDC $y = +1$ 落在窗口顶部、NDC $y = -1$ 落在内存第 0 行（窗口底部 / FBO 纹理 $v = 0$）；而 Lunivect 着色器遵循 D3D/Vulkan 约定，以 NDC $y = +1$ 表示画布顶部（如 `render2d.hlsl:88-89`）。因此必须按目标类型采取二态策略：
    1. **渲染到默认帧缓冲（Swapchain，`fbo == 0`）**：
       - `gl_Position.y` **不翻转**（`u_lnv_y_flip = +1.0`），屏幕顶部为 $y_{\text{NDC}} = +1$；
       - `glViewport` 与 `glScissor` 的 `y` **必须翻转**：`y_gl = pass_height - (y + height)`（因 GL 窗口坐标原点在左下）；
       - `glFrontFace` **保持不变**（`CCW` → `GL_CCW`，`CW` → `GL_CW`）；
       - `gl_FragCoord.y` 向上递增，`dFdy` 符号与 D3D/Vulkan 相反（若自定义着色器读 `SV_Position.y` 像素行号，需用 `pass_height - gl_FragCoord.y` 换算）。
    2. **渲染到离屏纹理 FBO（`fbo != 0`）**：
       - `gl_Position.y` **翻转**（`u_lnv_y_flip = -1.0`），使画布顶部（原 $y_{\text{NDC}} = +1$）变为 $-1$ 并写入 FBO 纹理内存第 0 行（$v = 0$），从而与 `glTexSubImage2D` 顶行优先存储保持一致，后续采样**无需翻转 UV**；
       - `glViewport` 与 `glScissor` 的 `y` **不翻转**（`y_gl = y`，因内容已按顶行优先落入第 0 行起）；
       - `glFrontFace` **必须反转**（`LNV_GPU_FRONT_CCW` → `GL_CW`，`LNV_GPU_FRONT_CW` → `GL_CCW`），补偿 `gl_Position.y` 镜像导致的三角形绕序反转；
       - **`copy_texture_to_buffer` 回读行序**：因离屏纹理内存第 0 行即顶行，`glReadPixels` 读入 PBO 的第 0 行直接就是顶行，**无需 CPU 逐行垂直翻转**（且公共层 `commands.c:764` 仅允许带 `COPY_SRC` 的纹理回读，交换链图像不含 `COPY_SRC`，不会回读默认帧缓冲）。
    - *(注：即使支持 `GL_EXT_clip_control` 的 `GL_UPPER_LEFT_EXT`，默认帧缓冲与离屏 FBO 的内存行序差仍需二态处理；采用单个后端私有标量 uniform `u_lnv_y_flip` 在所有 GLES 3.0 / WebGL 2.0 设备上统一有效，成本极低。)*

### 3.5 Uniform 对齐/尺寸、绑定模型与 SPIRV-Cross 合并采样器

1. **Uniform 缓冲偏移对齐（`LnvGpuCaps::uniform_offset_alignment <= 256`）**：
   - 经直接核对官方 [`es_spec_3.0.pdf`（OpenGL ES 3.0.6, 2019-11-01）Table 6.33][es30-spec] 与 [`es_spec_3.2.pdf`（2022-05-05）Table 21.50][es32-spec]：`UNIFORM_BUFFER_OFFSET_ALIGNMENT` 的规范值为 **`256†`**，脚注明确写明 *"The value of `UNIFORM_BUFFER_OFFSET_ALIGNMENT` is the **maximum allowed**, not the minimum"*（Khronos Bug 11962）。
   - 因此，合规范的 GLES 3.0.6+ / GLES 3.2 驱动均满足 `<= 256`（与 `gpu.h:166`、`device.c:586` 一致）。但仍有两点边界情况需后端防卫：
     - 极少数早期 ES 3.0.0–3.0.3 驱动可能返回 `> 256` 或非 2 的幂（[WebGL 2.0 规范][webgl2-spec] 也只要求被 4 整除，未写死为 2 的幂）；后端若遇到非 2 的幂且 `<= 256`（如 48），应向上取整到满足公倍数的 2 的幂（256 仅能整除 1/2/4/8/16/32/64/128/256，若无法满足则拒绝创建设备并返回 `LNV_ERR_UNSUPPORTED`）。
2. **UBO 尺寸与每阶段绑定槽位上限（B-05 阻塞）**：
   - `es_spec_3.0.pdf` Table 6.31 / 6.32 / 6.33 最低保证值：`GL_MAX_UNIFORM_BLOCK_SIZE >= 16384`（16 KiB）、`GL_MAX_VERTEX_UNIFORM_BLOCKS >= 12`、`GL_MAX_FRAGMENT_UNIFORM_BLOCKS >= 12`、`GL_MAX_COMBINED_UNIFORM_BLOCKS >= 24`、`GL_MAX_TEXTURE_IMAGE_UNITS >= 16`、`GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS >= 32`。
   - 而 `gpu.h` 当前写死 `LNV_GPU_MAX_UNIFORM_SIZE = 65536u`、`LNV_GPU_MAX_UNIFORM_SLOTS = 14u`、`LNV_GPU_MAX_TEXTURE_SLOTS = 64u`。
   - 影响：既要在 `gpu.h` 文档放宽说明（真实上限受设备能力约束，超限允许 `shader_create`/`pipeline_create` 返回 `LNV_ERR_LIMIT_EXCEEDED`/`UNSUPPORTED`），也要注意 **Render2D 的 `ClipTable` 已达 20 KiB**（§4.1）。
3. **无 Push Constants**：
   - Lunivect 公共 API 的 `lnv_gpu_cmd_push_uniforms` 已由公共层（`commands.c:521-554`）统一实现为“从每帧上传环分配并绑定为普通 UBO 槽位”，不依赖硬件 Push Constants——GLES 3.0 直接以 `glBindBufferRange(GL_UNIFORM_BUFFER, ...)` 消费，零额外障碍。
4. **HLSL → SPIR-V → SPIRV-Cross → GLSL ES 300 合并图像采样器（后端内部模拟 + 槽位约束）**：
   - GLSL ES 300（[GLSL ES 3.00 规范][glsl-es300]）不支持分离的 `texture2D` 与 `sampler`，只支持合并的 `sampler2D` / `sampler2DArray`。
   - SPIRV-Cross 通过 [`Compiler::build_combined_image_samplers()`][spirv-cross-glsl] 将着色器中实际出现的每一个 `(image, sampler)` 采样对生成一个 GLSL `uniform sampler2D` / `sampler2DArray`，并输出 `(image_slot, sampler_slot) -> combined_unit` 反射表。
   - **限制分析**：
     - 同一纹理配合多个采样器是**合法的**（只需将同一 `GLuint texture` 绑定到多个纹理单元，各单元分别用 `glBindSampler(unit, gl_sampler)` 绑定不同采样器对象——`glBindSampler` 是 GLES 3.0 核心！）；
     - 真正的硬限制是**展开后的组合对总数**不得超过该阶段的 `GL_MAX_TEXTURE_IMAGE_UNITS`（核心最低 16，合并 32）。经逐行核查仓库现有内置着色器：
       - `src/render2d/shaders/render2d.hlsl`：7 纹理 × 2 采样器，实际采样组合共 **12 对**（≤ 16）；
       - `src/render2d/shaders/render2d_yuv.hlsl`：4 纹理 × 2 采样器，实际采样组合共 **7 对**（≤ 16）；
       - `include/lunivect/shaders/render2d_custom.hlsli`：3 纹理 × 2 采样器，实际采样组合共 **3 对**（≤ 16）。
     - **工具链产物格式注意**：`LnvGpuShaderDesc` 当前只携带单一字节数组 `code` 与基于分离资源的 `LnvGpuBindingDecl[]`。对于 GLES 3.0，离线 `shaderc.py` 生成的 GLSL ES 300 产物可以通过固定命名约定（如 SPIRV-Cross 生成 `lnv_s_t<tex_slot>_s<smp_slot>` 与 UBO 块名 `lnv_b<ubo_slot>`，后端在 `pipeline_create` 链接后用 `glGetActiveUniform` / `glGetUniformBlockIndex` 反射解析）做到**不改 `LnvGpuShaderDesc` 结构体布局**！

### 3.6 异步回读与帧完成度追踪（GLES 3.0 / WebGL 2.0）

- **帧完成度（`completed_frame` / `begin_frame` 节流）**：
  - `end_frame` 末尾调用 [`glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0)`][es30-fence] + `glFlush()`，存入对应帧槽。
  - `completed_frame()` 非阻塞轮询 [`glClientWaitSync(sync, 0, 0)`][es30-wait]，命中 `GL_ALREADY_SIGNALED` 或 `GL_CONDITION_SATISFIED` 即释放 sync 并推进完成帧号；`wait_frame` 带 `GL_SYNC_FLUSH_COMMANDS_BIT` 阻塞等待。
  - **WebGL 2.0 特别约束**：浏览器不允许在主线程同步阻塞等待 GPU；部分实现要求回到浏览器事件循环后 sync 才会变为 signaled。因此在 WebGL 2.0 上，`begin_frame` 超出 `frames_in_flight` 时的行为应通过主机驱动 `lnv_gpu_frame_completed` 或以 `LNV_ERR_BUSY` 返回并推迟到下一帧 `requestAnimationFrame`，而不是无限期阻塞。
- **纹理回读（`copy_texture_to_buffer` + `buffer_read`）**：
  - GLES 3.0 无 `glGetTexImage`，必须通过临时 FBO + `GL_PIXEL_PACK_BUFFER` + [`glReadPixels`][es30-readpixels]（设置 `GL_PACK_ROW_LENGTH = row_pitch / bpp`、`GL_PACK_ALIGNMENT = 1`、`offset = dst_offset`）实现异步 DMA 回读，并在帧完成后由 `buffer_read` 经 `glMapBufferRange(GL_PIXEL_PACK_BUFFER, offset, size, GL_MAP_READ_BIT)` 读出（WebGL 2.0 无 `MapBufferRange`，[WebGL 2.0 规范 "No MapBufferRange"][webgl2-spec]，改用 `glGetBufferSubData`）。
  - **格式陷阱（后端内部模拟）**：GLES 3.0 核心 `glReadPixels` 仅保证支持 `(GL_RGBA, GL_UNSIGNED_BYTE)`（对归一化定点数）、整型 `(GL_RGBA_INTEGER, GL_INT/UNSIGNED_INT)` 以及 `GL_IMPLEMENTATION_COLOR_READ_FORMAT`/`TYPE`；直接对 `R8_UNORM`、`RG8_UNORM`、`RGBA16_FLOAT`、`R32_FLOAT` 调用 `glReadPixels` 在许多驱动上会报 `GL_INVALID_OPERATION`。后端需对非直接支持的格式采取“读成 `RGBA` 临时 PBO 后在 `buffer_read` 中压缩拆通道”或“先经内部 shader 打包为 `RGBA8`/`R32UI` 中间 FBO 再回读”的模拟路径。

### 3.7 设备丢失与恢复

| 平台/后端 | 检测机制 | 与 `gpu.h`（`RFC-0001`）契合度 |
|---|---|---|
| **D3D12** | `Present` / `WaitForSingleObject` / `Create*` 返回 `DXGI_ERROR_DEVICE_REMOVED` / `DXGI_ERROR_DEVICE_RESET`，调用 [`ID3D12Device::GetDeviceRemovedReason`][ms-dev-rem] 确认 | **直接实现**：与 D3D11 后端完全一致；独立模式 `lnv_gpu_device_recover` 重建设备并由公共层 `recovery.c` 重建全部对象，嵌入模式走 `lnv_gpu_device_lost` + `lnv_gpu_device_restore_d3d12`。 |
| **GLES 3.0（EGL）** | `eglSwapBuffers` / `eglMakeCurrent` 返回 `EGL_FALSE` 且 `eglGetError() == EGL_CONTEXT_LOST`（[EGL 1.5 Spec][egl15-spec]）；若有 [`EGL_EXT_create_context_robustness`][egl-robust] + [`GL_KHR_robustness`][ext-robust]（或 GLES 3.2 核心 [`glGetGraphicsResetStatus`][es32-reset]），还可检测 GPU reset（`GUILTY`/`INNOCENT`/`UNKNOWN`） | **直接实现**：置 `lost = true` 返回 `LNV_ERR_DEVICE_LOST`；独立模式 `recover` 销毁旧 `EGLContext`/`EGLSurface` 并重建后由 `recovery.c` 重建全部 GL 对象。 |
| **WebGL 2.0** | Canvas 异步事件 `webglcontextlost`（必须 `event.preventDefault()` 才允许恢复）与 `webglcontextrestored`（[WebGL 1.0 §5.15.2][webgl1-spec]，WebGL 2.0 继承） | **差异**：无法同步重建上下文。`webglcontextlost` 触发时宿主调用 `lnv_gpu_device_lost`；在 `webglcontextrestored` 到达前调用 `lnv_gpu_device_recover` 应返回 `LNV_ERR_BUSY`，到达后完成恢复。建议在 `gpu.h:247` `lnv_gpu_device_recover` 注释中补充允许返回 `LNV_ERR_BUSY`（`src/app/app.c:414` 已有 250 ms 重试循环，天然兼容）。 |

### 3.8 D3D12 专项设计评估

1. **资源状态跟踪与屏障（`gpu.h:18`）**：
   - `gpu.h:18` 承诺调用方不管理资源状态与屏障，全部由后端自动跟踪。
   - 方案（与 Vulkan 后端 `docs/rendering/01-rhi.md:323-326` 同构）：
     - 为每个 `LnvGpuTexture` 维护每 subresource（`mip + layer * mip_levels`）当前 `D3D12_RESOURCE_STATES`（外加 `all_same` 快路径以 `D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES` 发射单条屏障）；
     - `UPLOAD` 堆缓冲永久保持 `D3D12_RESOURCE_STATE_GENERIC_READ`，`READBACK` 堆缓冲永久保持 `D3D12_RESOURCE_STATE_COPY_DEST`（[D3D12 Resource Barriers][ms-barriers]、[`D3D12_HEAP_TYPE`][ms-heap-type] 规定不可转换）；`GPU` 堆缓冲默认停留在 `COMMON`/`GENERIC_READ` 并在拷贝目标时过渡至 `COPY_DEST`；
     - 在每段连续拷贝前与每个 `BEGIN_PASS` 前预扫描该 pass 绑定的全部采样纹理与附件，将所有状态转换合并为单次 `ResourceBarrier(count, barriers)` 调用；
     - **Enhanced Barriers（[`D3D12EnhancedBarriers`][ms-eb-spec]、[`D3D12_BARRIER_SYNC`][ms-eb-sync]）**：依赖 Agility SDK 与较新驱动（`D3D12_FEATURE_D3D12_OPTIONS12::EnhancedBarriersSupported`），**不作为基线强依赖**，先以传统 `ResourceBarrier` 覆盖 Windows 10 1809+ 全部硬件与 WARP，后续按能力探测可选启用。
   - **成本**：2D/UI 每帧仅数十次渲染通道与图集拷贝，状态跟踪数组与屏障批处理 CPU 开销极低（微秒级），与现有 Vulkan 后端相当。
2. **描述符堆与根签名推导**：
   - [Descriptor Heaps Overview][ms-desc-heaps] 与 [`ID3D12GraphicsCommandList::SetDescriptorHeaps`][ms-set-heaps] 要求每条命令列表同时最多绑定 1 个 `CBV_SRV_UAV` Shader-Visible 堆与 1 个 `SAMPLER` Shader-Visible 堆；且 [Hardware Tiers][ms-tiers] 将 `SAMPLER` 堆上限锁死在 **2048 个描述符**。
   - 设计方案：
     - **CPU-only Staging 堆**：RTV 堆、CBV/SRV Staging 堆（资源创建时生成静态描述符）、Sampler Staging 堆（按 `LnvGpuSamplerDesc` 哈希去重）；
     - **Shader-Visible 堆**：每帧槽一个可扩容环形 `CBV_SRV_UAV` 堆（提交时从 Staging 堆 `CopyDescriptorsSimple` 打包当前 bind group），以及一个**全局常驻去重 `SAMPLER` 堆**（避免每帧拷贝采样器、避免中途切换堆触发刷新）；
     - **根签名推导**：由 `LnvGpuPipelineDesc` 合并后的 `vs->bindings` + `fs->bindings` 按 [Root Signatures Overview][ms-rootsig] / [Root Signature Limits][ms-rootsig-lim]（上限 64 DWORD）推导，并按布局签名哈希缓存 `ID3D12RootSignature`：
       - 每个使用的 `(group, stage_mask)` 建 1 个 CBV/SRV 描述符表（1 DWORD）与按需 1 个 Sampler 描述符表（1 DWORD），或对 `group 0` 常用 UBO 直接使用 Root CBV（2 DWORDs，省一次描述符拷贝）；`LnvGpuBindingDecl::slot` 直接映射 HLSL `b#`/`t#`/`s#`（`space0`）。
3. **每帧上传内存与 CBV 对齐**：
   - `upload_buffer_create` 直接在 `D3D12_HEAP_TYPE_UPLOAD` 创建持久映射缓冲（`Map` 一次直至销毁，`upload_flush` 置 `NULL`）。
   - **关键细节**：[`D3D12_CONSTANT_BUFFER_VIEW_DESC`][ms-cbv-desc] 要求 `BufferLocation` 与 `SizeInBytes` 均为 `D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT`（256 B）的倍数；公共层保证 `uniform_offset_alignment = 256`（offset 已 256 对齐），但 `lnv_gpu_buffer_create(UNIFORM)` 与 `lnv_gpu_cmd_push_uniforms` 仅保证尺寸为 16 B 倍数（`resources.c:107`、`commands.c:537`）。D3D12 后端创建 `UNIFORM` 缓冲与上传块时将底层资源字节数向上对齐到 256 B，并在创建 CBV 时将 `SizeInBytes` 向上取整到 256 B（与 D3D11 后端 `01-rhi.md:272` 做法一致），**无需改公共 API**。
   - 纹理上传/回读：`LNV_GPU_COPY_PITCH_ALIGNMENT = 256`、`COPY_OFFSET_ALIGNMENT = 512` 与 [`ID3D12Device::GetCopyableFootprints`][ms-footprints] / [`CopyTextureRegion`][ms-copy-tex] 100% 对齐。
4. **DXGI 交换链**：
   - 必须使用 [DXGI Flip Model][ms-dxgi-flip]（`DXGI_SWAP_EFFECT_FLIP_DISCARD`），配合 [`DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT`][ms-dxgi-flags]（[`GetFrameLatencyWaitableObject`][ms-dxgi-waitable] 直接实现 `lnv_gpu_swapchain_wait`）与 [`DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING`][ms-dxgi-tearing]（实现 `LNV_GPU_PRESENT_IMMEDIATE`）；`_SRGB` 交换链以线性后台缓冲 + sRGB RTV 视图实现（与 D3D11 相同）。
5. **着色器工具链（DXIL）**：
   - `gpu.h:120` 已定义 `LNV_GPU_SHADER_DXIL = 4u`，`resources.c:651` 已按 `"DXBC"` 容器头校验；`tools/shaderc/shaderc.py` 已锁定 [DirectXShaderCompiler (DXC)][ms-dxc]（[Shader Model 6.0][ms-sm6]），新增 D3D12 仅需在 `shaderc.py` 追加一路不带 `-spirv` 的 DXIL 输出，零新增外部依赖。

### 3.9 嵌入模式头文件推演与外部资源/视频零拷贝导入

对照 `include/lunivect/gpu_d3d11.h`、`gpu_vulkan.h`、`gpu_metal.h` 与 `docs/architecture/00-requirements-review.md` **R-13**，未来新增的两个后端嵌入头文件（均在 1.x 追加，不触碰 1.0 冻结 ABI）应具备如下契约形态：

#### A. 拟议 `include/lunivect/gpu_d3d12.h`（对照 `gpu_vulkan.h` 与 R-13）

- **设备导入（拟议 `LnvGpuD3D12Import`）**：
  - 宿主提供：`ID3D12Device *device`、`ID3D12CommandQueue *command_queue`（`DIRECT` 队列，借用，宿主不得在 Lunivect 销毁前释放）；
  - **描述符堆契约（R-13 核心）**：明确以下字段/模式之一（建议同时支持）：
    - **模式 A（推荐，零切换）**：宿主提供共享的 Shader-Visible `ID3D12DescriptorHeap *cbv_srv_uav_heap` 与保留切片（`descriptor_offset`, `descriptor_count`）及 `sampler_heap`（`sampler_offset`, `sampler_count`），Lunivect **绝不调用 `SetDescriptorHeaps`**；
    - **模式 B（宿主自恢复）**：宿主不提供切片，Lunivect 在 `execute` 期间调用 `SetDescriptorHeaps` 切到私有堆，**明确写入契约“宿主在 `lnv_gpu_submit` 返回后须自行重绑描述符堆与根签名”**。
  - **每帧命令列表交接**：与 `lnv_gpu_vulkan_set_command_buffer` 100% 对偶，提供拟议 `lnv_gpu_d3d12_set_command_list(dev, ID3D12GraphicsCommandList *cmd_list)`；Lunivect 绝不 `Close`、绝不 `ExecuteCommandLists`、绝不等待 Fence，由宿主通过已有 `lnv_gpu_frame_completed(dev, frame)` 报告 Fence 完成；
  - **恢复与查询**：拟议 `lnv_gpu_device_restore_d3d12`、`lnv_gpu_d3d12_device`、`lnv_gpu_d3d12_command_queue`。
- **外部纹理与视频平面导入**：
  - 普通宿主纹理（拟议 `LnvGpuD3D12TextureImport`）：`ID3D12Resource *resource`、`LnvGpuFormat format`、`LnvGpuTextureUsage usage`、`D3D12_RESOURCE_STATES initial_state`、`D3D12_RESOURCE_STATES final_state`（与 `LnvGpuVulkanImageImport` 的 `initial_layout`/`final_layout` 完全对偶）；
  - 视频 NV12/P010 零拷贝（`@stability experimental`，拟议 `LnvGpuD3D12TexturePlaneImport`）：接受 `ID3D12Resource *`（来自 [Direct3D 12 Video APIs][ms-d3d12-vid] / [`ID3D12VideoDecoder`][ms-d3d12-vdec]）+ `plane_index (0|1)` + `view_format` + `initial_state`/`final_state`，后端以 [`D3D12_TEX2D_SRV::PlaneSlice`][ms-tex2d-srv] 创建单平面 SRV，与 `lnv_gpu_texture_import_d3d11_plane` 无缝对齐。

#### B. 拟议 `include/lunivect/gpu_gles3.h`（对照 `gpu_d3d11.h`）

- **设备导入（拟议 `LnvGpuGles3Import`）**：
  - 宿主提供：函数加载器回调 `void *(*get_proc_address)(const char *name, void *user)`（适配 EGL/WGL/GLX/SDL/Emscripten），以及可选原生句柄（`EGLDisplay`/`EGLContext` 等）；
  - **线程与状态保存/恢复契约**：宿主保证每次调用 Lunivect GPU API 时目标 GLES 3.0 上下文已在属主线程 current；Lunivect 在 `execute` 前后保存并恢复宿主 GL 状态（VAO、program、FBO、viewport、scissor、blend、color mask、cull/frontFace、active texture、pixel store pack/unpack、已碰触的 UBO/纹理/采样器槽位），与 `gpu_d3d11.h` 的状态恢复契约一致（可选 `skip_state_restore` 标志给自行重置状态的宿主免除 `glGet*` 开销）；
  - **恢复**：拟议 `lnv_gpu_device_restore_gles3`。
- **外部纹理、默认 FBO 与 Android 视频零拷贝导入**：
  - 普通宿主纹理（拟议 `LnvGpuGles3TextureImport`）：`GLuint texture`、`LnvGpuFormat`、`width`/`height`、`usage`；另可支持导入宿主 FBO（`GLuint fbo` + `bool is_y_up`），以适配 Qt `QOpenGLWidget` / Android `GLSurfaceView` 的非零默认 FBO；
  - **Android 视频零拷贝（`@stability experimental`）**：经 [`EGL_ANDROID_get_native_client_buffer`][egl-ahb-buf] + [`EGL_KHR_image_base`][egl-img-base] / [`EGL_ANDROID_image_native_buffer`][egl-and-img] 将 `AHardwareBuffer` 转为 `EGLImageKHR`，再经 [`GL_OES_EGL_image_external_essl3`][ext-oes-ext3] 绑到 `GL_TEXTURE_EXTERNAL_OES`。因驱动在 `samplerExternalOES` 采样时直接输出 RGB（单纹理而非 Y+UV 双平面），届时在 `@stability experimental` 的 `LnvGpuYuvFrame` 中增加外部单纹理布局即可，**不阻塞 1.0 冻结**。

---

## 4. 上层模块隐含 GPU 假设审查

| 模块与源码位置 | 隐含 GPU 假设 | D3D12 影响 | GLES 3.0 / WebGL 2.0 影响 |
|---|---|---|---|
| **Render2D `ClipTable`**（`src/render2d/render2d_internal.h:50`、`render2d.hlsl:28-37`、`render2d_yuv.hlsl:15-18`、`render2d_custom.hlsli:30-34`） | `ClipTable` 固定为 `float4[1280]` = **20480 B（20 KiB）** UBO | 无问题（64 KiB 上限） | **高风险（关联 B-05）**：超出 GLES 3.0 核心 `GL_MAX_UNIFORM_BLOCK_SIZE` 最低保证 **16384 B（16 KiB）**。多数现代移动 GPU 实际报告 64 KiB，但严格遵守 16 KiB 最低值的驱动会链接失败；可在 GLES 3.0 阶段缩减块大小至 ≤ 200 条（16000 B）或规定 GLES 3.0 后端最低要求 `MAX_UNIFORM_BLOCK_SIZE >= 20480`（或 65536，类比 Vulkan 后端 `01-rhi.md:309`）。 |
| **Render2D 实例化批处理**（`src/render2d/render2d.c:1978, 1984`） | 每次合批均传非零 `first_instance = item_gpu_off[i]`；使用 `SV_VertexID`（0..3）但不使用 `SV_InstanceID` | 直接实现 | GLES 3.0 / WebGL 2 后端**必须**实现 §3.1 的 `STEP_INSTANCE` 属性基址偏移模拟（非阻塞，但为必选实现项）。 |
| **Render2D 纹理数组与遮罩目标**（`render2d.c:69, 972-979, 1105-1132, 1537`） | `TEXTURE_2D_ARRAY`（默认 4 层 A8 + 2 层 RGBA8，1024×1024）、`R8_UNORM` 离屏渲染目标（路径裁切遮罩） | 直接实现 | 直接实现（GLES 3.0 核心支持 `GL_TEXTURE_2D_ARRAY` ≥ 256 层、`GL_MAX_TEXTURE_SIZE` ≥ 2048，且 `GL_R8` 为核心 color-renderable + filterable）。 |
| **Render2D 目标格式集合**（`render2d.c:61-78, 1288-1292`） | 接受 `RGBA8`/`BGRA8`/`RGBA8_SRGB`/`BGRA8_SRGB`/`RGBA16_FLOAT` 5 种用户目标 | 直接实现 | `BGRA8_*` 与 `RGBA16_FLOAT` 依赖扩展（受 B-01/B-02 约束）；Render2D 自身对 `RGBA8_UNORM` 与 `RGBA8_UNORM_SRGB` 已有完整支持（含 `target_info.y` 线性目标分支）。 |
| **Render2D 着色器采样组合**（`render2d.hlsl:295, 342-359`、`render2d_yuv.hlsl:195-221`、`render2d_custom.hlsli:37-41`） | 分离纹理与采样器，单张纹理配 `smp_linear` + `smp_nearest` | 直接实现 | 实核合并后为 **12 / 7 / 3** 个组合采样器，全部 ≤ GLES 3.0 最低 16 纹理单元限制，安全。 |
| **Render2D 内置与自定义着色器**（`render2d.c:991-1001`、`tools/shaderc/shaderc.py`） | 当前仅内置 DXBC / SPIR-V / MSL | `shaderc.py` 增 DXIL 输出 | `shaderc.py` 增 SPIRV-Cross → GLSL ES 300 输出；`render2d_custom.hlsli` 零改动即可编译。 |
| **Text**（`src/text/`） | 不直接调用 GPU，输出 CPU A8/RGBA8 位图给 Render2D | 无影响 | 无影响。 |
| **Media / VideoView**（`src/media/media_player.c:361, 426, 472-480`、`src/ui/widgets/widget_video_view.c:432-443`） | 8-bit NV12/I420 用 `R8_UNORM`+`RG8_UNORM`；**10-bit P010/I420_10LE 强依赖 `R16_UNORM`+`RG16_UNORM`** | 8-bit 与 10-bit 均直接实现 | 8-bit 直接实现；**10-bit 依赖 `GL_EXT_texture_norm16`（关联 B-01）**，缺失该扩展时 `LnvMediaPlayer` 需通过设备格式能力查询自动回退为 CPU 8-bit 转换上传。 |
| **App**（`src/app/app.c:414, 721, 1191`） | `app.c:1191` 默认窗口格式硬编码 `LNV_GPU_FORMAT_BGRA8_UNORM`；`app.c:721` 调 `swapchain_wait`；`app.c:414` 周期重试 `recover` | 直接实现 | **`app.c:1191` 命中 B-02**：需改为使用设备首选交换链格式或从 `swapchain` 查询实际格式；`swapchain_wait` 与 `recover` 重试已天然兼容 GLES 3.0 / WebGL 2。 |
| **Game2D**（`src/game2d/`） | 完全经 `Render2D` 提交，无直接 `lnv_gpu_*` 调用 | 同 Render2D | 同 Render2D。 |

---

## 5. 结论：1.0 冻结前必须处理的 `阻塞` 项与最小修改建议

### 5.1 总体判断

- **D3D12 后端**：**0 项阻塞**（仅 `LNV_GPU_FORMAT_COUNT` 冻结会在未来 Phase 6 补齐 3D 深度/模板格式时触发 B-03）。现有 `gpu.h` 的资源模型、绑定槽位、拷贝对齐（256/512）、帧号/时间戳、自动屏障、DXIL 枚举均与 D3D12 高度契合，无需在 1.0 冻结前因 D3D12 改动公共语义。
- **OpenGL ES 3.0（及 WebGL 2.0）后端**：共识别出 **7 项必须在 1.0 冻结前明确处置的阻塞项（B-01 至 B-07）** 与 **3 项待澄清/待实测项（B-08、B-09、B-10，其中 B-10 涉及现有 D3D11/Vulkan/Metal 三后端）**。它们均可通过**极小、无架构返工的 1.0 前增补或注释收紧**彻底消除，避免 1.0 冻结后被迫破坏 ABI。

### 5.2 阻塞项汇总与最小修改方案

| 编号 | 阻塞点（`gpu.h` 位置） | 根因 | 1.0 冻结前最小修改建议 | 对 `RFC-0021` / ABI 影响 |
|---|---|---|---|---|
| **B-01** | `LnvGpuFormatInfo` / `lnv_gpu_format_info`（`:100-111`、`format.c`、`resources.c:368, 810, 820`） | 静态表宣称全部 15 种格式在所有设备上都具相同 `renderable`/`blendable`/`filterable`；GLES 3.0 核心缺 4 种格式（`BGRA8_*`、`R16/RG16_UNORM`）、6 种浮点格式（`16F`/`32F`）核心均不可渲染 | ① 修订 `LnvGpuFormatInfo` 注释为“格式理论能力上限”；② 新增按设备查询函数 `uint32_t lnv_gpu_device_format_features(const LnvGpuDevice *device, LnvGpuFormat format)`（返回位标志 `SAMPLED`/`FILTERABLE`/`RENDER_TARGET`/`BLENDABLE`/`SWAPCHAIN`）；③ 在 `texture_create`/`pipeline_create` 注释明确不支持的格式或用途返回 `LNV_ERR_UNSUPPORTED` | 纯新增 1 个函数 + 位标志宏；`LnvGpuFormatInfo` 布局零变更 |
| **B-02** | `LnvGpuSwapchainDesc::format = 0` 硬编码 `BGRA8_UNORM`（`:680`、`swapchain.c:53`、`app.c:1191`） | Metal 仅支持 `BGRA8_*`/`RGBA16F`，GLES 3.0 / WebGL 2 默认帧缓冲为 `RGBA8_UNORM` 且核心无 `BGRA8` | ① 将 `format = 0` 语义改为“使用设备首选交换链格式”（D3D11/D3D12/Metal/Vulkan-桌面仍为 `BGRA8_UNORM`，GLES 3.0/WebGL 2 为 `RGBA8_UNORM`）；② 新增 `LnvGpuFormat lnv_gpu_swapchain_format(const LnvGpuSwapchain *swapchain)`（并可由 B-01 的 `SWAPCHAIN` 位配合查询） | 纯新增 1 个函数 + 注释与 `swapchain.c`/`app.c` 适配；零结构体布局变更 |
| **B-03** | 公开 `*_COUNT` 哨兵宏被 `specs/abi-1.0.json` 锁死（`gpu.h:96, 122, 128, 570, 618`、`core/native.h:27`） | 1.x 追加 `LNV_GPU_SHADER_GLSL_ES3`、3D 深度/模板格式或 Web Canvas surface 时，修改 `*_COUNT` 破坏常量 ABI 冻结，不修改则校验与文档失真 | 1.0 冻结前将 `LNV_GPU_FORMAT_COUNT`、`LNV_GPU_SHADER_FORMAT_COUNT`、`LNV_GPU_PRESENT_MODE_COUNT`、`LNV_GPU_VERTEX_FORMAT_COUNT`、`LNV_GPU_BLEND_FACTOR_COUNT`、`LNV_NATIVE_SURFACE_KIND_COUNT` 迁至内部头（与无 `LNV_GPU_BACKEND_COUNT` 统一）；可选同步预留 `LNV_GPU_BACKEND_GLES3 = 5u` 与 `LNV_GPU_SHADER_GLSL_ES3 = 6u`（按 OQ-6 返 `LNV_ERR_NOT_IMPLEMENTED`） | 必须在 1.0 冻结前移除，并同步刷新 `abi-1.0.json`（1.0 发布前允许） |
| **B-04** | 多颜色目标独立混合/写掩码（`gpu.h:642-646, 660`） | GLES 3.0 核心 `glBlend*`/`glColorMask` 为全局状态，无 `GL_EXT_draw_buffers_indexed` / GLES 3.2 时无法为 MRT 各目标设不同混合或写掩码 | 在 `lnv_gpu_pipeline_create` 注释明确：设备不支持 `independent_blend` 时，若 `color_target_count > 1` 且各 `color_targets[i]` 的 `blend` 或 `write_mask` 不一致，返回 `LNV_ERR_UNSUPPORTED`（单目标或多目标一致时直接工作）；能力位经 B-07 暴露 | 仅文档 + 校验语义，零破坏 |
| **B-05** | 静态上限常量超过 GLES 3.0 最低保证（`gpu.h:62, 525-527`） | `MAX_UNIFORM_SIZE = 65536` > 16 KiB、`MAX_UNIFORM_SLOTS = 14` > 12、`MAX_TEXTURE_SLOTS = 64` > 16（且合并采样器消耗组合单元） | 在 `gpu.h` 注释明确 `LNV_GPU_MAX_*` 为 API 声明上限，受运行时设备能力约束，超限时 `shader_create`/`pipeline_create` 允许返回 `LNV_ERR_LIMIT_EXCEEDED` 或 `LNV_ERR_UNSUPPORTED`；实际设备上限经 B-07 暴露 | 仅文档 + 能力查询，零破坏 |
| **B-06** | `cmd_draw_indexed` 的 `base_vertex`（`gpu.h:788`） | GLES 3.0 / WebGL 2 核心无 `base_vertex`；负 `base_vertex` 与 `gl_VertexID` 无法通用软件模拟（`first_instance` 可完整模拟，非阻塞） | 在 `lnv_gpu_cmd_draw_indexed` 注释明确：`base_vertex != 0` 需要设备具备 `draw_base_vertex` 能力（否则置命令缓冲错误为 `LNV_ERR_UNSUPPORTED`）；`SV_VertexID` / `SV_InstanceID` 跨后端语义见 B-10，先实测再固定 | 仅文档 + 能力位，零破坏 |
| **B-07** | `LnvGpuCaps` 为固定布局无 `size`（`gpu.h:156-180`、`RFC-0021 §4.2`） | 上述 B-04/B-05/B-06 及未来 3D（`clip_control_zero_to_one`、`max_anisotropy`、`max_element_index` 等）需暴露新能力位与设备上限，1.0 冻结后不能改 `LnvGpuCaps` 布局 | **二选一请架构师定案**：<br>• **方案 A（推荐，遵循 RFC-0021）**：保持 `LnvGpuCaps` 冻结不变，1.0 前补 B-01 `lnv_gpu_device_format_features` + B-02 `lnv_gpu_swapchain_format`，其余扩展能力留 1.x 新增带 `uint32_t size` 的第 ② 类输出结构 `LnvGpuCapsEx` + `lnv_gpu_device_caps_ex`；<br>• **方案 B**：趁 1.0 未冻结，在 `LnvGpuCaps` 末尾一次性追加 `uint64_t feature_flags` 与 `max_uniform_buffer_size` / `max_uniform_buffers_per_stage` / `max_sampled_textures_per_stage` / `preferred_swapchain_format`（需同步更新 `abi-1.0.json` 与 `test_abi_layout.c`） | 方案 A 与 `RFC-0021` 100% 一致；方案 B 需小幅刷新 1.0 布局锁 |

### 5.3 建议顺带澄清与待实测项（无结构布局变更）

- **B-08（WebGL 2 缓冲混绑）**：在 `LnvGpuBufferDesc::usage` 注释中补充：WebGL 2.0 后端下将 `LNV_GPU_BUFFER_VERTEX | LNV_GPU_BUFFER_INDEX` 组合在同一 `GPU` 缓冲上可能产生额外内部拷贝开销（或允许返回 `LNV_ERR_UNSUPPORTED`）；`LnvGpuTransient` 的多用途语义仍由后端内部保证。
- **B-09（`LnvGpuSamplerDesc::max_anisotropy` 与 `lnv_gpu_device_recover`）**：
  - 在 `gpu.h:505` 注释明确：设备不支持各向异性过滤时，`max_anisotropy > 1` 静默钳位至设备上限（无扩展时为 `1`），不报错；
  - 在 `gpu.h:234` `lnv_gpu_device_recover` 注释明确：除 `LNV_ERR_DEVICE_LOST` 外，当底层平台采用异步恢复（如 WebGL 2）或驱动尚未重置完成时，允许返回 `LNV_ERR_BUSY` 提示调用方稍后重试。
- **B-10（`SV_VertexID` / `SV_InstanceID` 在非零偏移时的跨后端语义，待实测）**：
  - 问题：MSL `[[instance_id]]` 规范包含 base instance；`tools/shaderc/shaderc.py` 当前调 DXC 未传 `-fvk-support-nonzero-base-instance`，SPIR-V `InstanceIndex` 包含 `firstInstance`；`first_vertex` / `base_vertex` 对 `SV_VertexID` 的跨后端行为也需核实。现有 Render2D 内置着色器不读 `SV_InstanceID` 且仅用于全屏/固定 0..3 顶点，尚未暴露，但公共 `gpu.h` 用户着色器会触发。
  - 处置：先在 D3D11、Vulkan、Metal 上新增跨后端读回测试，覆盖 `first_vertex != 0`、`base_vertex != 0`、`first_instance != 0` 三种情况；核对当前锁定版本的 DXC 与 SPIRV-Cross 参数后统一对齐语义（如对齐 D3D 语义：两 ID 均不含起始偏移），并将最终契约写入 `lnv_gpu_cmd_draw` 与 `lnv_gpu_cmd_draw_indexed` 注释。

---

## 6. 官方参考来源汇总（全部链接已实测 HTTP 200 核验）

### OpenGL ES / GLSL ES / EGL（Khronos Registry）
- [OpenGL ES 3.0.6 Specification (PDF)][es30-spec]（Table 3.12、§4.3.2、Table 6.28 / 6.31 / 6.32 / 6.33）
- [OpenGL ES 3.2 Specification (PDF)][es32-spec]（§10.5、Table 21.50）
- [GLSL ES 3.00 Specification (PDF)][glsl-es300]
- [OpenGL ES 3.0 Refpage: `glTexStorage2D`][es30-texstorage] / [`glGet`][es30-get] / [`glDrawArraysInstanced`][es30-draw-arr] / [`glDrawElementsInstanced`][es30-draw-elem] / [`glReadPixels`][es30-readpixels] / [`glFenceSync`][es30-fence] / [`glClientWaitSync`][es30-wait]
- [OpenGL ES 3.2 Refpage: `glTexStorage2D`][es32-texstorage] / [`glDrawElementsInstancedBaseVertex`][es32-draw-bv] / [`glGetGraphicsResetStatus`][es32-reset]
- Khronos OpenGL ES 扩展：[`EXT_draw_elements_base_vertex`][ext-bv]、[`OES_draw_elements_base_vertex`][oes-bv]、[`EXT_base_instance`][ext-base-inst]、[`EXT_texture_format_BGRA8888`][ext-bgra]、[`APPLE_texture_format_BGRA8888`][apple-bgra]、[`EXT_sRGB`][ext-srgb]、[`EXT_texture_norm16`][ext-norm16]、[`EXT_color_buffer_float`][ext-cbf]、[`EXT_color_buffer_half_float`][ext-cbhf]、[`EXT_float_blend`][ext-fb]、[`OES_texture_float_linear`][oes-fl]、[`EXT_draw_buffers_indexed`][ext-dbi]、[`OES_draw_buffers_indexed`][oes-dbi]、[`EXT_texture_filter_anisotropic`][ext-aniso]、[`EXT_clip_control`][ext-clip]、[`EXT_disjoint_timer_query`][ext-timer]、[`KHR_robustness`][ext-robust]、[`KHR_debug`][ext-debug]、[`EXT_buffer_storage`][ext-buf-storage]、[`OES_EGL_image_external_essl3`][ext-oes-ext3]
- [EGL 1.5 Specification (PDF)][egl15-spec] 及扩展：[`EGL_EXT_create_context_robustness`][egl-robust]、[`EGL_KHR_image_base`][egl-img-base]、[`EGL_ANDROID_image_native_buffer`][egl-and-img]、[`EGL_ANDROID_get_native_client_buffer`][egl-ahb-buf]

### WebGL 2.0 与 SPIRV-Cross（Khronos）
- [WebGL 2.0 Specification][webgl2-spec]（Buffer Object Binding、No MapBufferRange、`UNIFORM_BUFFER_OFFSET_ALIGNMENT`）、[WebGL 1.0 Specification][webgl1-spec]（§5.15.2 Context Lost）
- WebGL 扩展：[`WEBGL_draw_instanced_base_vertex_base_instance`][webgl-bvbi]、[`EXT_color_buffer_float`][webgl-cbf]、[`EXT_color_buffer_half_float`][webgl-cbhf]、[`EXT_float_blend`][webgl-fb]、[`OES_texture_float_linear`][webgl-fl]、[`OES_draw_buffers_indexed`][webgl-dbi]、[`EXT_texture_filter_anisotropic`][webgl-aniso]、[`EXT_clip_control`][webgl-clip]、[`EXT_disjoint_timer_query_webgl2`][webgl-timer]、[`EXT_texture_norm16`][webgl-norm16]
- [SPIRV-Cross `spirv_glsl.hpp`][spirv-cross-glsl]（`build_combined_image_samplers()`、`fixup_clipspace`、`flip_vert_y`）

### Direct3D 12 与 DXGI（Microsoft Learn / DirectX-Specs）
- [Using Resource Barriers to Synchronize Resource States in Direct3D 12][ms-barriers]、[`D3D12_RESOURCE_STATES`][ms-res-states]、[Enhanced Barriers (DirectX-Specs)][ms-eb-spec]、[`D3D12_BARRIER_SYNC`][ms-eb-sync]
- [Descriptor Heaps Overview][ms-desc-heaps]、[`ID3D12GraphicsCommandList::SetDescriptorHeaps`][ms-set-heaps]、[Root Signatures Overview][ms-rootsig]、[Root Signature Limits][ms-rootsig-lim]、[Hardware Tiers][ms-tiers]
- [Constants (`D3D12.h`)][ms-const]、[`D3D12_CONSTANT_BUFFER_VIEW_DESC`][ms-cbv-desc]、[`D3D12_HEAP_TYPE`][ms-heap-type]、[`ID3D12Device::GetCopyableFootprints`][ms-footprints]、[`ID3D12GraphicsCommandList::CopyTextureRegion`][ms-copy-tex]
- [`ID3D12GraphicsCommandList::DrawIndexedInstanced`][ms-draw-idx]、[`D3D12_FORMAT_SUPPORT1`][ms-fmt-sup1]、[Format support for Direct3D Feature Level 11.0 hardware][ms-fl11-fmt]
- [DXGI Flip Model][ms-dxgi-flip]、[Variable Refresh Rate Displays (`ALLOW_TEARING`)][ms-dxgi-tearing]、[`DXGI_SWAP_CHAIN_FLAG`][ms-dxgi-flags]、[`IDXGISwapChain2::GetFrameLatencyWaitableObject`][ms-dxgi-waitable]
- [`ID3D12Device::GetDeviceRemovedReason`][ms-dev-rem]、[`ID3D12Fence`][ms-fence]、[Timing (Direct3D 12)][ms-timing]、[HLSL Shader Model 6.0][ms-sm6]、[DirectXShaderCompiler (DXC)][ms-dxc]
- [Direct3D 12 Video APIs][ms-d3d12-vid]、[`ID3D12VideoDecoder`][ms-d3d12-vdec]、[`D3D12_TEX2D_SRV` (`PlaneSlice`)][ms-tex2d-srv]

[es30-spec]: https://registry.khronos.org/OpenGL/specs/es/3.0/es_spec_3.0.pdf
[es32-spec]: https://registry.khronos.org/OpenGL/specs/es/3.2/es_spec_3.2.pdf
[glsl-es300]: https://registry.khronos.org/OpenGL/specs/es/3.0/GLSL_ES_Specification_3.00.pdf
[es30-texstorage]: https://registry.khronos.org/OpenGL-Refpages/es3.0/html/glTexStorage2D.xhtml
[es30-get]: https://registry.khronos.org/OpenGL-Refpages/es3.0/html/glGet.xhtml
[es30-draw-arr]: https://registry.khronos.org/OpenGL-Refpages/es3.0/html/glDrawArraysInstanced.xhtml
[es30-draw-elem]: https://registry.khronos.org/OpenGL-Refpages/es3.0/html/glDrawElementsInstanced.xhtml
[es30-readpixels]: https://registry.khronos.org/OpenGL-Refpages/es3.0/html/glReadPixels.xhtml
[es30-fence]: https://registry.khronos.org/OpenGL-Refpages/es3.0/html/glFenceSync.xhtml
[es30-wait]: https://registry.khronos.org/OpenGL-Refpages/es3.0/html/glClientWaitSync.xhtml
[es32-texstorage]: https://registry.khronos.org/OpenGL-Refpages/es3/html/glTexStorage2D.xhtml
[es32-draw-bv]: https://registry.khronos.org/OpenGL-Refpages/es3/html/glDrawElementsInstancedBaseVertex.xhtml
[es32-reset]: https://registry.khronos.org/OpenGL-Refpages/es3/html/glGetGraphicsResetStatus.xhtml
[ext-bv]: https://registry.khronos.org/OpenGL/extensions/EXT/EXT_draw_elements_base_vertex.txt
[oes-bv]: https://registry.khronos.org/OpenGL/extensions/OES/OES_draw_elements_base_vertex.txt
[ext-base-inst]: https://registry.khronos.org/OpenGL/extensions/EXT/EXT_base_instance.txt
[ext-bgra]: https://registry.khronos.org/OpenGL/extensions/EXT/EXT_texture_format_BGRA8888.txt
[apple-bgra]: https://registry.khronos.org/OpenGL/extensions/APPLE/APPLE_texture_format_BGRA8888.txt
[ext-srgb]: https://registry.khronos.org/OpenGL/extensions/EXT/EXT_sRGB.txt
[ext-norm16]: https://registry.khronos.org/OpenGL/extensions/EXT/EXT_texture_norm16.txt
[ext-cbf]: https://registry.khronos.org/OpenGL/extensions/EXT/EXT_color_buffer_float.txt
[ext-cbhf]: https://registry.khronos.org/OpenGL/extensions/EXT/EXT_color_buffer_half_float.txt
[ext-fb]: https://registry.khronos.org/OpenGL/extensions/EXT/EXT_float_blend.txt
[oes-fl]: https://registry.khronos.org/OpenGL/extensions/OES/OES_texture_float_linear.txt
[ext-dbi]: https://registry.khronos.org/OpenGL/extensions/EXT/EXT_draw_buffers_indexed.txt
[oes-dbi]: https://registry.khronos.org/OpenGL/extensions/OES/OES_draw_buffers_indexed.txt
[ext-aniso]: https://registry.khronos.org/OpenGL/extensions/EXT/EXT_texture_filter_anisotropic.txt
[ext-clip]: https://registry.khronos.org/OpenGL/extensions/EXT/EXT_clip_control.txt
[ext-timer]: https://registry.khronos.org/OpenGL/extensions/EXT/EXT_disjoint_timer_query.txt
[ext-robust]: https://registry.khronos.org/OpenGL/extensions/KHR/KHR_robustness.txt
[ext-debug]: https://registry.khronos.org/OpenGL/extensions/KHR/KHR_debug.txt
[ext-buf-storage]: https://registry.khronos.org/OpenGL/extensions/EXT/EXT_buffer_storage.txt
[ext-oes-ext3]: https://registry.khronos.org/OpenGL/extensions/OES/OES_EGL_image_external_essl3.txt
[egl15-spec]: https://registry.khronos.org/EGL/specs/eglspec.1.5.pdf
[egl-robust]: https://registry.khronos.org/EGL/extensions/EXT/EGL_EXT_create_context_robustness.txt
[egl-img-base]: https://registry.khronos.org/EGL/extensions/KHR/EGL_KHR_image_base.txt
[egl-and-img]: https://registry.khronos.org/EGL/extensions/ANDROID/EGL_ANDROID_image_native_buffer.txt
[egl-ahb-buf]: https://registry.khronos.org/EGL/extensions/ANDROID/EGL_ANDROID_get_native_client_buffer.txt
[webgl2-spec]: https://registry.khronos.org/webgl/specs/latest/2.0/
[webgl1-spec]: https://registry.khronos.org/webgl/specs/latest/1.0/
[webgl-bvbi]: https://registry.khronos.org/webgl/extensions/WEBGL_draw_instanced_base_vertex_base_instance/
[webgl-cbf]: https://registry.khronos.org/webgl/extensions/EXT_color_buffer_float/
[webgl-cbhf]: https://registry.khronos.org/webgl/extensions/EXT_color_buffer_half_float/
[webgl-fb]: https://registry.khronos.org/webgl/extensions/EXT_float_blend/
[webgl-fl]: https://registry.khronos.org/webgl/extensions/OES_texture_float_linear/
[webgl-dbi]: https://registry.khronos.org/webgl/extensions/OES_draw_buffers_indexed/
[webgl-aniso]: https://registry.khronos.org/webgl/extensions/EXT_texture_filter_anisotropic/
[webgl-clip]: https://registry.khronos.org/webgl/extensions/EXT_clip_control/
[webgl-timer]: https://registry.khronos.org/webgl/extensions/EXT_disjoint_timer_query_webgl2/
[webgl-norm16]: https://registry.khronos.org/webgl/extensions/EXT_texture_norm16/
[spirv-cross-glsl]: https://github.com/KhronosGroup/SPIRV-Cross/blob/main/spirv_glsl.hpp
[ms-barriers]: https://learn.microsoft.com/en-us/windows/win32/direct3d12/using-resource-barriers-to-synchronize-resource-states-in-direct3d-12
[ms-res-states]: https://learn.microsoft.com/en-us/windows/win32/api/d3d12/ne-d3d12-d3d12_resource_states
[ms-eb-spec]: https://microsoft.github.io/DirectX-Specs/d3d/D3D12EnhancedBarriers.html
[ms-eb-sync]: https://learn.microsoft.com/en-us/windows/win32/api/d3d12/ne-d3d12-d3d12_barrier_sync
[ms-desc-heaps]: https://learn.microsoft.com/en-us/windows/win32/direct3d12/descriptor-heaps-overview
[ms-set-heaps]: https://learn.microsoft.com/en-us/windows/win32/api/d3d12/nf-d3d12-id3d12graphicscommandlist-setdescriptorheaps
[ms-rootsig]: https://learn.microsoft.com/en-us/windows/win32/direct3d12/root-signatures-overview
[ms-rootsig-lim]: https://learn.microsoft.com/en-us/windows/win32/direct3d12/root-signature-limits
[ms-tiers]: https://learn.microsoft.com/en-us/windows/win32/direct3d12/hardware-support
[ms-const]: https://learn.microsoft.com/en-us/windows/win32/direct3d12/constants
[ms-cbv-desc]: https://learn.microsoft.com/en-us/windows/win32/api/d3d12/ns-d3d12-d3d12_constant_buffer_view_desc
[ms-heap-type]: https://learn.microsoft.com/en-us/windows/win32/api/d3d12/ne-d3d12-d3d12_heap_type
[ms-footprints]: https://learn.microsoft.com/en-us/windows/win32/api/d3d12/nf-d3d12-id3d12device-getcopyablefootprints
[ms-copy-tex]: https://learn.microsoft.com/en-us/windows/win32/api/d3d12/nf-d3d12-id3d12graphicscommandlist-copytextureregion
[ms-draw-idx]: https://learn.microsoft.com/en-us/windows/win32/api/d3d12/nf-d3d12-id3d12graphicscommandlist-drawindexedinstanced
[ms-fmt-sup1]: https://learn.microsoft.com/en-us/windows/win32/api/d3d12/ne-d3d12-d3d12_format_support1
[ms-fl11-fmt]: https://learn.microsoft.com/en-us/windows/win32/direct3ddxgi/format-support-for-direct3d-11-0-feature-level-hardware
[ms-dxgi-flip]: https://learn.microsoft.com/en-us/windows/win32/direct3ddxgi/dxgi-flip-model
[ms-dxgi-tearing]: https://learn.microsoft.com/en-us/windows/win32/direct3ddxgi/variable-refresh-rate-displays
[ms-dxgi-flags]: https://learn.microsoft.com/en-us/windows/win32/api/dxgi/ne-dxgi-dxgi_swap_chain_flag
[ms-dxgi-waitable]: https://learn.microsoft.com/en-us/windows/win32/api/dxgi1_3/nf-dxgi1_3-idxgiswapchain2-getframelatencywaitableobject
[ms-dev-rem]: https://learn.microsoft.com/en-us/windows/win32/api/d3d12/nf-d3d12-id3d12device-getdeviceremovedreason
[ms-fence]: https://learn.microsoft.com/en-us/windows/win32/api/d3d12/nn-d3d12-id3d12fence
[ms-timing]: https://learn.microsoft.com/en-us/windows/win32/direct3d12/timing
[ms-sm6]: https://learn.microsoft.com/en-us/windows/win32/direct3dhlsl/hlsl-shader-model-6-0-features-for-direct3d-12
[ms-dxc]: https://github.com/microsoft/DirectXShaderCompiler
[ms-d3d12-vid]: https://learn.microsoft.com/en-us/windows/win32/medfound/direct3d-12-video-apis
[ms-d3d12-vdec]: https://learn.microsoft.com/en-us/windows/win32/api/d3d12video/nn-d3d12video-id3d12videodecoder
[ms-tex2d-srv]: https://learn.microsoft.com/en-us/windows/win32/api/d3d12/ns-d3d12-d3d12_tex2d_srv
