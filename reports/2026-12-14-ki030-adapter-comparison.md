# KI-030 遗留实验：D3D11 适配器选择方式对比（`NULL` vs `EnumAdapterByGpuPreference` vs `WARP`）

- **日期**：2026-12-14（`T4S-PERF-01`）
- **程序**：`benchmarks/baseline/baseline_d3d11.c`（`win-msvc-release`，无任何 Lunivect 代码）
- **样本**：每种模式 3 次预热 + **30 次实测**（单进程热启动 `--frames 1 --startup-timings --adapter-mode <mode>`）
- **设备**：R1 开发机（Windows 11 x64，NVIDIA GeForce RTX 4070 Laptop GPU，含匿名化虚拟显示适配器）

## 实测对比（P50 / P95，单位 ms）

| 模式 | `CreateDXGIFactory2` P50 | `EnumAdapterByGpuPreference` P50 | `D3D11CreateDevice` P50 | GPU 设备总耗时 P50 / P95 | `main -> Present` P50 | 进程总启动 P50 / P95 | 原始 CSV |
|---|---:|---:|---:|---:|---:|---:|---|
| `null` | 0.000 | 0.000 | 493.179 | 493.179 / 519.892 | 664.700 | 679.768 / 710.826 | `2026-12-14-ki030-adapter-comparison/baseline-null.csv` |
| `high-perf` | 32.806 | 0.158 | 459.706 | 495.989 / 530.465 | 664.716 | 681.375 / 724.512 | `2026-12-14-ki030-adapter-comparison/baseline-high-perf.csv` |
| `warp` | 0.000 | 0.000 | 40.150 | 40.150 / 55.151 | 214.080 | 229.209 / 257.590 | `2026-12-14-ki030-adapter-comparison/baseline-warp.csv` |

## 结论

- `high-perf`（显式 `CreateDXGIFactory2` + `IDXGIFactory6::EnumAdapterByGpuPreference(HIGH_PERFORMANCE)` + `D3D_DRIVER_TYPE_UNKNOWN`）与默认 `null` 适配器相比，GPU 设备创建阶段 P50 差值为 **+2.810 ms**（`495.989 ms` vs `493.179 ms`）。
- 对比 `warp`（软件光栅化，GPU 设备总耗时 P50 `40.150 ms`）可知，启动大头来自物理显卡 + 虚拟显示适配器环境下的 `D3D11CreateDevice` 驱动上下文初始化本身，而非 `NULL` 默认适配器路径的额外枚举。
- 结论：显式 `EnumAdapterByGpuPreference` 未带来显著启动加速（若差值在噪声内或更慢，保持 `src/gpu/d3d11/d3d11.c` 现有默认 `NULL` 路径，不做无收益复杂度变更）。
