# 项目状态

> 更新：2026-12-13 · 更新者：Neon（只记录 `main` 已合并事实；待合 PR 与人工验收项单独标注）

| 项 | 状态 |
|---|---|
| 当前阶段 | **Phase 1、Phase 2、Phase 3、Phase 4 全部开发任务均已合并至 `main` 且 CI 全绿**（含 `T4-LSP-01` 增量性能优化 PR #171、`T4-AUDIT-01` 中低危解析器加固 #172、`KI-058` macOS 计时阈值修正 #174、`KI-065` D3D11On12 WARP 崩溃修复 #175、`T3-AI-02` Gemini 网页版 3 轮盲测入库 #176）。人工/硬件实机验收项统一列于下文“待负责人验收”清单。**已进入 Phase 4S（1.0 稳定化，R-01 定案）**：`docs/tasks/phase4s-taskbook.md`（PR #173）与 `specs/1.0-stable-scope.md`（`T4S-SPEC-01`，PR #177，Accepted：699 `stable` / 197 `experimental`）已合并；`RFC-0021`（PR #178，`TD-004` 与 1.0 C ABI 规则）已定案待复核合并 |
| 仓库 | <https://github.com/cux-rn/lunivect>，2026-12-04 起公开（负责人决定）；外部贡献者的 fork PR 运行工作流需要批准，也不自动合并 |
| 已合并模块 | **Core**（含 Castagnoli `lnv_crc32c`、`LnvFileSystem::seek` 与 `.lnvpak` v1 读取/打包器 #143/#147）、**Image**（Wuffs PNG/JPEG）、**Platform**（SDL3 + Host + Windows 自定义标题栏子类 + 独立 Raw Input 精确输入时间戳 #138）、**GPU**（RHI 公共层 + D3D11 含 D3D11.4 围栏/多线程保护/平面导入/`KI-065` 修复 + Vulkan + Metal，含嵌入、设备丢失恢复、2D 纹理数组、GPU 计时）、**Render2D**（图元/路径/裁剪/图层/自定义着色器/灰度与彩色字形/YUV 视频着色器）、**Text**（FreeType + HarfBuzz `hb-ot` + SheenBidi + libunibreak，含 COLRv1/COLRv0/CBDT/sbix 彩色字形）、**Animation**（缓动/解析弹簧/OKLab/关键帧/多时钟驱动 + Storyboard 时间线 #132）、**UI**（核心 + Phase 2 14 个基础控件 + Phase 3 `ListView`/`SplitView`/`Menu`/`Dialog`/`TabView` + Phase 4 `VideoView` #158 + 语义树增量事件）、**App**（承载 UI、自定义标题栏与 Windows UIA 无障碍桥 #150/#152/#156）、**Audio**（miniaudio 低层 + SpeexDSP 1.2.1 + Signalsmith Stretch 1.4.0 + KISS FFT 131.2.0；4 模式/`BITPERFECT`/EQ/限幅/变速变调/频谱/波形/BPM）、**Media**（音频 Layer 1 `dr_libs`/Layer 2 `xiph`/Layer 3 平台框架 + 自研只读元数据 + `LnvMediaAudioFeeder`；视频 Windows MF+D3D11 零拷贝/`dav1d 1.5.5`/macOS VideoToolbox+Metal/Linux `dav1d`/Android `AMediaCodec`+Vulkan 交叉编译 + `LnvMediaPlayer` + SRT/WebVTT 字幕 + 可选动态 FFmpeg 60/58 CI，关闭时三桌面零链接）、**Layout v1**（`Lunivect::LayoutSyntax` Core-only 词法/语法/语义/绑定字节码/`.lnvlb` + `layoutc` + `lnvl-ls` LSP #139/#141/#171 + `Lunivect::Layout` 运行时加载器与差量热重载）、**Game2D**（固定步长、输入映射、Sprite、Camera2D、TileMap、粒子、碰撞、`.lnvpak` 异步资产、音效池、三后端 Golden 与零链接守卫 #143/#147/#148/#149）。Render3D / Scene3D / 移动端完整适配 / 语言绑定属 Phase 6–8（`not started`） |
| 工具 | `tools/shaderc`（DXBC/SPIR-V/MSL + Render2D 自定义着色器）、`tools/metagen`（控件表/Schema/文档/`SKILL.md`/`llms.txt`）、`tools/layoutc`（`check`/`build`/`fmt`）、`tools/lnvl-ls`（零图形 stdio LSP 3.17）、Golden 框架（D3D11/Vulkan/Metal 三后端）、`tools/deps`、`tools/amalgamate`、`tools/checks/check_repo.py`（含 `NOT_IMPLEMENTED` 登记、冲突标记与 fuzz 列表守卫）、`tools/docs/api_reference.py`、`tools/brand/export.py`、`tools/bench`（Phase 1–4 基准套件含环境干扰护栏与 Linux 采集）、Android 设备运行器、CI 全绿自动合并 |
| 应用与示例 | `apps/gallery`（Gallery v1）、`apps/player-demo`（2 万首合成曲库 + 波形/FFT + Audio/Media/Layout + 背景视频/Storyboard/osu! 只读导入）、`apps/rhythm`（原创 4K 下落式音游与谱面编辑器，#160）、`examples/hello-quad`、`examples/embed-d3d11`、`examples/embed-vulkan`、`examples/hello-ui`、`examples/embed-ui`、`examples/layout-demo` |
| CI | Windows × 4（MSVC Debug/Release/ASan、clang-cl Debug）、Linux × 4（GCC Release、Clang Debug 含 X11/Wayland 与 Lua 5.4/5.5.1 正例校验、ASan+UBSan、TSan）、macOS（`macos-clang-debug`，Metal + `shared.exports` 仅导出 `lnv_*`）、Android arm64 交叉编译（NDK r30 + `shared.exports`）、libFuzzer 60 s 冒烟（26 个目标 + 列表守卫 #165）、Repository checks；打 `merge-on-green` 标签的 PR 全绿后自动合并 |
| 许可证 | MIT（ADR-0009）；第三方依赖清单与声明见 `third_party/MANIFEST.json` 与 `THIRD_PARTY_NOTICES.txt` |
| 名称可用性 | 网络、GitHub、域名、包仓库未发现冲突；商标数据库未查成，注册商标前需正式检索（BRAND.md §9，KI-001） |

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

以下 **10 项** Phase 2–4 实机/硬件/人工体验验收项无法由托管 CI 替代，统一归入 Phase 4S `T4S-VAL-01` 由负责人安排验证：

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
- **商标库正式检索**（CNIPA/USPTO/EUIPO/WIPO，`KI-001`、`T4S-BRAND-01`）；
- **第三方安全审计机构选定与启动**（`T4S-SEC-02`）；
- **架构文档非作者复核**（`T0-REVIEW`）与 **AI 评测集外部付费多模型额度**（`T3-AI-02`；免费本地/网页首轮已入库，PR #122/#129/#176）。

## 给接手者的起点
- 先读 `HANDOFF.md` 顶部 `2026-12-13` 汇总与 `docs/handoff/` 最新条目，再读 `AGENTS.md`、`TASKS.md`、`docs/tasks/phase4s-taskbook.md`（v1.0 已审定，PR #173）与 `specs/1.0-stable-scope.md`（Accepted，PR #177）。
- Phase 4S 批次 0 正在收尾：`RFC-0021`（PR #178）已定案待合并，接下来依次推进 `ADR-0018`（`T4S-ADR-01`）、#171 语义缓存差分 fuzz，并在 `RFC-0021` 与 `ADR-0018` 合并后开工 `T4S-API-01`。
