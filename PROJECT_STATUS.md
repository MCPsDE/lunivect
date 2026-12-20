# 项目状态

> 更新：2026-12-20 · 更新者：Neon（只记录 `main` 已合并事实，截至 `714af5282` / PR #317；人工验收项单独标注）

| 项 | 状态 |
|---|---|
| 当前阶段 | **Phase 1–4 与 Phase 4S**：全部开发任务与 G-07 27/27 门禁均 `done (CI)`（实机/硬件验收归口 Phase R `TR-VAL-01`）。**Phase 6（3D 主体）**：先行规范与依赖（`RFC-0022` #218/#226/#244、`ADR-0019` #219/#254/#255、`ADR-0022` #263、`RFC-0024` #265、`cgltf`/`D3D12MA` #267）、RHI 扩展（`T6-GPU-01` #226/#268–#270）、D3D12 后端（`T6-GPU-02` #274–#277，未在 Windows ARM64 上测试）、Render3D（`T6-R3D-01/02` #278–#284）及 Scene3D + `ModelImport`（`T6-S3D-01` #285–#288）均已 `done (CI)`；仅余 `T6-VAL-01`（Viewport3D + Model Viewer + 3D 基准，`not started`）。**Phase 5（专业控件与桌面平台集成）**：规划/安全（`T5-PLAN-01/02` #217/#225、`T5-SEC-01` #220/#222、`T5-QA-01` 全批次与 `KNOWN_ISSUES` 逐条化迁移 #248）、先行规范（`RFC-0023` Rev1–4 #221/#255/#289/#301/#303、`ADR-0021` #266、`RFC-0026` #308 含 macOS 原生 `NSMenu` 纳入 1.0）、专业控件与视觉升级（`T5-UI-05` #290/#292–#298、`T5-UI-06` #299–#302、`T5-UI-08` #306/#310/#313/#317）均已 `done (CI)`；`T5-UI-07`（DockSpace：#305/#307/#309/#311/#315 已合入，#318 待复审）与 `T5-PLAT-01`（桌面平台补齐：#314/#316 已合入，#319 待复审，外部 #312 未合入）`in progress`；`T5-DEV-01`、`T5-EXT-01/02`、`T5-VAL-01`、`T5-SEC-02` `not started`。**Phase 7**：`ADR-0020`（#264）与 `RFC-0027`（#304）已 Accepted，实现均 `not started`。1.0 在 Phase 5–7 全部完成后于 Phase R 统一发布 |
| 仓库 | <https://github.com/cux-rn/lunivect>，2026-12-04 起公开（负责人决定）；外部贡献者的 fork PR 运行工作流需要批准，也不自动合并 |
| 已合并模块 | **Core**（含 Castagnoli `lnv_crc32c`、`LnvFileSystem::seek`、`.lnvpak` v1 #143/#147、`LC_NUMERIC` 无关 `lnv_parse_f64`/`lnv_format_f64` #182、内部 JSON #305）、**Image**（Wuffs PNG/JPEG）、**Platform**（SDL3 + Host + Windows 自定义标题栏子类 + 独立 Raw Input #138 + 多窗口元数据与混合 DPI 坐标 #314 + 跨窗 IME 协调与异倍 DPI 候选框 #316）、**GPU**（RHI 公共层 + `RFC-0022` 全量 3D/计算/深度/MSAA/Cube/间接绘制扩展 #226/#268–#270 + D3D11 + **D3D12** #274–#277 + Vulkan + Metal）、**Render2D**（图元/路径/裁剪/图层/自定义着色器/灰度与彩色字形/YUV 视频着色器）、**Render3D**（网格/相机/反向 Z/MSAA/PBR/IBL/CSM/蒙皮/变形目标/Bloom/FXAA/3D 粒子/自定义 3D 着色器与四后端 Golden #278–#284）、**Scene3D**（场景图/拓扑批量变换/骨骼与变形动画混合 #285/#286/#288）、**Ext::ModelImport**（`cgltf` v1.15 glTF 2.0 + 纯 C17 OBJ/MTL + `fuzz_gltf`/`fuzz_obj` #287/#288）、**Text**（FreeType + HarfBuzz `hb-ot` + SheenBidi + libunibreak，含 COLRv1/COLRv0/CBDT/sbix 彩色字形）、**Animation**（缓动/解析弹簧/OKLab/关键帧/多时钟驱动 + Storyboard 时间线 #132）、**UI**（核心 + Phase 2 基础控件 + Phase 3 扩展控件 + Phase 4 `VideoView` + Phase 5 专业控件 `TextArea`/`ComboBox`/`Toast`/`SpinBox`/`RichText`/`TreeView`/`TableView`/`PropertyGrid` + `DockSpace` 布局树/JSON 序列化/多视口/原生浮窗宿主 #290–#315 + 默认 Dark/Light/高对比度主题与 Gallery 多 DPI/RTL 视觉升级 #306/#310/#313/#317）、**App**（承载 UI、自定义标题栏、多窗口与浮动视口交换链调度 #315、Windows UIA 含 `RFC-0023` §4 富文本补齐 #150/#152/#156/#297/#298）、**Audio**（miniaudio + SpeexDSP 1.2.1 + Signalsmith Stretch 1.4.0 + KISS FFT 131.2.0）、**Media**（音视频 Layer 1–3 + `dav1d 1.5.5` + `LnvMediaPlayer` + SRT/WebVTT + 可选动态 FFmpeg）、**Layout v1**（`LayoutSyntax` + `layoutc` + `lnvl-ls` + `Layout` 运行时热重载）、**Game2D**（#143–#160）。`Inspect` / `Ext`（代码/逆向控件）/ `Viewport3D` / `GLES 3.0` / 移动端完整适配属 `not started` |
| 工具 | `tools/shaderc`（DXBC/DXIL SM 6.0/SPIR-V/MSL + Render2D / Render3D 自定义着色器）、`tools/metagen`、`tools/layoutc`、`tools/lnvl-ls`、Golden 框架（D3D11/D3D12/Vulkan/Metal 四后端）、`tools/deps`、`tools/amalgamate`（`core`/`render2d`/`ui`/`full`）、`tools/sdk/package_sdk.py`、`tools/checks/check_repo.py`、`tools/known_issues.py`（逐条 KI 校验与 `KNOWN_ISSUES.md` 生成 #248）、`tools/docs/api_reference.py`、`tools/brand/export.py`、`tools/bench`、`tools/fuzz/run_campaign.py`、`tools/release/`、Android 设备运行器、CI 全绿自动合并 |
| 应用与示例 | `apps/gallery`（含 Pro Widgets 多 DPI/RTL/Dark/Light 交互验收页 #313/#317）、`apps/player-demo`、`apps/rhythm`、`examples/hello-quad`、`examples/embed-d3d11`、`examples/embed-d3d12`、`examples/embed-vulkan`、`examples/hello-ui`、`examples/embed-ui`、`examples/layout-demo` |
| CI | Windows × 4（MSVC Debug/Release/ASan、clang-cl Debug，含 DLL `shared.exports` 与外部安装消费冒烟）、Linux × 4（GCC Release、Clang Debug 含 X11/Wayland 与 Lua 5.4/5.5.1 正例校验、ASan+UBSan、TSan，含外部安装消费冒烟）、macOS（`macos-clang-debug`，Metal + Core Text + APFS 冷缓存 + Golden 制品持续上传 #291 + `shared.exports` + 外部安装消费冒烟；macOS conformance 偶发超时跟踪于 `KI-402`）、Android arm64 交叉编译（NDK r30 + `shared.exports`）、libFuzzer 60 s 冒烟（31 个目标 4 分片并行，含 `fuzz_gltf`/`fuzz_obj`/`fuzz_text_area`/`fuzz_dock_layout`）与手动长时工作流 `fuzz-extended.yml`、CodeQL 与 OpenSSF Scorecard、Repository checks（含 1.0 ABI 门禁、`tools/**/test_*.py` 自动发现、`known_issues.py check` 与 `docs/guides/` 编译校验） |
| 许可证 | MIT（ADR-0009，版权人 `cux-rn`）；根目录 `TRADEMARK.md` 已发布（#195）；第三方依赖清单与声明见 `third_party/MANIFEST.json` 与 `THIRD_PARTY_NOTICES.txt`（含 Unicode License v3）；2026-12-14 负责人完成既有法律终审（PR #215） |
| 名称可用性 | 2026-12-14 负责人完成四大商标库人工检索，保留名称 "Lunivect"（`KI-001` 已解决，详见 `assets/branding/BRAND.md` §9 与 `DECISIONS.md`）；未来注册商标或商业推广前复查 `Lunavect` 第 9/42 类申请情况 |

## Phase 4 DoD（`docs/tasks/phase4-taskbook.md`）逐项

| 条目 | 状态 | 说明 |
|---|---|---|
| 前置 PoC 与规范（`PoC-8`/`PoC-9`、`ADR-0008`/`ADR-0017`、`RFC-0016`–`0020`、`specs/lnvpak-format.md`、`dav1d 1.5.5`） | `done (CI)`（PR #124–#128、#131、#133–#135、#137、#146） | 全部 Accepted / 合并至 `main` |
| Animation 时间线（`T4-ANIM-02`）与独立 Raw Input 精确输入时间戳（`T4-PLAT-04`） | `done (CI)`（PR #132、#138） | 实机 1000 Hz 键盘抖动归下文“待负责人验收” |
| Windows 无障碍桥 UIA Provider 与增量语义事件（`T4-A11Y-01`） | `done (CI)`（PR #150、#152、#156） | Windows CI 全 Gallery `IUIAutomation` 客户端自动化通过；Narrator / NVDA 人工听读归“待负责人验收”；富文本扩展 `E_NOTIMPL` 留 Phase 5 |
| Layout v1 语言服务器 `lnvl-ls` 与增量性能达标（`T4-LSP-01`） | `done (CI)`（PR #139、#141、#171） | 1 万行 `.lnvl` 单字符增量编辑 200 次全复用，P95 **4.1 ms**（≤ 20 ms 目标）；语义缓存差分 fuzz 留下一 PR |
| Media 视频解码、GPU 零拷贝、`LnvMediaPlayer`、SRT/WebVTT 字幕、`VideoView` 与四平台路径（`T4-MED-02/03/04`） | `done (CI)`（PR #153–#155、#157–#158、#161–#162） | 三后端 BT.709/BT.601 Golden 与三桌面 `MEDIA=OFF` 零链接全绿；1 小时硬解长稳与 Android/macOS 真机硬解归“待负责人验收” |
| Game2D 核心模块、`.lnvpak` 资源包与 Lunivect Rhythm 4K 音游（`T4-G2D-01`、`T4-VAL-02`） | `done (CI)`（PR #143、#147–#149、#160） | 三后端 Golden、零链接守卫与 `fuzz_rhythm_chart` 通过；240 Hz 实机与 1 小时游玩归“待负责人验收” |
| Opus 迁移仓库内验证（背景视频、Storyboard、osu! 只读导入、10k 帧长稳）与 Phase 4 基准套件（`T4-VAL-03`、`T4-BENCH-04`） | `done (CI)`（PR #163、#167、#171） | `B-G2D-RHYTHM` P99 0.26 ms、首帧 P50 1.1 ms、`B-LSP-INC` P95 4.1 ms；72 小时长稳与外部 Opus 仓库迁移归“待负责人验收” |

## 待负责人验收（实机 / 硬件 / 人工体验，`blocked (待负责人验收)`）

以下 **10 项** Phase 2–4 实机/硬件/人工体验验收项无法由托管 CI 替代，与 Phase 5–7 新增 5 项实机/低端设备验收统一归入 **Phase R `TR-VAL-01`**（原 `T4S-VAL-01`）由负责人安排验证：

1. **Gallery 30 分钟交互体验验收（含真机中/日/韩输入法复核）**（Phase 2 `T2-GAL-01`、`KI-025`）；
2. **R2 级参考设备性能核对**（Intel Iris Xe / AMD 780M，`RK-04`）及可选无虚拟显示适配器参考机启动耗时与 PresentMon/ETW 测量（`KI-029`、`KI-030`）；
3. **`BITPERFECT` 硬件回采**（SPDIF / USB 硬件环回 16/24-bit 逐样本校验，`T3-AUD-01`）；
4. **0.5×–2.0× 变速与 ±12 半音变调听感评估**（`T3-AUD-02`）；
5. **`apps/player-demo` 交互与播放体验验收**（2 万首曲库、波形/频谱、信号链、`T3-VAL-01`）；
6. **Narrator / NVDA 真机屏幕阅读器听读验收**（Gallery 全部控件，`T4-A11Y-01`）；
7. **1 小时高码率视频硬件解码长稳验收**（Windows MF + D3D11 零拷贝与设备丢失恢复，`T4-MED-02`）；
8. **Lunivect Rhythm 240 Hz 实机验收**（含 1000 Hz 键盘抖动、1 小时连续游玩与外部校准，`T4-PLAT-04` / `T4-VAL-02`）；
9. **Opus 72 小时长稳验收与外部 Opus 仓库位置/迁移决定**（`T4-VAL-03`、`DECISIONS.md` R-18）；
10. **Android / macOS 真机视频硬件解码验收**（Android `AMediaCodec`+`AHardwareBuffer` Vulkan 零拷贝、macOS `VideoToolbox`+`CVMetalTextureCache` 及 Apple Silicon Metal 渲染核对，`T4-MED-04` / `KI-039`）。

### 其他待负责人推进的外部/治理项
- **反向域名 `app-id` 选定与 `SECURITY.md` 漏洞报告渠道确认**（`TR-BRAND-01` / `TR-SEC-02`；商标检索 `KI-001`、法律终审与安全审查改用免费工具组合均已于 2026-12-14 定案）；
- **Phase 5–7 真机测试设备筹备**（`T7-COMPAT-01` / `TR-VAL-01`，必选仅 1 台 M1-Low 低端 Android 二手真机，详见 `docs/tasks/phase5-7-taskbook.md` §5.3 B）；
- **架构文档非作者复核**（`T0-REVIEW`）与 **AI 评测集外部付费多模型额度**（`T3-AI-02`；免费本地/网页首轮已入库，PR #122/#129/#176）。

## Phase 4S 已完成门槛与 Phase R（1.0 发布）当前进度

| 门槛 | 状态 | 说明 |
|---|---|---|
| G-01 API 冻结 | `done (CI)`（原范围 + `RFC-0022` B-01–B-09）；Phase R 扩面 | 原范围 `T4S-SPEC-01`/`RFC-0021`/`T4S-API-01` 与 `T6-GPU-01` 第 1 部分（#226）已合入 `main`；Phase 5–7 其余新增模块随 `TR-ABI-01` 刷新 |
| G-02 ABI 承诺 | `done (CI)`（原范围 + #226 基线）；Phase R 扩面 | `ADR-0018`（#180）、`T4S-ABI-01`（#186/#194）、`KI-024`（#196）与 `T6-GPU-01` 第 1 部分 ABI 基线刷新（#226）已合入 `main`；1.0 发布前随新模块在 `TR-ABI-01` 刷新基线 |
| G-03 文档齐备 | `done (CI)`（原范围）；Phase R 扩面 | `T4S-DOC-01`（#205）与 `T4S-TEST-01`（#207）已合入 `main`；Phase 5–7 文档与上架指南在 `TR-DOC-01` / `TR-DIST-01` 补齐 |
| G-04 许可与商标 | `done (CI)`（原范围）；Phase R 刷新新依赖 | `T4S-LIC-01`（#195/#199）及 2026-12-14 法律终审、版权人改 `cux-rn`、`KI-001` 商标检索全部完成（PR #215）；`TR-BRAND-01` 仅收尾 `KI-006`/`KI-007`、`app-id` 与 Phase 5–7 新增依赖声明 |
| G-05 CI 全平台与 Tier 1 | `done (CI)`（三桌面）；Phase 7 扩面 | `T4S-MAC-01/02`（#203/#204/#208）、`T4S-PLAT-01`（#183/#189/#190）、`T4S-SDK-01`（#196/#197/#206）已合入 `main`；Windows ARM64、Android、iOS 在 Phase 7 补齐 |
| G-06 性能回归门槛 | `done (CI)`（2D/音频/LSP）；Phase 6 扩面 | `T4S-PERF-01`（#209–#211/#213）已合入 `main`；3D 预算草案已入 `01-budget.md` §5，待 Phase 6 实测校准；R2 实测归 `TR-VAL-01` |
| G-07 安全与 Fuzz | `done (CI)`（原 27 目标 PASS，#240）；Phase R 扩面 | 27/27 目标长时 Linux ASan+UBSan fuzz 全部饱和且零崩溃零泄漏（#181/#187/#191–#193/#198–#202/#223/#240）；已接入 CodeQL + OpenSSF Scorecard（#220）与私密漏洞报告渠道（#222），`T5-QA-01` 逐模块审计修复进行中，Phase 5–7 新增目标归 `TR-SEC-01/02` |

## 给接手者的起点
- 先读 `HANDOFF.md`、`docs/handoff/` 最新条目（含 `docs/handoff/2026-12-20-KI-402-review-handoff.md`）、`DECISIONS.md`（含 2026-12-19/20 决定）、`ROADMAP.md`、`AGENTS.md`、`TASKS.md` 与 `docs/tasks/phase5-7-taskbook.md`。
- 当前优先级：Claude 已接回架构与审查；跟进复审 `#318`（DockSpace 浮动布局恢复）与 `#319`（通用 MIME 剪贴板），随后继续 `T5-UI-07`（跨窗指针拖拽撕裂/拖回与次级浮动 HWND UIA）、`T5-PLAT-01`（图片 BMP 剪贴板与 `fuzz_clipboard_bmp`、对外拖放、托盘、系统偏好、macOS `NSMenu`；不与外部 PR `#312` 重叠）、`T5-DEV-01`（`Lunivect::Inspect`）及 `T7-GPU-01`（GLES 3.0 / GL 3.3 后端）。
