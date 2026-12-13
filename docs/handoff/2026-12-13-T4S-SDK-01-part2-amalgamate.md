# 2026-12-13 — `T4S-SDK-01` 第 2 部分：合并发行版 `ui` / `full` 配置档与 C17/C++17 全量验证

- 任务：`T4S-SDK-01`（第 2 部分，依据 `ADR-0018` §4.1）
- 分支：`neon/T4S-SDK-01-amalgamate-ui-full`
- 状态：`implemented (untested on Linux/macOS locally; Windows Clang & MSVC ASan C17/C++17 PASS, awaiting CI)`
- 工作流文件：**未修改 `.github/workflows/*`**（`amal.full.smoke`、`lnv_amal_full_cpp` 与 `amal.reproducible.{core,ui,full}` 通过 `tests/amalgamation/CMakeLists.txt` 自动纳入全平台 CI）

## 改动摘要

1. **`tools/amalgamate/amalgamate.py` 扩展至 4 个配置档（`ADR-0018` §4.1）**：
   - 新增 **`ui`**（`core`、`image`、`platform`、`gpu`、`render2d`、`text`、`animation`、`ui`、`layout`、`app`）与 **`full`**（`ui` + `audio`，覆盖全部 11 个 1.0 稳定模块；按 `ADR-0018` OQ-3 不含 `media`、`game2d`、experimental Stretch 与任何 FFmpeg 二进制）；
   - 严格保持 `lunivect.c` 为纯 C17（且可作为 C++17 编译）；非 C17 或外部 SDK 后端隔离至 `backends/`（`lunivect_gpu_{d3d11.c,vulkan.c,metal.m}`、`lunivect_platform_sdl3.c`、`lunivect_text_win.cpp`、`lunivect_app_a11y_win32.cpp`）；
   - 自动附带配置档所需的未合并 `third_party/` 子集、胶水头（`lnv_ftoption.h`/`lnv_ftmodule.h`/`lnv_volk.h`/`volk_impl.cpp`/`vma_impl.cpp` 及便携 `third_party/lnv_speexdsp_compat/speex/speexdsp_types.h`）、按依赖子集裁剪的 `THIRD_PARTY_NOTICES.txt` 与详尽的 `AMALGAMATION.txt` 构建说明。
2. **修复全 11 模块单 TU C++17 编译暴露的 3 处兼容性问题**：
   - `src/audio/resampler_speex.c`：非 MSVC 下 C++17 使用 `thread_local` 而非 C11 `_Thread_local`；
   - `tools/metagen/metagen.py` + `src/ui/generated/builtin_themes.c` + `src/ui/ui_internal.h`：为 `LnvMetaBuiltinTheme_` 加 `#ifndef LNV_META_BUILTIN_THEME_DEFINED_` 守卫，消除单 TU C++17 下重复定义错误；
   - `src/layout/syntax/lnvl_syntax.h`、`lnvl_ast.c`、`lnvl_sema_values.c`、`lnvl_sema.c`：将 13 处 C99 复合字面量 `(LnvlRange){...}` / `(LnvlValueView){...}` 替换为 `lnvl_range_make_` 与局部变量初始化，消除 Clang `-Wpedantic -Werror` 与 MSVC `/WX` 在 C++17 下的错误。
3. **`tests/amalgamation/` 测试扩展**：
   - 新增 `amal.reproducible.core`、`amal.reproducible.ui`、`amal.reproducible.full` 双次生成逐字节复现测试；
   - 新增 `lnv_amal_full`（C17）、`lnv_amal_full_cpp`（C++17 编译验证）与 `tests/amalgamation/test_amal_full.c`（`amal.full.smoke`，仅包含合并后的 `lunivect.h`，无头运行全部 11 个稳定模块并由 `LnvTrackingAllocator` 断言 0 字节泄漏）。

## 本机验证

- `win-clang-debug`（`-Wall -Wextra -Wpedantic -Werror`）：`lnv_amal_full`（C17）、`lnv_amal_full_cpp`（C++17）、`lnv_amal_full_smoke` 零警告通过；`amal.reproducible`（56 文件）、`amal.reproducible.core`（5 文件）、`amal.reproducible.ui`（2471 文件）、`amal.reproducible.full`（2488 文件）与 `amal.full.smoke` 5/5 PASS；
- `win-msvc-asan`（`/W4 /WX /permissive-` + ASan）：`lnv_amal_full`、`lnv_amal_full_cpp`、`lnv_amal_full_smoke` 零警告通过，`amal.full.smoke` PASS（`live_bytes=0`）；
- `python tools/metagen/test_metagen.py`：PASS；
- Linux / macOS：未在本地测试，交由 CI 全矩阵验证。
