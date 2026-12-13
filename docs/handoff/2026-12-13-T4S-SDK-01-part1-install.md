# 2026-12-13 — `T4S-SDK-01` 第 1 部分：静态安装依赖闭合（`KI-024`）、`LunivectConfig.cmake` 与三平台构建树外冒烟

- 任务：`T4S-SDK-01`（第 1 部分，依据 `ADR-0018` §3.2）
- 分支：`neon/T4S-SDK-01-install-closure-ki024`
- 状态：`implemented (untested on Linux/macOS locally; Windows MSVC Release static & shared PASS, awaiting CI)`
- 工作流文件：**改了工作流文件** `.github/workflows/ci.yml`（按 `KI-059`，审查通过且 CI 全绿后需由审查者手动合并）

## 改动摘要

1. **静态安装私有传递依赖闭合（`KI-024`、`ADR-0018` §3.2）**：
   - `third_party/CMakeLists.txt`：将全部私有静态依赖（`lnv_volk`、`lnv_vma`、`lnv_freetype`、`lnv_harfbuzz`、`lnv_sheenbidi`、`lnv_unibreak`、`lnv_ogg`、`lnv_opus`、`lnv_vorbis`、`lnv_dav1d`）统一安装至 `${CMAKE_INSTALL_LIBDIR}/lunivect-deps/` 并纳入 `LunivectTargets`；
   - 不修改 `third_party/SDL3/` 上游源码，通过 `block(SCOPE_FOR VARIABLES)` 作用域隔离将 `SDL3-static`（3.4.22）安装至私有子前缀 `${CMAKE_INSTALL_LIBDIR}/lunivect-deps/sdl3/`（含 `cmake/`、`lib/`、`include/`），并以 `if(LNV_ENABLE_PLATFORM AND LNV_PLATFORM_SDL3)` 守卫；
   - `src/platform/CMakeLists.txt`：`lunivect_platform` 改为链接 `$<BUILD_INTERFACE:SDL3::SDL3-static>;$<INSTALL_INTERFACE:SDL3::SDL3-static>`；
   - `src/media/CMakeLists.txt`：`lnv_ogg`/`lnv_opus`/`lnv_vorbis`/`lnv_dav1d` 去掉 `$<BUILD_INTERFACE:...>` 包装，使安装后的静态 `Lunivect::Media` 完整闭合传递依赖；
   - `src/layout/CMakeLists.txt`：修复 `lunivect_layout_syntax` 缺少 `EXPORT_NAME LayoutSyntax` 导致安装后目标名变为 `Lunivect::lunivect_layout_syntax` 的缺陷，并在 `LNV_ENABLE_LAYOUT=OFF` 时仍安装 `Lunivect::LayoutSyntax`；
   - `src/text/CMakeLists.txt`：Linux 检测到 `Fontconfig::Fontconfig` 时向上导出 `LNV_CONFIG_HAS_FONTCONFIG=ON` 供 `LunivectConfig.cmake` 联动 `find_dependency(Fontconfig)`；
   - `tools/layoutc/CMakeLists.txt`、`tools/lnvl-ls/CMakeLists.txt`、`CMakeLists.txt`：安装 `layoutc`、`lnvl-ls` 至 `bin/`，安装 `LICENSE`、`THIRD_PARTY_NOTICES.txt`（及合入后的 `TRADEMARK.md`）至 `share/doc/lunivect/`。
2. **补全 `cmake/LunivectConfig.cmake.in`**：
   - 顶部注明第三方同名依赖冲突规则（应用自身也链接 SDL3 等同名库时请改用隐藏全部内部符号的 `Lunivect::Lunivect` 共享库）；
   - 按构建开关执行 `find_dependency(Threads)`、`find_dependency(Fontconfig)`、`find_dependency(SDL3 3.4.22 EXACT PATHS "${CMAKE_CURRENT_LIST_DIR}/../../lunivect-deps/sdl3/cmake" NO_DEFAULT_PATH)`；
   - 声明全部 15 个组件（`Core`、`GPU`、`Image`、`Text`、`Render2D`、`Platform`、`Animation`、`Audio`、`Media`、`UI`、`LayoutSyntax`、`Layout`、`App`、`Game2D`、`Lunivect`）。
3. **三平台构建树外 `find_package(Lunivect)` 冒烟测试**：
   - 新增独立外部消费工程 `tests/install/CMakeLists.txt` + `tests/install/smoke_consumer.c`（覆盖 `static` 全部 14 模块与 `shared` 纯 C 消费 `Lunivect::Lunivect`，使用 `LnvTrackingAllocator` 断言 0 字节泄漏）；
   - 新增驱动脚本 `tools/checks/check_install_smoke.py`（验证 `cmake --install` 目录结构、独立运行 `bin/layoutc`、静态与动态双模式构建树外编译与运行）；
   - 接入 `.github/workflows/ci.yml` 的 Windows `win-msvc-release`、Linux `linux-gcc-release`、macOS `macos-clang-debug` 三个桌面作业；
   - 关闭 `KNOWN_ISSUES.md` 中的 `KI-024`。

## 本机验证

- `win-msvc-release` + `python tools/checks/check_install_smoke.py --build-dir build/win-msvc-release --require-shared`：
  - `cmake --install` 生成完整前缀（含 `lib/lunivect-deps/sdl3/` 与全部私有静态依赖）；
  - 安装后的 `layoutc --version` 与 `layoutc check` PASS；
  - 构建树外 `consumer-static`（全部 14 模块）编译链接运行 PASS（`live_bytes=0`）；
  - 构建树外 `consumer-shared`（纯 C 消费 `Lunivect::Lunivect`）编译链接运行 PASS（`live_bytes=0`）；
- Linux 与 macOS：未在本地测试，交由本 PR CI 验证。
