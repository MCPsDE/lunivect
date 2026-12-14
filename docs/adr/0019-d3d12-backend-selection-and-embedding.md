# ADR-0019: Direct3D 12 后端架构、D3D11/D3D12 选择规则、显存分配与嵌入契约（R-13）

- 状态：**Proposed（2026-12-14，待 Claude 审查）**
- 日期：2026-12-14
- 提出：Neon
- 审查者：待 Claude 审查（首席架构师）
- 关联任务 / ADR / RFC：`T6-ADR-01`、`T6-DEP-01`、`T6-GPU-02`、`T4S-GPU-01`（PR #216）、`RFC-0022`（PR #218）、`ADR-0003`、`docs/architecture/00-requirements-review.md`（R-13）、`docs/architecture/05-context-and-embedding.md`、`docs/architecture/14-dependencies.md`、`docs/tasks/phase5-7-taskbook.md`（PR #217 §2 第 2 行）

---

## 1. 背景与前提

按负责人 2026-12-14 决定（`DECISIONS.md`、`ROADMAP.md`），Lunivect 1.0 纳入 Phase 6（Render3D、Scene3D、Viewport3D、Model Viewer 与 **Direct3D 12 后端**）。

- `T4S-GPU-01`（PR #216）已确认现有 `gpu.h` 对 D3D12 **0 项阻塞**：资源绑定槽位、256/512 B 纹理拷贝对齐、CBV 256 B 对齐、帧号/时间戳、自动状态跟踪与 `LNV_GPU_SHADER_DXIL` 枚举均与 D3D12 天然匹配；
- `RFC-0022`（PR #218）补齐了深度/模板、反向 Z、MSAA、立方体贴图、`2D_ARRAY` 渲染目标、计算着色器、`STORAGE` 与 `INDIRECT` 公共 API；
- 在进入 `T6-DEP-01` 与 `T6-GPU-02` 实现之前，本 ADR 必须定案 5 件事：
  1. Windows 上 `LNV_GPU_BACKEND_AUTO` 与 D3D11 / D3D12 的编译与运行时选择规则；
  2. D3D12 显存分配选型（**D3D12 Memory Allocator** vs 自研，完整回答 `14-dependencies.md` 全列）；
  3. 资源屏障基线、描述符堆（含 Sampler 2048 硬上限）与根签名推导策略；
  4. `tools/shaderc` 增加 DXC DXIL（SM 6.0）离线输出与按开关裁剪方案；
  5. 符合 R-13 的 `include/lunivect/gpu_d3d12.h` 嵌入宿主状态契约（命令列表、描述符堆、外部资源与 NV12/P010 平面交接）。

---

## 2. 决策 1：Windows 后端编译开关与 `LNV_GPU_BACKEND_AUTO` 选择规则

### 2.1 编译开关与零运行时外部二进制依赖

1. **独立 CMake 开关 `LNV_GPU_D3D12`**（仅 Windows 平台生效；非 Windows 恒为 `OFF`）：
   - 关闭 `LNV_GPU_D3D12=OFF` 时，不编译 `src/gpu/d3d12/` 与 D3D12MA，不编入内置 DXIL 着色器字节码，不链接任何 D3D12 符号（纳入 CI 零链接正反证守卫）；
   - Windows 上 `LNV_GPU_D3D12` 默认 `ON` 还是 `OFF` 见 §8 **OQ-1**（推荐默认 `ON`，与 `LNV_GPU_VULKAN` 对齐，并在 `T6-GPU-02` 同 PR 更新 `B-SIZE` 回归上限与原因）。
2. **零 DirectX 12 Agility SDK 运行时捆绑**：
   - D3D12 后端不依赖、不随库分发 `D3D12Core.dll`（Agility SDK）；
   - 运行时通过 `LoadLibraryExW(L"d3d12.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32)` 与 `dxgi.dll` 动态解析 `D3D12CreateDevice`、`D3D12SerializeRootSignature`、`D3D12GetDebugInterface` 等入口（防 DLL 劫持，与 `KI-066` 安全规范一致），原生支持所有 Windows 10 1809+ 与 Windows 11 系统（含 Windows ARM64）。

### 2.2 运行时选择与回退规则

| 请求值（`LnvGpuDeviceDesc::backend`） | Windows 运行时行为 |
|---|---|
| **`LNV_GPU_BACKEND_AUTO`** | 若 `LNV_GPU_D3D11=ON`，**默认仍首选 D3D11**；若构建仅编入了 `LNV_GPU_D3D12=ON`（`D3D11=OFF`），自动选 D3D12；若两者皆关且 `Vulkan=ON`，选 Vulkan。理由：D3D11 在纯 2D UI、低端老核显与 Media Foundation D3D11VA 视频硬解上驱动开销更小、零 D3D11On12 桥接、无早期驱动 TDR 风险 |
| **`LNV_GPU_BACKEND_D3D12`** | 显式创建 D3D12 设备（3D / 计算密集型应用如 `apps/model-viewer`、3D 游戏与 D3D12 基准显式请求此项）；若本构建未启用 `LNV_GPU_D3D12`，返回 `LNV_ERR_UNSUPPORTED` |
| **`LNV_GPU_BACKEND_D3D11`** | 显式创建 D3D11 设备（行为不变） |

适配器选择与特性级别：
- 最低特性级别：**`D3D_FEATURE_LEVEL_11_0`**（在 D3D12 中已保证 Resource Binding Tier 1：14 CBV / 128 SRV / 16 Sampler，满足 `gpu.h` 全量上限；出处：[Microsoft Learn — Direct3D 12 Hardware Support](https://learn.microsoft.com/en-us/windows/win32/direct3d12/hardware-support)，2026-12-14 核对）；优先尝试 `D3D_FEATURE_LEVEL_12_0`，失败降级至 `11_0`；
- 适配器排序与 D3D11/Vulkan 一致：通过 `IDXGIFactory6::EnumAdapterByGpuPreference`（老系统回退 `EnumAdapters1`）默认优先高性能独显，`LNV_GPU_DEVICE_PREFER_LOW_POWER` 优先低功耗集显，`LNV_GPU_DEVICE_SOFTWARE` 直接调 `IDXGIFactory4::EnumWarpAdapter` 使用 WARP；硬件创建失败且未设 `LNV_GPU_DEVICE_REQUIRE_HARDWARE` 时回退 WARP 并记警告日志。

---

## 3. 决策 2：显存分配选型（采纳 D3D12 Memory Allocator v3.3.1）

### 3.1 选型决定

采纳 AMD GPUOpen 的 **D3D12 Memory Allocator（D3D12MA）** 作为 D3D12 后端显存子分配器（与 Vulkan 侧已入库的同源库 VMA 保持架构一致），**不**使用纯 `CreateCommittedResource` 也不自研 TLSF 堆分配器。

- **为什么不用纯 `CreateCommittedResource`**：每次调用都向内核创建独立 64 KiB 对齐隐式堆，在 3D 场景与 UI 临时资源（数百至数千个小缓冲/纹理）下会造成显著显存碎片、过量常驻内存与创建延迟；
- **为什么用 D3D12MA 而不自研**：D3D12 需处理 `D3D12_RESOURCE_HEAP_TIER_1`（缓冲、非 RT/DS 纹理、RT/DS 纹理必须分堆）与 `TIER_2`（混堆）、对齐、空闲块合并、VRAM 预算查询（`IDXGIAdapter3::QueryVideoMemoryInfo`）与碎片整理；D3D12MA 仅 2 个源码文件且 MIT 许可、支持自定义 CPU 分配回调（可直连 `LnvAllocator`），维护成本远低于自研。

### 3.2 `docs/architecture/14-dependencies.md` 全部列核验（核验日期：2026-12-14）

| 依赖 | 核验版本（日期） | 许可证（SPDX） | 用途 / 模块 | 必须？ | 平台 | 再分发义务 | 静态链接 | 体积量级 | 主要安全风险 | 替代方案 | 未来自研？ |
|---|---|---|---|---|---|---|---|---|---|---|---|
| **D3D12 Memory Allocator**（`GPUOpen-LibrariesAndSDKs/D3D12MemoryAllocator`） | **v3.3.1**（2026-12-08 发布，标签 `v3.3.1` 提交 `effc7adce42a12b4fec956826baaff19d7e26b19`） | **MIT**（仓库 `LICENSE.txt`） | D3D12 Placed Resources 显存子分配（DEFAULT/UPLOAD/READBACK 池与预算）/ `Lunivect::GPU` | 否（仅 `LNV_GPU_D3D12=ON`） | Windows（x64、ARM64） | 保留 MIT 版权声明（接入 `MANIFEST.json` 与 `THIRD_PARTY_NOTICES.txt`） | ✓（C++17，仅 2 文件：`include/D3D12MemAlloc.h` + `src/D3D12MemAlloc.cpp`，独立内部静态库 `lnv_d3d12ma`，隐藏符号零导出，仅 `LNV_GPU_D3D12=ON` 时加入 `LunivectTargets`） | 估计 ~150–250 KiB（x64 Release，待 `T6-DEP-01` / `T6-GPU-02` 实测替换） | 低（无不可信外部文件解析；仅内部显存池管理；通过 `D3D12MA::ALLOCATION_CALLBACKS` 绑定 `LnvAllocator`、内部 C++ 异常隔离） | 纯 `CreateCommittedResource` / 自研子分配器 | 否 |

官方出处（2026-12-14 HTTP 200 实测）：<https://github.com/GPUOpen-LibrariesAndSDKs/D3D12MemoryAllocator>、<https://github.com/GPUOpen-LibrariesAndSDKs/D3D12MemoryAllocator/releases/tag/v3.3.1>。

*(入库工作归 `T6-DEP-01`：按 `AGENTS.md` §3 第 7 条从官方源拉取、逐文件核对提交 `effc7adce42a12b4fec956826baaff19d7e26b19` 与 SHA-256，登记入 `third_party/MANIFEST.json` 与 `THIRD_PARTY_NOTICES.txt`，并确认 `shared.exports` 零泄露。)*

### 3.3 源码组织风格

见 §8 **OQ-4**：推荐主体 `src/gpu/d3d12/d3d12.c` 保持纯 C17（使用 Windows SDK 原生 `COBJMACROS`，与 `src/gpu/d3d11/d3d11.c` 和 `src/gpu/vulkan/vulkan.c` 风格一致），仅新增一个极简内部 C++17 包装文件 `src/gpu/d3d12/d3d12_alloc.cpp` 封装 `D3D12MA::Allocator` / `D3D12MA::Allocation` 的 C 接口（与 `third_party/vma_impl.cpp` 模式完全对称）。

---

## 4. 决策 3：资源屏障、描述符堆、根签名、同步与视频互操作

### 4.1 资源状态跟踪与屏障基线

- **基线采用传统 `ID3D12GraphicsCommandList::ResourceBarrier`**：覆盖全部 Windows 10 1809+、Windows 11 与 WARP，无需 Agility SDK；
- **跟踪粒度**：每张纹理维护按 subresource（`mip + layer * mip_levels`）索引的 `D3D12_RESOURCE_STATES` 数组（单 mip 单层纹理采用零分配快路径），每个缓冲维护单一当前状态；
- **批量合并**：在每个 `BEGIN_PASS`、`BEGIN_COMPUTE_PASS`、拷贝段与计算 `DISPATCH` 之前预先扫描即将使用的资源，把所有需要的 `D3D12_RESOURCE_BARRIER_TYPE_TRANSITION` 与 `D3D12_RESOURCE_BARRIER_TYPE_UAV` 合并为单次 `ResourceBarrier` 批调用；
- **Enhanced Barriers（`ID3D12GraphicsCommandList7`）**：需 Agility SDK 或 Win11 22H2+ 驱动支持（[DirectX Specs — Enhanced Barriers](https://microsoft.github.io/DirectX-Specs/d3d/D3D12EnhancedBarriers.html)，2026-12-14 核对），**不**作为 1.0 基线，留作 1.x 可选探测优化。

### 4.2 描述符堆策略（稳态零分配 + 规避 Sampler 2048 硬上限）

D3D12 硬件对 shader-visible 描述符堆有两项硬约束（[Microsoft Learn — Hardware Support](https://learn.microsoft.com/en-us/windows/win32/direct3d12/hardware-support)）：CBV/SRV/UAV 堆在 Tier 1 上限 1,000,000，而 **Sampler 堆在全 Tier 硬件上限仅为 `2,048` 个**。本设计将两类堆彻底解耦：

| 堆类别 | Shader-Visible | 容量与管理策略 | 目的 |
|---|---|---|---|
| **RTV 池 / DSV 池** | 否（CPU-only） | 自由链表块分配（初始 256 / 64 槽，按需扩块） | 纹理/交换链创建时生成持久 RTV / DSV |
| **CBV/SRV/UAV 源描述符池** | 否（CPU-only） | 自由链表块分配（初始 2,048 槽） | 纹理/缓冲创建时预先生成持久 CPU SRV / UAV 描述符，供帧内高速拷贝 |
| **CBV/SRV/UAV 帧环形堆** | **是** | 单一大堆按 `frames_in_flight` 等分（默认每帧 16,384 槽，共 49,152 槽）；帧内线性推进并通过 `CopyDescriptorsSimple` 从 CPU 源池拷贝；`begin_frame` 复用完成帧槽时指针归零 | 稳态帧 **0 次堆分配、0 次 `SetDescriptorHeaps` 切换**；超限时记录并仅在帧边界扩容（极少数单帧溢出时允许当帧切至备用块并在下帧合并扩容） |
| **Sampler 全局去重堆** | **是** | 固定上限 **`2,048`** 槽 + 规范化 `LnvGpuSamplerDesc` 哈希表 + 引用计数 | 相同参数采样器全局复用同一槽位；典型应用仅占 10–50 槽，永不每帧拷贝，从根本上杜绝耗尽 2048 上限；超 2048 种不重复采样器返回 `LNV_ERR_LIMIT_EXCEEDED` |

### 4.3 根签名自动推导与缓存

- 从管线合并后的 4 个绑定组（`LNV_GPU_MAX_BIND_GROUPS = 4`）自动构建 `D3D_ROOT_SIGNATURE_VERSION_1_0`（全驱动与 WARP 通用）：
  - 每个被管线实际用到的 `group` 最多对应 **2 个 Root Descriptor Table**：1 个 CBV/SRV/UAV 范围表（`b#` / `t#` / `u#`）+ 1 个 Sampler 范围表（`s#`），按需设精确 `D3D12_SHADER_VISIBILITY`（单阶段可见优先，跨阶段用 `ALL`）；
  - 最大消耗：`4 groups × 2 tables × 1 DWORD = 8 DWORD`（远低于 D3D12 **64 DWORD** 根签名上限；出处：[Microsoft Learn — Root Signature Limits](https://learn.microsoft.com/en-us/windows/win32/direct3d12/root-signature-limits)，2026-12-14 核对）；
- 将规范化的绑定声明序列哈希，缓存已创建的 `ID3D12RootSignature`，等价布局管线共享同一根签名。

### 4.4 上传、对齐、交换链、帧同步、计时与设备丢失

- **对齐**：`LnvGpuCaps::uniform_offset_alignment = 256`、`storage_offset_alignment = 16`（D3D12 Raw SRV/UAV 要求 16 字节对齐，满足 ≤ 256 契约）；纹理拷贝行距 256 B、偏移 512 B，与 `LNV_GPU_COPY_PITCH_ALIGNMENT` / `LNV_GPU_COPY_OFFSET_ALIGNMENT` 精确一致；
- **交换链**：与 D3D11 共用 DXGI Flip Model 配方：`DXGI_SWAP_EFFECT_FLIP_DISCARD` + `DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT`（`SetMaximumFrameLatency(1)` 接入 `lnv_gpu_swapchain_wait`）+ `DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING`（按 `CheckFeatureSupport` 检测）；`_SRGB` 通过 RTV 格式实现；
- **帧同步**：单一直接队列 `ID3D12CommandQueue` + 每帧槽独立 `ID3D12CommandAllocator` + 单一单调递增 `ID3D12Fence`（`end_frame` 发出 `Signal(fence, frame)`，`completed_frame` 读 `GetCompletedValue()`，`wait_frame` 用事件阻塞）；
- **GPU 计时**：每帧槽配 `ID3D12QueryHeap(D3D12_QUERY_HEAP_TYPE_TIMESTAMP)` + 每帧 READBACK 缓冲（`ResolveQueryData`）+ `ID3D12CommandQueue::GetTimestampFrequency` 换算纳秒；
- **设备丢失与恢复**：检测 `DXGI_ERROR_DEVICE_REMOVED` / `DXGI_ERROR_DEVICE_RESET` / `GetDeviceRemovedReason` 置丢失状态；`device_release` 等待并释放全部 COM 对象与 D3D12MA 分配器，`device_recreate` 按原描述（或宿主新设备）重建，CI 上用 `ID3D12Device5::RemoveDevice` 在 WARP 上真实触发移除并验证恢复。

### 4.5 视频零拷贝互操作（NV12 / P010）

- D3D12 后端实现 `lnv_gpu_texture_import_d3d12_plane`（§6），通过 `D3D12_SHADER_RESOURCE_VIEW_DESC::Texture2D.PlaneSlice = 0 / 1` 零拷贝创建单层 `DXGI_FORMAT_NV12` / `DXGI_FORMAT_P010` 资源的 Y（`R8_UNORM` / `R16_UNORM`）与 UV（`RG8_UNORM` / `RG16_UNORM`）采样视图；
- Media Foundation 播放器在独立 D3D12 设备上的解码路径归属见 §8 **OQ-3**（推荐 `T6-GPU-02` 先交付 D3D12 平面导入原语，MF-D3D12 桥接或 `IMFDXGIDeviceManager` 跨设备共享留后续专项 PR 并登记 `TECH_DEBT`，当前在 D3D12 设备下 MF 播放器安全回退 CPU 上传，零伪实现）。

---

## 5. 决策 4：`tools/shaderc` DXIL（SM 6.0）输出方案

1. **复用锁定版本 DXC `1.9.2609.5`（零新构建期依赖）**：
   - 新增目标格式 `LNV_GPU_SHADER_DXIL`（`gpu.h:120` 已预留）；
   - Profile 映射：`vertex → vs_6_0`、`fragment → ps_6_0`、`compute → cs_6_0`；
   - 编译参数：`["-HV", "2018", "-WX", "-O3", "-Qstrip_debug", "-Qstrip_reflect", "-Qstrip_priv"]`（保持与 FXC 相同的 HLSL 2018 语义与确定性字节输出）。
2. **DXIL 签名实测核验（2026-12-14 实跑锁定工具链）**：
   - 在无 `dxil.dll`（按 `tools/shaderc/toolchain.json` 提取的 `dxc-1.9.2609/bin/x64/` 仅含 `dxc.exe` 与 `dxcompiler.dll`，本机 Windows SDK 目录亦无 `dxil.dll`）的环境下实跑上述命令编译 `vs_6_0`：返回码 `0`、零警告、生成 `1,608 B` 容器且 DXBC 头 16 字节校验签名非零（`DXC 1.9` 已内建微软 2024 年开源的 DXIL 校验哈希）；
   - **实现期门禁**：`T6-GPU-02` 首步必须在 Windows CI（WARP）与本机 RTX 4070 零售环境（不开 Developer Mode / 实验模式）下用 `ID3D12Device::CreateGraphicsPipelineState` 实测加载上述 DXIL；若遇旧版 Windows 10 `d3d12.dll` 拒收，则回退为由 `tools/shaderc/fetch_toolchain.py` 从同一官方 `dxc_2026_09_29.zip` 额外提取 `bin/x64/dxil.dll`（仍归构建期工具，仓库不收录、不随应用分发，符合 `LICENSE-MS.txt` 仅在 Windows 上安装使用的条款）。
3. **按后端开关裁剪内置 DXIL 字节码（对齐 PR #213）**：
   - `shaderc.py` 生成的头文件用 `#if !LNV_SHADER_PRUNE_ || defined(LNV_GPU_HAS_D3D12)` 包裹 DXIL 字节数组与 `case LNV_GPU_SHADER_DXIL:` 分支；`LNV_GPU_D3D12=OFF` 时零字节编入；
   - `tools/checks/generated.json` 与 Windows CI 自动重新生成并逐字节比对。

---

## 6. 决策 5：`include/lunivect/gpu_d3d12.h` 嵌入宿主状态契约（R-13）

对齐 `docs/architecture/05-context-and-embedding.md` §3–§4.1 与 `include/lunivect/gpu_vulkan.h` / `gpu_d3d11.h`：

### 6.1 头文件隔离与接口草案

- 仅前向声明 `struct ID3D12Device;`、`struct ID3D12CommandQueue;`、`struct ID3D12GraphicsCommandList;`、`struct ID3D12Resource;`、`struct ID3D12DescriptorHeap;`，**不拉入 `<d3d12.h>` 或 `<windows.h>`**；资源状态使用 `uint32_t`（对应 `D3D12_RESOURCE_STATES` 枚举位值），保持与 `gpu_d3d11.h` 一致的零 OS 头污染；

```c
/* include/lunivect/gpu_d3d12.h (outline; finalized in T6-GPU-02, @stability stable except plane import) */
typedef struct LnvGpuD3D12Import {
    uint32_t size;                     /* = sizeof(LnvGpuD3D12Import) */
    struct ID3D12Device *device;       /* borrowed; AddRef'd while imported, Release'd on destroy/lost */
    uint32_t node_mask;                /* 0 = default single-GPU node (1u) */
    uint32_t flags;                    /* reserved, must be 0 in 1.0 */
} LnvGpuD3D12Import;

LNV_API LnvResult lnv_gpu_device_import_d3d12(LnvContext *ctx, const LnvGpuD3D12Import *import,
                                              const LnvGpuDeviceDesc *desc, LnvGpuDevice **out_device);
LNV_API LnvResult lnv_gpu_device_restore_d3d12(LnvGpuDevice *device, const LnvGpuD3D12Import *import);

/* Called once per frame after begin_frame and before the first submit; cmd_list stays open outside any pass. */
LNV_API LnvResult lnv_gpu_d3d12_set_command_list(LnvGpuDevice *device, struct ID3D12GraphicsCommandList *cmd_list);

typedef struct LnvGpuD3D12ResourceImport {
    uint32_t size;                     /* = sizeof(LnvGpuD3D12ResourceImport) */
    struct ID3D12Resource *resource;   /* borrowed 2D single-layer single-sample texture; AddRef'd until retire */
    LnvGpuFormat format;               /* must match resource's DXGI_FORMAT */
    uint32_t width, height;
    uint32_t mip_levels;               /* 0 = 1 */
    LnvGpuTextureUsage usage;
    uint32_t initial_state;            /* D3D12_RESOURCE_STATES assumed at start of each lnv_gpu_submit */
    uint32_t final_state;              /* D3D12_RESOURCE_STATES restored before lnv_gpu_submit returns */
    const char *debug_name;
} LnvGpuD3D12ResourceImport;

LNV_API LnvResult lnv_gpu_texture_import_d3d12(LnvGpuDevice *device, const LnvGpuD3D12ResourceImport *import,
                                               LnvGpuTexture *out_texture);

/* @stability experimental: NV12/P010 planar SRV zero-copy import */
typedef struct LnvGpuD3D12PlaneImport {
    uint32_t size;                     /* = sizeof(LnvGpuD3D12PlaneImport) */
    struct ID3D12Resource *resource;   /* borrowed 1-slice NV12 or P010 resource */
    LnvGpuFormat view_format;          /* plane 0: R8/R16_UNORM; plane 1: RG8/RG16_UNORM */
    uint32_t plane_index;              /* 0 (Y) or 1 (UV) */
    uint32_t initial_state;            /* D3D12_RESOURCE_STATES */
    uint32_t final_state;              /* D3D12_RESOURCE_STATES */
    const char *debug_name;
} LnvGpuD3D12PlaneImport;

LNV_API LnvResult lnv_gpu_texture_import_d3d12_plane(LnvGpuDevice *device, const LnvGpuD3D12PlaneImport *import,
                                                     LnvGpuTexture *out_texture);

LNV_API struct ID3D12Device *lnv_gpu_d3d12_device(const LnvGpuDevice *device);
LNV_API struct ID3D12CommandQueue *lnv_gpu_d3d12_command_queue(const LnvGpuDevice *device); /* NULL when imported */
```

### 6.2 宿主状态与所有权契约（R-13）

1. **队列与完成所有权**：与 `gpu_vulkan.h` 完全同构——嵌入模式下 Lunivect **绝不创建队列、绝不提交命令列表、绝不 `Close` 宿主命令列表、绝不阻塞等待**；宿主提交后通过既有 `lnv_gpu_frame_completed(device, frame)` 报告完成；交换链归宿主管理（`lnv_gpu_swapchain_create` 返回 `LNV_ERR_UNSUPPORTED`）。
2. **命令列表状态契约（与 D3D11 的关键区别）**：
   - D3D12 的 `ID3D12GraphicsCommandList` 不提供读取当前绑定状态（描述符堆、根签名、PSO、视口/裁剪、图元拓扑）的 API，因此 Lunivect 无法像 D3D11 那样自动“读取→恢复”命令列表状态；
   - 契约明示：在 `lnv_gpu_submit` 向宿主 `cmd_list` 录制期间，Lunivect 会调用 `SetDescriptorHeaps`（切至 Lunivect 自有 CBV/SRV/UAV + Sampler 堆）、`SetGraphicsRootSignature` / `SetComputeRootSignature`、`SetPipelineState`、`IASetPrimitiveTopology`、`RSSetViewports`、`RSSetScissorRects`、`OMSetRenderTargets`、`OMSetStencilRef`；**宿主在 Lunivect 录制返回后、再次执行自身绘制前，须重新绑定自身描述符堆与管线状态**（与 Vulkan 嵌入契约一致；是否在 1.0 支持宿主提供 shader-visible 描述符堆切片以消除 `SetDescriptorHeaps` 切堆见 §8 **OQ-2**）；
   - **资源状态严格守恒**：所有经 `lnv_gpu_texture_import_d3d12` / `lnv_gpu_texture_import_d3d12_plane` 导入的宿主资源，在每次 `lnv_gpu_submit` 结束前必定通过 `ResourceBarrier` 精确恢复到 `final_state`（由 `gpu.d3d12.embed_d3d12` 配合 D3D12 调试层验证零状态不匹配警告）。
3. **设备丢失与 COM 引用守恒**：
   - `lnv_gpu_device_lost` 立即释放全部 Lunivect 持有的内部资源、D3D12MA 分配器及对宿主 `ID3D12Device` 的 COM 引用（验证引用计数精确回落），宿主可安全销毁旧设备并调用 `lnv_gpu_device_restore_d3d12` 注入新设备；
   - 宿主须保证在 `lnv_gpu_device_destroy` 之前不销毁传入的 `ID3D12Device`，且在销毁前保证 GPU 已完成所有引用 Lunivect 资源的提交。

---

## 7. 备选方案对比、后果与验证计划

### 7.1 备选方案汇总

| 决策点 | 备选方案 | 为何未选 |
|---|---|---|
| 显存分配 | 纯 `CreateCommittedResource` | 小资源碎片与堆开销严重，不适合 UI + 3D 混合场景 |
| 显存分配 | 自研 TLSF 子分配器 | Tier 1/2 堆分类、预算查询与对齐边角维护成本高，D3D12MA 仅 2 文件 MIT 许可且与 VMA 同源 |
| 资源屏障 | 强制 Enhanced Barriers + 捆绑 Agility SDK | 引入闭源微软 `D3D12Core.dll` 再分发文件与额外安装路径配置，且老驱动/精简环境风险更高 |
| Windows `AUTO` 默认 | 默认改选 D3D12 | 对纯 2D UI 收益有限，且会增加低端老核显驱动风险并破坏现有 MF D3D11VA 零拷贝默认路径 |
| 嵌入命令列表 | Lunivect 自建队列并靠共享围栏同步 | 破坏宿主帧调度与单队列提交顺序，与 `gpu_vulkan.h` 模型割裂 |

### 7.2 后果

- **正面**：D3D12 零外部运行时 DLL、与 VMA/Vulkan 后端高度同构、无缝接入 Render3D 与计算管线、内置着色器按开关裁剪、完全满足 R-13 嵌入契约；
- **代价**：新增约 2 文件 MIT 依赖 `D3D12MA`（仅 Windows `LNV_GPU_D3D12=ON` 编译）、`tools/shaderc` 增加 DXIL 输出与体积微增（关闭 `LNV_GPU_D3D12=OFF` 时完全剔除）、嵌入宿主在 Lunivect 录制后需重绑自身描述符堆与管线状态。

### 7.3 验证计划（在 `T6-DEP-01` 与 `T6-GPU-02` 落地）

1. **Windows CI（WARP + D3D12 调试层）**：
   - 跑通全部通用 `gpu.d3d12.*`（含 `RFC-0022` 深度/反向 Z/MSAA/Cube/`2D_ARRAY` RT/计算/间接绘制/B-01–B-10）、全部 2D/Text/UI/YUV Golden 与 Phase 6 3D Golden（与 D3D11/Vulkan 参考图最大像素差在阈值内）；
   - `gpu.d3d12.embed_d3d12` 与 `examples/embed-d3d12`：宿主自建 D3D12 设备、命令队列、命令列表与目标纹理，验证状态交接、COM 引用计数归零与像素正确；
   - `gpu.d3d12.device_removed`：在 WARP 上用 `ID3D12Device5::RemoveDevice` 真实移除设备并验证 `lnv_gpu_device_recover` 与 `lnv_gpu_device_restore_d3d12`；
   - 调试层零错误零警告（在可启用设备上另跑 GPU-Based Validation 回归）；
   - `LNV_GPU_D3D12=OFF` 零链接正反证守卫与 `shared.exports` 零泄露；
   - 10 万帧临时资源无泄漏与稳态帧零堆分配（计数分配器经 `D3D12MA::ALLOCATION_CALLBACKS` 覆盖 D3D12MA 自身 CPU 分配）。
2. **本机硬件回归（RTX 4070）**：实测硬件 D3D12 渲染、DXC 1.9.2609 无 `dxil.dll` 零售 PSO 加载、240 Hz 呈现与帧时间对比（同时补齐 `ADR-0003` 遗留的 D3D11 vs D3D12 帧时间对照数据）。

---

## 8. 待架构师定案的未决问题（OQ-1 至 OQ-4）

1. **OQ-1：`LNV_GPU_D3D12` 在 Windows 上的 CMake 默认值**
   - **方案 A（推荐）**：Windows 默认 `ON`（与 `LNV_GPU_VULKAN` 一致，用户无需额外配置即可使用 D3D12 与 Render3D；`T6-GPU-02` 同 PR 用 `map_size_breakdown.py` 实测体积增量、按 `DECISIONS.md` 2026-12-14 调整 `B-SIZE` 回归上限并说明原因，同时 CI 保留 `LNV_GPU_D3D12=OFF` 零链接守卫）。
   - **方案 B**：默认 `OFF`，仅 CI 矩阵与 3D 预设显式打开。
2. **OQ-2：`gpu_d3d12.h` 嵌入描述符堆的 1.0 范围**
   - **方案 A（推荐）**：1.0 仅实现“Lunivect 自有描述符堆 + 契约明确宿主后续重绑自身堆与管线状态”（实现简洁、测试边界清晰、与 `gpu_vulkan.h` 同构）；`LnvGpuD3D12Import` 首字段带 `uint32_t size`，1.x 若有引擎宿主提出零切堆需求，再增量追加可选 `host_srv_heap` 切片字段与相应标志位。
   - **方案 B**：在 1.0（`T6-GPU-02`）一次性实现“自有堆 + 宿主提供 shader-visible 堆切片”双模式。
3. **OQ-3：Media Foundation 播放器在独立 D3D12 设备上的视频解码路径**
   - **方案 A（推荐）**：`T6-GPU-02` 交付 `lnv_gpu_texture_import_d3d12_plane` 零拷贝原语；Media Foundation 播放器在独立 D3D12 设备下先走既有 CPU 上传回退路径（诚实标注于 `feature-matrix.md`），将 MF→D3D12 跨设备 DXGI 共享纹理（或 D3D11On12）零拷贝登记为 `TECH_DEBT` 留后续专项 PR，避免拖慢 D3D12 后端主线。
   - **方案 B**：在 `T6-GPU-02` 同步完成 MF→D3D12 共享句柄零拷贝视频路径。
4. **OQ-4：`src/gpu/d3d12/` 源码实现语言组织**
   - **方案 A（推荐）**：主体 `src/gpu/d3d12/d3d12.c` 用纯 C17（`COBJMACROS`）编写，仅用单个极简 `src/gpu/d3d12/d3d12_alloc.cpp` 封装 D3D12MA，与 `d3d11.c` / `vulkan.c` 保持统一风格。
   - **方案 B**：整个后端用内部 C++17 翻译单元 `src/gpu/d3d12/d3d12.cpp` 实现（对外仍暴露纯 C SPI，减少 `COBJMACROS` 样板代码并直接调用 D3D12MA 与 COM 接口）。
