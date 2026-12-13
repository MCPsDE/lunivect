# 2026-12-13 · T4S-API-01（第 3 部分：全部 41 份公共文件 `@stability` 标注、`gpu_d3d11.h` 宿主契约与 OQ-6 报错文案）

- **状态**：`implemented (tested on Windows win-clang-debug + metagen/check_repo; CI pending)`
- **分支**：`neon/T4S-API-01-stability-annotations`（基于 `main` `3d3ccf7`）
- **依据**：`specs/1.0-stable-scope.md`（Accepted，PR #177）、`docs/adr/0018-abi-gate-sdk-and-amalgamation.md`（Accepted，PR #180）、PR `#175` 审查跟进

## 改动摘要

1. **41 份公共文件 `@stability` 标注全覆盖（按 `specs/1.0-stable-scope.md` §3–§4）**：
   - 28 份纯 `stable` 文件补齐文件级 `@stability stable` 并将既有 Phase 2/3 `@stability experimental` 晋升为 `@stability stable`；
   - 4 份纯 `experimental` 文件（`backend/gpu.h`、`media.h`、`media_ui.h`、`game2d.h`）统一在文件头标明 `@stability experimental`；
   - 9 份混合头文件（`platform.h`、`gpu.h`、`gpu_d3d11.h`、`gpu_vulkan.h`、`render2d.h`、`animation.h`、`ui.h`、`ui_widgets.h`、`audio.h`）按分节/逐声明精确划分：
     - `audio.h`（OQ-2）：按基础播放/时钟/总线/EQ/限幅/FFT tap（37 函数 `stable`）与 Stretch/Waveform/BPM（9 函数 `experimental`）清晰分节，将 `LnvAudioWaveform`/`LnvAudioWaveformBuilder`、`LnvAudioStretchParams`、`LNV_AUDIO_DSP_STRETCH` 与 `lnv_audio_dsp_set_stretch` 迁入底部 `experimental` 分节，并清理已实现函数注释中过时的 `LNV_ERR_NOT_IMPLEMENTED` 字样；
     - `metadata/widgets/*.json` + `tools/metagen/metagen.py`：31 个内置控件元数据中除 `VideoView.json` 保留 `"stability": "experimental"` 外其余 30 个升 `"stable"`，`ui_widgets.h` 按元数据为每个 `lnv_ui_register_widget_*` 发出对应 `@stability`（28 `stable` + 1 `experimental`）。
2. **PR `#175` 与 OQ-6 跟进**：
   - `include/lunivect/gpu_d3d11.h`：`lnv_gpu_device_import_d3d11` 补强 `@ownership` 契约，明确宿主在 Lunivect 设备或其衍生资源仍存活期间不得销毁导入的 `ID3D11Device`/`ID3D11DeviceContext`；
   - `include/lunivect/gpu.h`：`LNV_GPU_BACKEND_D3D12` 注明预留至 Phase 6（返回 `LNV_ERR_NOT_IMPLEMENTED`）；
   - `src/gpu/common/resources.c`（`:356`、`:911`）与 `tests/gpu/test_gpu.c`：将两处过时报错文案 `"Phase 2"` 改为 `"not implemented in 1.0"`。
3. **`schemas/api.schema.json` 单一事实来源增强（为 `T4S-ABI-01` / `ADR-0018` §2.3 铺路）**：
   - `tools/docs/api_reference.py`：新增 `resolve_stability()`（项注释 > 节横幅 > 文件头默认；无标注节横幅自动回退到文件头默认），并支持 `LNV_NORETURN LNV_API`（补全 `lnv_panic`）、`LNV_DEPRECATED(...)` 及带行尾注释的单行 `typedef`；
   - `tools/metagen/metagen.py`：`schemas/api.schema.json` 为全部函数、类型与 `#define LNV_*` / `LNV_RESULT_LIST` 常量写入 `"stability"` 字段（漏标直接报错）；
   - 实盘核查（基于 `main` `3d3ccf7`，合并 `#182` 后 `core/text.h` 将 +2 `stable`）：**892 处 `LNV_API` 函数**（**695 `stable` + 197 `experimental`**，各头文件逐一与 `specs/1.0-stable-scope.md` §3 吻合；原表合计 699 含 `config.h` 4 处 `#define LNV_API` 宏定义行）、**142 项 `experimental` 类型**、**1,218 项常量**（970 `stable` + 248 `experimental`），且 **`stable` 函数 → `experimental` 类型反向引用为 0**。

## 本机验证结果

- `tools/metagen/test_metagen.py`：ALL METAGEN TESTS PASSED；
- `tools/docs/api_reference.py` 与 `tools/checks/check_repo.py`：0 跟踪文件违规；
- `win-clang-debug`（`-Werror`）：`lnv_gpu_tests`（`gpu.validate.*`）、`lnv_audio_tests`、`lnv_ui_tests`、`lnv_header_cpp`、`lnv_skill_examples`、`lnv_core_cpp_unity`、`lnv_all_cpp_unity` 编译并通过测试。
- Linux / macOS / Android 待 CI 验证。
