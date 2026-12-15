# 2026-12-15 Gemini 审计核实记录 — GPU（`07-gpu` 与 `28-audit-error-paths` GPU 条目）

> 对应任务：`T5-QA-01`（批次 B：GPU 模块核实与高/中危修复）
> 审计来源：`07-gpu.md`（18 项：高危 4 项、中危 8 项、低危 6 项）与 `28-audit-error-paths.md`（GPU 相关 4 项：`#9`、`#14`、`#23`、`#36` GPU 部分）
> 核实者：Neon（2026-12-15）
> 对应 PR：`neon/T5-QA-01-gpu`

---

## 1. 核实总表（高危 + 中危，共 13 项，全部真实问题，本 PR 全部修复）

| 编号 | 来源 | 严重 | 位置 | 结论 | KI | 状态（AGENTS §6） |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| G-01 | `07#1` | 高 | `src/gpu/common/swapchain.c:121-144`、`device.c`、`gpu_internal.h` | 真实问题（UAF / 违背 `gpu.h` 借用 `surface` 契约；帧内销毁未使在用命令缓冲失效） | KI-152 | implemented (tested on Windows ASan mock/D3D11/Vulkan; Metal/Wayland untested locally) |
| G-02 | `07#2` | 高 | `src/gpu/vulkan/vulkan.c` `lnv_vk_swapchain_build_` / `acquire` / `present` | 真实问题（`LNV_VK_MAX_SC_IMAGES=8` 放行 `VK_INCOMPLETE` 致堆越界读写） | KI-153 | implemented (tested on Windows ASan Vulkan; >8-image WSI untested locally) |
| G-03 | `07#3` | 高 | `src/gpu/metal/metal.m` `lnv_mtl_poll_` / `wait_frame` / `buffer_read` / `execute` / `*_create` | 真实问题（GPU 故障后仍推进 `d->completed`，吞掉设备丢失并返回垃圾回读） | KI-154 | implemented (untested on macOS locally; CI macOS runner validates build/tests) |
| G-04 | `07#4` / `28#9` | 高 | `src/gpu/vulkan/vulkan.c` `lnv_vk_execute` / `lnv_vk_emit_inits_` | 真实问题（动态渲染通道内 OOM 未调 `end_rendering` 即插屏障/提交残缺 CB，并丢失未提交 `d->inits`） | KI-155 | implemented (tested on Windows ASan Vulkan) |
| G-05 | `07#5` | 中 | `src/gpu/vulkan/vulkan.c` `lnv_vk_swapchain_build_` / `acquire` / `add_wait_` / `submit_cb_` | 真实问题（`OUT_OF_DATE` / 未呈现帧 / 超 8 交换链导致二进制信号量以 signaled 状态复用） | KI-156 | implemented (tested on Windows ASan Vulkan Path B) |
| G-06 | `07#6` | 中 | `src/gpu/d3d11/d3d11.c` `lnv_d3d_copy_to_readback_` / `lnv_d3d_buffer_read` | 真实问题（`GPU->RB` 后接 `UPLOAD->RB` 乱序覆盖；未读取时 staging 无限累积；`Map` 失败清掉剩余项） | KI-157 | implemented (tested on Windows ASan D3D11) |
| G-07 | `07#7` | 中 | `src/gpu/d3d11/d3d11.c` `lnv_d3d_swapchain_wait`、`src/gpu/metal/metal.m` `lnv_mtl_swapchain_wait` | 真实问题（`timeout_ns = INT64_MAX` 有符号 64 位整数溢出） | KI-158 | implemented (D3D11 tested on Windows ASan; Metal untested on macOS locally) |
| G-08 | `07#8` | 中 | `src/gpu/vulkan/vulkan.c` Android AHB 导入、`lnv_vk_transition_`、`lnv_vk_release_device_` | 真实问题（AHB 独占图像缺少 `FOREIGN`/`EXTERNAL` 队列族所有权获取屏障；设备丢失未清理 `ahb_ext`/`foreign_ext`/函数指针） | KI-159 | implemented (untested on Android locally) |
| G-09 | `07#9` | 中 | `src/gpu/common/device.c` `lnv_gpu_submit` | 真实问题（后端 `execute` 失败仍清空 `device->pending` 并累加 `diag_submits`/`diag_draws`） | KI-160 | implemented (tested on Windows ASan mock) |
| G-10 | `07#10` / `28#14` | 中/高 | `src/gpu/d3d11/d3d11.c` `lnv_d3d_upload_twin_` / `apply_bindings_` / `before_draw_` / `execute` | 真实问题（`CreateBuffer` 失败返回 `NULL` 未检查，向 D3D11 绑定空指针并静默返回 `LNV_OK`） | KI-161 | implemented (tested on Windows ASan D3D11) |
| G-11 | `07#11` | 中 | `src/gpu/common/swapchain.c` `lnv_gpu_swapchain_resize`、`src/gpu/d3d11/d3d11.c` `lnv_d3d_swapchain_resize` | 真实问题（未拦截帧内 resize；`ResizeBuffers` 失败前覆写宽高；嵌入 `preserve_state` 未保存/恢复宿主 OM 状态） | KI-162 | implemented (tested on Windows ASan mock/D3D11) |
| G-12 | `07#12` | 中 | `src/gpu/common/device.c` `lnv_gpu_collect_`、`src/gpu/common/resources.c` `lnv_gpu_resources_release_all_` | 真实问题（日志/销毁回调重入导致重复释放或抹掉新退休对象） | KI-163 | implemented (tested on Windows ASan mock) |
| G-13 | `28#23` | 中 | `src/gpu/vulkan/vulkan.c` `lnv_vk_note_imported_` / `lnv_vk_transition_` | 真实问题（`imported_used` 扩容失败仍改写布局并发出转换屏障，末尾漏还原 `import_final`） | KI-164 | implemented (tested on Windows ASan Vulkan) |

---

## 2. 低危条目登记与修复（G-14 至 G-20，低危收尾批次）

| 编号 | 来源 | 严重 | 摘要 | KI | 状态（AGENTS §6） |
| :--- | :--- | :--- | :--- | :--- | :--- |
| G-14 | `07#13` | 低 | Vulkan 实例/物理设备/队列族/设备扩展枚举改两段式动态分配并重试 `VK_INCOMPLETE` | KI-165 | implemented (tested on Windows ASan Vulkan; Linux/Android untested locally) |
| G-15 | `07#14` | 低 | `READBACK` 缓冲 `last_write_frame` 改为提交成功后按 `cmd->readback_writes` 写入 | KI-166 | implemented (tested on Windows ASan mock) |
| G-16 | `07#15` | 低 | `lnv_gpu_frame_completed`/`buffer_desc`/`texture_desc` 补属主线程校验及 `gpu.h` 注释 | KI-167 | implemented (tested on Windows ASan mock) |
| G-17 | `07#16` | 低 | 三后端纹理导入 mip 上限、Metal `Memoryless` 拦截、D3D11/Vulkan 宿主调试名保护与平面去重命名 | KI-168 | implemented (D3D11/Vulkan tested on Windows ASan; Metal untested on macOS locally) |
| G-18 | `07#17` | 低 | 32 位平台纹理上传 `lnv_gpu_src_span_overflow_` 拦截 `(size_t)y * row_pitch` 指针偏移溢出 | KI-169 | implemented (tested on Windows x64 ASan; 32-bit target untested locally) |
| G-19 | `07#18` | 低 | `lnv_gpu_frame_alloc` 在 `end_frame` 立即释放上传块句柄并在复用槽位时分配新代际句柄（稳态 0 堆分配） | KI-170 | implemented (tested on Windows ASan mock) |
| G-20 | `28#36` (GPU) | 低 | Vulkan 其余固定枚举栈缓冲（实例扩展/层、物理设备、队列族）与 D3D11 CPU 镜像缓冲 `SIZE_MAX` 校验一并收尾 | KI-165 | implemented (tested on Windows ASan D3D11/Vulkan) |

---

## 3. 关键修复与测试证据

- **Mock 公共层（`tests/gpu/test_gpu.c` `gpu.frames.qa_audit_regressions`）**：
  - 修复前运行失败 13 处断言（`KI-152` 延迟销毁与帧内失效、`KI-160` 失败提交丢 `pending` 与计数器膨胀、`KI-162` 帧内 resize 放行、`KI-163` 泄漏日志重入 `double_destroys=1` 与 `collect_` 重入丢失新退休缓冲）。
  - 修复后全部通过（含更新后的 `gpu.frames.swapchain` 同步释放断言）。
- **D3D11（`tests/gpu/test_d3d11.c` `gpu.d3d11.qa_audit_regressions`）**：
  - 修复前运行失败 17 处断言（`GPU->RB` 后接 `UPLOAD->RB` 读回 `0xAA` 而非 `0xBB`；64 帧未读回读累积导致 `live_bytes` 线性增长）。
  - 修复后在 `ID3D11InfoQueue` 零警告门禁与 `LnvTrackingAllocator` 零泄漏检查下全部通过，并覆盖 `INT64_MAX` 超时无符号换算。
- **Vulkan（`tests/gpu/test_vulkan.c` `gpu.vulkan.qa_audit_regressions`）**：
  - 覆盖 `KI-155`（渲染通道内 `lnv_vk_bind_sets_` 描述符池分配 OOM：闭合 `end_rendering`、不提交残缺 CB、保留未提交的 `initial_data` 供后续提交成功上传）与 `KI-156` 路径 B（连续 6 帧 `acquire` 不 `present` 重建并回收信号量，零额外警告/验证错误）。
- **未在本机实测的平台路径（按 AGENTS §6 如实标注）**：
  - Metal（`KI-154`、`KI-158` Metal 分支）：`implemented (untested on macOS locally)`，由 CI macOS 任务验证编译与测试。
  - Android AHB（`KI-159`）：`implemented (untested on Android locally)`，代码受 `#if LNV_VK_HAS_ANDROID_AHB` 保护。
