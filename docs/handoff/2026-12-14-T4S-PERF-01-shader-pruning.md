# 交接记录：T4S-PERF-01 — 按启用 GPU 后端裁剪内置着色器字节码

- **日期**：2026-12-14
- **开发者**：Neon
- **任务**：按 PR `#211` 报告 §4 发现，对 `tools/shaderc` 生成的内置着色器按启用后端条件编译裁剪（纯内部改动，不触碰公共 API/ABI）
- **状态**：`in progress`（本机 `win-msvc-release` 双后端与 `LNV_GPU_VULKAN=OFF` 单后端测试与 `/MAP` 体积复测全绿，待 CI 全平台与 Claude 审查）

## 本次改动

1. **公开已有后端开关宏（`src/gpu/CMakeLists.txt`）**：
   - 在 `lnv_gpu_setup()` 中将既有宏 `LNV_GPU_HAS_D3D11=1`、`LNV_GPU_HAS_VULKAN=1`、`LNV_GPU_HAS_METAL=1` 由 `PRIVATE` 调整为 `PUBLIC`，使 `lunivect_render2d`、`lunivect` 共享库、示例、测试及安装后 SDK 消费者与 GPU 后端配置自动保持一致（合并发行版 `lunivect_config.h` 原本已定义这些宏）。
2. **`tools/shaderc/shaderc.py` 生成后端条件编译守卫并重生成全部 5 份着色器头**：
   - 生成头顶部定义局部宏 `LNV_SHADER_PRUNE_`（当 `LNV_GPU_HAS_D3D11`/`VULKAN`/`METAL` 任一定义时为 `1`，否则为 `0` 保留全格式兼容自定义后端与独立编译），文件末尾 `#undef LNV_SHADER_PRUNE_` 不污染调用方命名空间；
   - `_dxbc` / `_spirv` / `_msl` 静态字节数组及 `switch (format)` 分支均按 `#if !LNV_SHADER_PRUNE_ || defined(LNV_GPU_HAS_...)` 裁剪；
   - `lnv_r2d_custom_shader_<name>` 改为按启用的格式紧缩写入 `out_frags[0..n-1]` 并设置精确 `fragment_count = n`；
   - 使用锁定工具链（`fxc` + `DXC 1.9.2609` + `SPIRV-Cross vulkan-sdk-1.4.363.0`）重生成 `tests/gpu/shaders/generated/basic.h`、`examples/hello-quad/shaders/generated/quad.h`、`src/render2d/shaders/generated/render2d.h`、`src/render2d/shaders/generated/render2d_yuv.h`、`tests/render2d/shaders/generated/r2d_test_custom.h`（全部字节码零变动）。
3. **测试覆盖**：
   - `tools/shaderc/test_shaderc.py`：新增 `test_emit_entry_has_backend_prune_guards` 验证生成守卫；
   - `tests/gpu/test_render.c`：新增 `gpu.<backend>.shader_format_pruning`（覆盖 D3D11 / Vulkan / Metal 及 `amal.gpu.*`），验证启用格式非空返回 `true`、禁用格式返回 `false` 且 `code == NULL, code_size == 0`。

## 裁剪前后 `hello-quad.exe` 体积实测（MSVC Release `/MAP` + `map_size_breakdown.py`）

| 构建配置 | 裁剪前（`f0695900`） | 裁剪后 | 差值 | 裁剪后着色器 `.rdata`（DXBC / SPIR-V / MSL） |
|---|---:|---:|---:|---|
| 默认双后端（D3D11 + Vulkan） | `4,442,624 B`（`4.24 MiB`） | **`4,335,104 B`（`4.13 MiB`）** | **`-107,520 B`（`-105.0 KiB`，`-2.42%`）** | `51,152 B` / `82,720 B` / **`0 B`** |
| D3D11-only（`LNV_GPU_VULKAN=OFF`） | `4,302,336 B`（`4.10 MiB`） | **`4,111,872 B`（`3.92 MiB`）** | **`-190,464 B`（`-186.0 KiB`，`-4.43%`）** | `51,136 B` / **`0 B`** / **`0 B`** |

（`.text` 与 `.rdata` 均 0 未归因字节。）

## 本地验证

- `python tools/shaderc/test_shaderc.py`（带锁定工具链）：27/27 通过；`tools/shaderc/validate.py` 提取全部 5 份头文件通过。
- `win-msvc-release`（双后端，含 `LNV_TEST_VK_HARDWARE=1`）：`gpu.*`（含 `shader_format_pruning`）、`render2d.*`（含 `custom_shaders`）、`golden.common`、`golden.d3d11`、`shared.exports`、`amal.core.*`、`amal.gpu.*`、`amal.render2d.*`、`amal.reproducible.*`、`amal.full.smoke` 全部通过（`golden.vulkan` 本机 RTX 4070 29/30，唯一差在已知硬件 vs lavapipe 线宽子像素的 `g2d_scene_100`，待 CI lavapipe 全量复核）。
- `LNV_GPU_VULKAN=OFF` 单后端 Release：`golden.d3d11`、`gpu.d3d11`（实测 `shader_format_pruning` 同时拒绝 SPIR-V 与 MSL）、`render2d.d3d11`（实测 `custom_shaders` 单格式）3/3 通过。
- Linux（仅 SPIR-V）与 macOS（仅 MSL）验证范围：`implemented (untested on Linux/macOS)`，待 CI 实测。
