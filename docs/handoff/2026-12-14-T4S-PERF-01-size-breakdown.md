# 交接记录：T4S-PERF-01 第 3 部分 — B-SIZE `/MAP` 按模块体积分解与 D3D11-only 实测对照

- **日期**：2026-12-14
- **开发者**：Neon
- **任务**：`T4S-PERF-01` 第 3 部分（落实 PR `#210` 审查第 4、5 条“放到下一个 PR”的 1.x 体积跟进前置实测数据）
- **状态**：`in progress`（本地干净提交 `f0695900b482` 实测完毕、自测通过，待 CI 与 Claude 审查）

## 本次改动

1. **MSVC `/MAP` 体积分解脚本与单测（`tools/bench/map_size_breakdown.py`、`tools/bench/test_map_size_breakdown.py`、接入 `tools/bench/test_bench.py`）**：
   - 解析 MSVC 链接器 `/MAP` 文件的顶层节表、`Publics by Value` 与 `Static symbols`（同偏移 ICF/别名去重、子节边界严格截断、不混入 `.xdata`/`.idata`/`.pdata`），按第三方依赖、内置着色器（DXBC / SPIR-V / MSL）与 Lunivect 各模块聚合 `.text` / `.rdata` / `.xdata` / `.data` 字节数，与节表 100% 逐字节对账。
   - 新增 3 项单元测试（合成 `.map` ICF/子节截断与对账、双配置 CLI 对比输出、入库报告对账断言），并由 `tools/bench/test_bench.py` 在 CI `Repository checks` 中自动运行。
2. **干净提交 `f0695900b482` 双配置实测报告（`reports/2026-12-14-b-size-module-breakdown.{md,json}`）**：
   - **默认 Release（D3D11 + Vulkan）**：`hello-quad.exe` = **`4,442,624 B`（`4.24 MiB`）**；
   - **D3D11-only（`LNV_GPU_VULKAN=OFF`）**：`hello-quad.exe` = **`4,302,336 B`（`4.10 MiB`）**，差值 **`-140,288 B`（`-137.0 KiB`，`-3.16%`）**；
   - **按模块 `.text+.rdata` 主要分布**（`.text` 与 `.rdata` 0 未归因字节）：
     - `SDL3`：`1,191.4 KiB`（30.5%）、`HarfBuzz`：`743.9 KiB`（19.1%）、`FreeType`：`402.9 KiB`（10.3%）、`SheenBidi + libunibreak`：`194.9 KiB`（5.0%）——全部落在 `01-budget.md §3` 估算区间内或下沿；
     - `Built-in Shaders`：`236.0 KiB`（6.0%）——**关键发现**：Windows 两个构建均无条件编入了 Apple `MSL`（`104.5 KiB`），且 `LNV_GPU_VULKAN=OFF` 构建中仍残留 `SPIR-V`（`80.8 KiB`）；1.x 按启用后端条件编译内置着色器即可零风险立减 ~`104.5 KiB`（双后端）或 ~`185.4 KiB`（单后端，`hello-quad.exe` 落入 `< 4.0 MiB`）；
     - `GPU: Vulkan (vulkan.c + volk + VMA)`：`126.3 KiB`（3.2%，D3D11-only 归零）；
     - `Lunivect` 其余自研模块（D3D11/RHI Core、UI、Image Wuffs、Render2D、Text、App/UIA、Animation、Platform、Core）合计 `985.5 KiB`（`0.96 MiB`，落在 §3 `0.5–1.0 MB` 估算内；其中 `widget_*.c.obj` 占 `144.6 KiB`、`a11y_win32.cpp.obj` 占 `45.3 KiB`）。

## 本地验证

- 干净提交 `f0695900b482` 分别以 `-DCMAKE_EXE_LINKER_FLAGS="/MAP"` 构建双后端与 `LNV_GPU_VULKAN=OFF` 单后端 `hello-quad.exe`（仅用于生成报告，临时构建目录 `build/win-msvc-release-map-*` 不入库）。
- `python tools/bench/test_map_size_breakdown.py`（3/3 通过）与 `python tools/bench/test_bench.py` 全绿；`tools/checks/test_check_repo.py` 通过。
