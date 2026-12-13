# B-SIZE 模块体积分解与 D3D11-only 对照报告（T4S-PERF-01 / 1.x 前置实测）

- **日期**：2026-12-14
- **干净提交**：`f0695900b482`（无本地未提交改动）
- **工具链**：Windows x64 MSVC Release（`/O2 /Ob2`，自动启用 `/Gy` 与 `/OPT:REF,ICF`，外置 `/MAP` 不改写 `.exe` 字节）
- **复现脚本**：`tools/bench/map_size_breakdown.py`
- **关联决策**：`DECISIONS.md`（2026-12-14，`B-SIZE` 1.0 接受 4.24 MiB、发布回归门禁 4.5 MiB）与 `docs/performance/01-budget.md` §3

## 1. 总体体积对照（默认双后端 vs `LNV_GPU_VULKAN=OFF` 单后端）

| 配置 | `hello-quad.exe` 文件体积 | `.text` | `.rdata` | `.xdata` | `.data` | `.pdata` |
|---|---:|---:|---:|---:|---:|---:|
| 默认 Release（D3D11 + Vulkan） | **4,442,624 B**（4.24 MiB） | 3,022,451 B (2951.6 KiB) | 976,088 B (953.2 KiB) | 196,564 B (192.0 KiB) | 50,560 B (49.4 KiB) | 163,788 B (159.9 KiB) |
| D3D11-only（`LNV_GPU_VULKAN=OFF`） | **4,302,336 B**（4.10 MiB） | 2,925,955 B (2857.4 KiB) | 942,552 B (920.5 KiB) | 190,980 B (186.5 KiB) | 50,288 B (49.1 KiB) | 159,720 B (156.0 KiB) |
| 差值（单后端 − 双后端） | **-140,288 B**（-137.0 KiB，-3.16%） | -96,496 B | -33,536 B | -5,584 B | -272 B | -4,068 B |

## 2. 按模块 `.text` / `.rdata` 分解（由 MSVC `/MAP` 统计）

> 说明：按 MSVC `/MAP` 的 `Publics by Value` 与 `Static symbols` 在各子节内逐偏移差值聚合（同偏移 ICF/别名不重复计数，子节边界截断，不混入 `.xdata`/`.idata`/`.pdata`）。

| 模块 | 双后端 `.text` | 双后端 `.rdata` | 双后端 `.text+.rdata` | 占双后端 `.text+.rdata` | D3D11-only `.text+.rdata` | 差值 |
|---|---:|---:|---:|---:|---:|---:|
| SDL3 | 1064.1 KiB | 127.4 KiB | **1191.4 KiB** | 30.5% | 1191.2 KiB | -0.2 KiB |
| HarfBuzz | 629.6 KiB | 114.2 KiB | **743.9 KiB** | 19.1% | 743.9 KiB | +0.0 KiB |
| FreeType | 309.6 KiB | 93.3 KiB | **402.9 KiB** | 10.3% | 402.9 KiB | +0.0 KiB |
| SheenBidi | 14.5 KiB | 59.2 KiB | **73.8 KiB** | 1.9% | 73.8 KiB | +0.0 KiB |
| libunibreak | 6.6 KiB | 114.5 KiB | **121.1 KiB** | 3.1% | 121.1 KiB | +0.0 KiB |
| Built-in Shaders | 0.0 KiB | 236.0 KiB | **236.0 KiB** | 6.0% | 236.0 KiB | +0.0 KiB |
| GPU: Vulkan (vulkan.c + volk + VMA) | 94.2 KiB | 32.2 KiB | **126.3 KiB** | 3.2% | 0.0 KiB | -126.3 KiB |
| GPU: D3D11 + RHI Core | 65.3 KiB | 15.8 KiB | **81.0 KiB** | 2.1% | 81.0 KiB | -0.1 KiB |
| Lunivect::UI | 268.6 KiB | 81.5 KiB | **350.1 KiB** | 9.0% | 350.1 KiB | -0.0 KiB |
| Lunivect::Image (Wuffs) | 151.9 KiB | 36.5 KiB | **188.4 KiB** | 4.8% | 188.4 KiB | +0.0 KiB |
| Lunivect::Render2D (excl. shaders) | 106.2 KiB | 6.9 KiB | **113.2 KiB** | 2.9% | 113.2 KiB | +0.0 KiB |
| Lunivect::Text | 101.6 KiB | 6.0 KiB | **107.6 KiB** | 2.8% | 107.6 KiB | +0.0 KiB |
| Lunivect::App (app + a11y_win32) | 52.6 KiB | 7.0 KiB | **59.6 KiB** | 1.5% | 59.6 KiB | +0.0 KiB |
| Lunivect::Animation | 30.0 KiB | 1.4 KiB | **31.5 KiB** | 0.8% | 31.5 KiB | +0.0 KiB |
| Lunivect::Platform | 23.2 KiB | 4.2 KiB | **27.4 KiB** | 0.7% | 27.4 KiB | +0.0 KiB |
| Lunivect::Core | 21.5 KiB | 5.3 KiB | **26.8 KiB** | 0.7% | 26.9 KiB | +0.0 KiB |
| Example Entry (hello-quad) | 6.3 KiB | 1.6 KiB | **8.0 KiB** | 0.2% | 8.0 KiB | +0.0 KiB |
| CRT / OS / Linker | 5.7 KiB | 10.2 KiB | **15.9 KiB** | 0.4% | 15.5 KiB | -0.4 KiB |
| **合计（已归因 `.text+.rdata`）** | **2951.6 KiB** | **953.2 KiB** | **3904.8 KiB**（3.81 MiB） | 100.0% | **3777.8 KiB**（3.69 MiB） | **-127.0 KiB** |

## 3. 与 `docs/performance/01-budget.md` §3 原始单后端假设对照

| `01-budget.md` §3 组件 | 原始估算 | 实测（D3D11-only `.text+.rdata`） | 实测（双后端 `.text+.rdata`） | 判定 |
|---|---:|---:|---:|---|
| SDL3（精简静态） | 0.8–1.5 MB | 1.16 MiB (1191.2 KiB) | 1.16 MiB (1191.4 KiB) | 落在估算区间内 |
| FreeType | 0.4–0.7 MB | 0.39 MiB (402.9 KiB) | 0.39 MiB (402.9 KiB) | 落在估算下沿 |
| HarfBuzz | 0.6–1.2 MB | 0.73 MiB (743.9 KiB) | 0.73 MiB (743.9 KiB) | 落在估算区间内 |
| SheenBidi + libunibreak | 0.2–0.3 MB | 0.19 MiB (194.9 KiB) | 0.19 MiB (194.9 KiB) | 略低于估算下沿 |
| Lunivect 自研模块（含 UIA 与 Wuffs Image） | 0.5–1.0 MB | 0.96 MiB (985.5 KiB) | 1.09 MiB (1111.9 KiB) | 单后端 0.96 MiB 落在估算区间内；双后端含 Vulkan 1.09 MiB（见 §4） |
| 内置着色器（DXBC + SPIR-V + MSL） | < 0.1 MB | 0.23 MiB (236.0 KiB) | 0.23 MiB (236.0 KiB) | 超估算（同时编入了未启用后端字节码，见 §4） |
| 整文件 `.exe`（含 `.xdata`/`.pdata`/`.data`/对齐） | 2.5–4.8 MB | 4.10 MiB (4201.5 KiB) | 4.24 MiB (4338.5 KiB) | 均落在 2.5–4.8 MB 原估算区间内 |

## 4. 面向 1.x 体积优化的实测关键发现（低风险可量化空间）

1. **内置着色器未按启用后端裁剪（实测总计 236.0 KiB）**：
   - DXBC：`50.0 KiB`（D3D11 使用）；
   - SPIR-V：`80.8 KiB`（在 `LNV_GPU_VULKAN=OFF` 构建中仍残留 `80.8 KiB`）；
   - MSL：`104.5 KiB`（Apple Metal 着色器文本，在 Windows 两个构建中均被无条件编入，完全未使用）；
   - 着色器元数据表：`0.6 KiB`。
   - **1.x 动作**：按 `LNV_GPU_D3D11`/`LNV_GPU_VULKAN`/`LNV_GPU_METAL` 条件编译内置着色器数组，Windows 双后端立减 ~104.5 KiB，D3D11-only 立减 ~185.4 KiB（且单后端体积将落入 `< 4.0 MiB`）。
2. **`Lunivect::UI` 在纯 `hello-quad` 中拉入了全部控件代码与主题表**：
   - `widget_*.c.obj` 合计 `.text` `120.8 KiB` + `.rdata` `23.8 KiB` = **`144.6 KiB`**（含 `ListView`/`SplitView`/`TabView`/`Menu`/`VideoView`/`Dialog`/`TextField`）；
   - `ui_*` 核心与内置主题表合计 `.text` `147.8 KiB` + `.rdata` `57.7 KiB` = **`205.5 KiB`**；
   - `Lunivect::App` 内 `a11y_win32.cpp.obj` 占 `.text` `40.4 KiB` + `.rdata` `4.9 KiB`（`app.c.obj` 仅 `14.2 KiB`）。
   - **1.x 动作**：评估 `App` 仅在启用 UI 时按需挂载 `LnvUi` / 控件显式按组注册（对齐 `01-budget.md` §3“控件显式注册”控制手段）。
3. **第三方大头仍由 SDL3（1.16 MiB）与 HarfBuzz（0.73 MiB）主导**：合计占 `.text+.rdata` 的 **49.6%**，后续若冲刺 ≤ 3 MiB 目标，需在 1.x 评估 HarfBuzz `HB_LEAN`/子集编译与 SDL3 裁剪。
