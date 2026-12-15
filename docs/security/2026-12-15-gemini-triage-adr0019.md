# 规范核实记录：ADR-0019（Direct3D 12 后端，2026-12-15，`T6-ADR-01b`）

> 规则：逐条对照 Microsoft Learn / DirectX-Specs 官方规范与仓内头文件（`include/lunivect/gpu.h`、`gpu_d3d11.h`、`gpu_vulkan.h`、`docs/architecture/05-context-and-embedding.md`、`docs/rfc/0022-gpu-extensions-and-backend-fit.md`）核验 `25-review-adr0019.md` 的 14 项发现；原始报告不入库。

| 编号 | 来源 | 结论 | 核实级别 | 官方规范 / 仓内依据 | ADR-0019 修订位置 |
|---|---|---|---|---|---|
| D12-01 | `25#1` | 确认 | 高 | DirectX-Specs Resource Binding：`D3D12_ROOT_DESCRIPTOR_TABLE` 必须指向堆内连续区间且偏移静态固定；`render2d.hlsl` 同组含 `s0`/`s1`，与全局去重 Sampler 堆矛盾 | §4.3、§8.2 `Rev-OQ-2`（改为每声明 `(stage, s#)` 1 个单描述符 Root Table，最坏 40 DWORD ≤ 64 DWORD） |
| D12-02 | `25#2` | 确认 | 高 | `include/lunivect/gpu.h` 允许 VS/PS 复用同一 `slot`；Microsoft Learn Creating a Root Signature 禁止共享可见性（含 `ALL`）范围寄存器重叠 | §4.3（CBV/SRV/UAV 表按 `(group, stage)` 拆分并设精确 `VERTEX`/`PIXEL` 可见性，最多 8 表 = 8 DWORD） |
| D12-03 | `25#3` | 确认 | 高 | Microsoft Learn Subresources：完整公式 `MipSlice + (ArraySlice * MipLevels) + (PlaneSlice * MipLevels * ArraySize)`，平面数经 `D3D12_FEATURE_FORMAT_INFO` 查询；`RFC-0022` 含双平面深度+模板及 `NV12`/`P010` | §4.1、§6.1、§6.2（数组长 `mip * array * plane`，平面导入仅转对应 `plane_index` 单 subresource，禁用 `ALL_SUBRESOURCES`） |
| D12-04 | `25#4` | 确认 | 高 | Microsoft Learn `D3D12_FEATURE_DATA_SHADER_MODEL`：FL 11_0（含早期 12_0 驱动）不自动保证 SM 6.0，须显式调用 `CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL)` | §2.2、§6.1（自建适配器筛选与嵌入导入均强制校验 `HighestShaderModel >= D3D_SHADER_MODEL_6_0`） |
| D12-05 | `25#5` | 确认 | 中 | Microsoft Learn `ID3D12CommandQueue::GetTimestampFrequency` 仅在队列接口存在；嵌入模式无内部队列 | §4.4、§6.1、§8.2 `Rev-OQ-1`（嵌入模式默认 `timestamp_queries = false`，提供可选 `timestamp_frequency` 字段由架构师定案） |
| D12-06 | `25#6` | 确认 | 中 | Microsoft Learn `CopyDescriptorsSimple` 仅支持单一连续源；`gpu.h` / `RFC-0022` Rev 2 支持动态偏移 CBV、`STORAGE_BUFFER_*` 区间与 `(mip_level, array_layer)` 只写 `STORAGE_TEXTURE` UAV | §4.2（区分静态整图 SRV 经 `CopyDescriptors`/逐槽拷贝，动态视图直接在帧环形槽调用 `Create*View` 写入） |
| D12-07 | `25#7` | 确认 | 中 | Microsoft Learn `DXGI_SWAP_CHAIN_DESC1`：Flip Model 禁止 `_SRGB` 资源格式，宿主只能建 `RGBA8_UNORM`/`BGRA8_UNORM` 配 `_SRGB` RTV | §6.1（允许 `RGBA8_UNORM`/`BGRA8_UNORM` 资源配合 `*_UNORM_SRGB` 导入，并补齐 `GetDesc()` 维度/样本/标志校验） |
| D12-08 | `25#8` | 确认 | 中 | `docs/architecture/05-context-and-embedding.md:174` 原文声称“结束时恢复宿主的描述符堆绑定”，与 D3D12 无 Get 接口的现实及 ADR-0019 §6.2 矛盾 | 同步修订 `docs/architecture/05-context-and-embedding.md` §4.1 D3D12 行，并在 §6.2 注明 |
| D12-09 | `25#9` | 确认 | 中 | D3D12MA `ALLOCATOR_DESC::pAdapter` 必填；Microsoft Learn `CreatePlacedResource` 要求 Placed RT/DS 首次使用前须经 Clear/Copy/`DiscardResource` 初始化 | §3.1、§6.2（嵌入模式经 `GetAdapterLuid` + `EnumAdapterByLuid` 获取适配器；Placed RT/DS 记录 `initialized` 位，首次非 Clear 通道自动插 `DiscardResource`） |
| D12-10 | `25#10` | 确认 | 中 | Microsoft Learn Using Resource Barriers / `CreatePlacedResource`：MSAA Resolve、Present、只读深度组合、`UPLOAD`/`READBACK` 堆状态不可转换 | §4.1（补齐上述 4 条完整状态转换与不可变堆不变量） |
| D12-11 | `25#11` | 确认 | 中 | `include/lunivect/gpu_vulkan.h:55-63,79-80` 与 D3D12 屏障规则：单帧多次 `submit` 状态衔接与漏设命令列表错误码未定义 | §6.1、§6.2（允许帧内切换命令列表，漏设返回 `LNV_ERR_PRECONDITION`；多次 `submit` 下 `initial_state != final_state` 由宿主衔接） |
| D12-12 | `25#12` | 确认 | 低 | Microsoft Learn Hardware Support：Tier 1 全堆（及 Tier 2 CBV/UAV）描述符表不得含未初始化空洞 | §4.2、§4.3（仅按实际声明寄存器分段生成无空洞 range，未绑定声明槽填 Null Descriptor） |
| D12-13 | `25#13` | 确认 | 低 | Microsoft Learn `ID3D12Device5::RemoveDevice`：最低受支持系统为 Windows 10 Build 20348，高于 §2.1 的 Win10 1809 基线 | §4.4、§7.3（公共 `simulate_loss` 走跨版本软件置位，`RemoveDevice` 仅在支持的 CI 环境运行，旧系统优雅跳过） |
| D12-14 | `25#14` | 确认 | 低 | `include/lunivect/gpu_d3d11.h:59,82` 与 `gpu_metal.h:68` 采用 `*TextureImport`/`*TexturePlaneImport` 命名；`RFC-0021` 要求冻结 `*_SIZE_1_0` | §6.1（统一命名为 `LnvGpuD3D12TextureImport`/`LnvGpuD3D12TexturePlaneImport`，写明 `node_mask` 校验错误码及冻结常量/Doxygen 要求） |
