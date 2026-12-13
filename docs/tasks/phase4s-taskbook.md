# 任务书 · Phase 4S（1.0 稳定化：API/ABI 冻结、文档、安全审计、SDK 与 macOS 升 Tier 1）

> 版本：v1.0 **已审定（2026-12-13，Claude，PR #173）** · 起草：Neon · 审定：Claude（首席架构师；负责人 2026-12-04 授权决定开发方向）· 执行：Neon · 审查：Claude 或 GPT/Codex（`AGENTS.md` §3）
> 输入：`ROADMAP.md` 的 Phase 4S 条目与 Phase 4S（1.0）DoD、`DECISIONS.md`（含 2026-12-01 / 2026-12-10 R-01 决定）、`docs/tasks/phase4-taskbook.md`、`KNOWN_ISSUES.md`、`TECH_DEBT.md`、`docs/status/feature-matrix.md`、`docs/performance/01-budget.md`、`docs/validation/01-reference-apps.md`、`assets/branding/BRAND.md`、`docs/adr/0001`–`0017`、`docs/rfc/0001`–`0020`。
> 使用方式与 Phase 1–4 任务书相同：审定后同步任务表至 `TASKS.md`，按编号领取，开始前将状态改为 `in progress (<名字>, 日期)`；完成后附 PR 与验收清单。**验收标准中的每一条都必须可由 CI 或脚本复现**，人工/硬件/法务/外审验收项单独标注。**所有前置 RFC/ADR 在状态转为 `Accepted` 之前不写破坏性或公共 API 变更代码；本任务书不预设或提前决定任何未审定的公共 API 签名。**

---

## 0. 方向与取舍

Phase 4S 是负责人于 2026-12-10 定案（`DECISIONS.md` R-01）插入在 Phase 4 与 Phase 5 之间的 **1.0 稳定化阶段**，目标是在 Phase 4 功能完成后，把 1.0 范围模块从 `@stability experimental` 推进到可长期承诺的 **`v1.0.0`** 正式版，不引入新的大型功能模块：

1. **只稳定、不扩功能，严格划定 1.0 稳定范围与 1.x 边界（`DECISIONS.md` R-01）**：
   - 拟进入 1.0 稳定范围（`@stability stable`，纳入 1.0 ABI 兼容承诺）的候选模块清单，由 `T4S-SPEC-01` 逐项审定：
     - **桌面核心与 UI 链路**：`Core`（含已迁入 Core 的 `core/pak.h` 与 `lnv_crc32c`）、`Image`、`Platform`（桌面 SDL3 + Host；含 `RFC-0018` 精确输入时间戳）、`GPU`（D3D11 + Vulkan + Metal）、`Render2D`、`Text`、`Animation`（基础动画；`RFC-0016` 时间线已于 `T4S-SPEC-01` 定案为 `experimental`）、`UI`（核心 + Phase 2 基础控件 + Phase 3 扩展控件 + `RFC-0017` Windows UIA 语义树）、`Layout`（`.lnvl` v1 + `.lnvlb` + `layoutc` + 运行时加载器 + `lnvl-ls`）、`App`、**`基础 Audio`**（核心播放、四种播放模式、内容时钟、总线、EQ、限幅与 FFT tap；Stretch/BPM/波形构建器已于 `T4S-SPEC-01` 拆出标 `experimental`）。
   - **明确留在 1.x / `@stability experimental`（不随 1.0 冻结 ABI）**：
     - **Studio MVP 随 Phase 5 顺延到 1.x，不在 1.0 范围（依据 R-01 定案）**；
     - `Media`（整份 `media.h` 与 `media_ui.h` 含音频与视频解码、`LnvMediaPlayer`、字幕、`VideoView` 与可选动态 FFmpeg 后端，按 R-01 与 `T4S-SPEC-01` 标 `experimental`）；
     - `Game2D`（Phase 4 新增，按 `T4S-SPEC-01` 标 `experimental`）；
     - `Render3D` / `Scene3D`（Phase 6）、移动端完整适配（Android / iOS，Phase 7）、Windows ARM64（Phase 7）、语言绑定（Phase 8）。
   - Phase 4 遗留的 UIA 扩展能力（`ITextRangeProvider` 的 `Line`/`Paragraph` 单位、`GetBoundingRectangles`、`RangeFromPoint` 及除 `IsReadOnly` 外的富文本属性返回 `E_NOTIMPL`，审查项 `#156`）留至 Phase 5，不纳入 1.0 范围，但在文档与 `docs/status/feature-matrix.md` 中清晰标注。
2. **先清 ABI 阻塞债务，再冻结接口**：
   - `TD-004`（宿主实现的接口表 `LnvAllocator`、`LnvFileSystem`、`LnvLogSink`、`LnvJobExecutor` 等缺少 `size`/版本字段）是 1.0 ABI 冻结前必须解决的结构性破坏性变更，必须在冻结前通过 `T4S-RFC-01` 统一落地，避免 1.0 发布后无法安全追加成员。
   - 不影响公共 ABI 的内部性能优化技术债（如 `TD-005`、`TD-007`、`TD-008`、`TD-010`–`TD-014`、`TD-018`–`TD-023`、字幕区间树 `#157`）不在 Phase 4S 盲目重构，仅做盘点分类，保留到 1.x 按实测数据驱动偿还。
3. **macOS 升级为 Tier 1 桌面平台**：
   - 补齐 `Core Text` 系统字体发现（关闭 `KI-048` macOS 部分）与 `CFStringTokenizer` SA 脚本词级断行（`KI-034` macOS 部分）、`res://` APFS 大小写严格检查、macOS Core 线程/同步原语与 `T4-ANIM-02`/`T4-LSP-01` 在 macOS CI 上的测试收敛，并形成 Windows x64、Linux x64、macOS arm64 三平台对等的 SDK 与合并发行版产物；受限于无 Apple Silicon 真机或半虚拟化设备差异的项（`KI-038` Metal GPU 计时、`KI-039` `MTL_SHADER_VALIDATION=1`、`RK-09`）明确记录实机验收需求或例外。
4. **安全与合规零妥协**：
   - 集中加固全部不可信输入解析器（Image、Text/字体、Layout/LSP、Media 容器/音频/视频/字幕、`.lnvpak`、osu! 只读导入、`LnvDirFileSystem`），补齐 `KI-008` POSIX 路径逃逸防护与 osu! 设备名清洗补充项，对全部 26 个 libFuzzer 目标完成长时间 fuzz，完成第三方安全审计并清零高危问题；完成许可证审计（含 `KI-002`、`KI-031` Unicode License v3）、根 `LICENSE` 复核、`TRADEMARK.md` 发布与商标正式核验（`KI-001`）。
5. **Phase 4 基准门槛不放水**：
   - `B-LSP-INC`（1 万行 `.lnvl` 增量单字符编辑 P95 ≤ 20 ms，Phase 4 优化中）与其他关键基准一并纳入 1.0 性能回归门槛，防止稳定化期间引入退化。
6. **并发约束**：同一时间活跃开发的模块不超过 3 个；等待审查的 PR 最多 3 个（`AGENTS.md` §3 第 7 条）。

---

## 1. 通用规则

Phase 1 任务书 §0、Phase 2 任务书 §1、Phase 3 任务书 §1 与 Phase 4 任务书 §1 的 1–18 条全部适用，另加：

19. **API/ABI 冻结后变更红线**：`T4S-API-01` 完成后，所有标注 `@stability stable` 的公共头文件与 `LNV_API` 导出符号进入冻结状态；若在 RC 阶段发现必须改动稳定 API/ABI 的严重缺陷，须经 Claude 审定并记入 `DECISIONS.md`，同步更新 ABI 基线与迁移指南。
20. **统一状态词约束**：本任务书及 `TASKS.md`、`docs/status/feature-matrix.md` 中，任务与功能状态**只能**使用 `AGENTS.md` §6 规定的状态词：
    - `not started`
    - `in progress`
    - `implemented (untested on X)`（`X` 为具体平台/配置/硬件）
    - `done (CI)`
    - `blocked (原因)`
21. **不降低 DoD，硬件/外部条件缺失须显式登记例外**：无法由托管 CI 覆盖的实机/硬件/法务/审计项不得以“自动跳过”充当 `done (CI)`；若因硬件暂缺（如 R2 设备、非 NVIDIA 显卡、Apple Silicon Mac 真机）确需例外，必须由负责人确认并写入 `DECISIONS.md` 与 1.0 发布说明。
22. **仓库守卫与零链接红线持续生效**：`tools/checks/check_repo.py`（含第 9 项 `tools/checks/not_implemented.py`）、`tools/docs/api_reference.py`、`tools/deps/deps.py`、`tests/shared/check_exports.cmake`、`tools/checks/check_media_zero_link.py`、`tools/checks/check_game2d_zero_link.py` 在 Phase 4S 全程保持强制门禁。

尺寸估计：S ≈ 1–3 天、M ≈ 1–2 周、L ≈ 2–4 周（仅用于排序）。

---

## 2. 1.0 发布门槛（Release Gates）

`v1.0.0` 正式发布前，以下 7 项门槛必须全部通过（或由负责人签字确认明示例外）：

| 编号 | 门槛类别 | 必须满足的量化/可核验条件 | 对应任务 |
|---|---|---|---|
| G-01 | **API 冻结** | `T4S-SPEC-01` 审定的全部 1.0 范围模块公共头文件完成审阅并标注 `@stability stable`；未入 1.0 范围模块明确标注 `@stability experimental`；`TD-004` 宿主接口表演进机制落地；C17 与 C++17 双编译及 `docs/api/reference/` 生成物零漂移；`docs/status/feature-matrix.md` 中 `LNV_ERR_NOT_IMPLEMENTED` 登记（6 项 GPU 函数）与代码 100% 一致 | `T4S-SPEC-01`、`T4S-RFC-01`、`T4S-API-01` |
| G-02 | **ABI 承诺** | 建立 1.0 C ABI 基线快照（导出符号表、函数签名、公共结构体大小/对齐/字段偏移静态断言、枚举值回归），ABI 兼容性检查接入 `.github/workflows/ci.yml` 成为必需门禁；单个动态库 `Lunivect::Lunivect` 覆盖 1.0 全部稳定模块，三桌面平台 `shared.exports` 核对仅导出 `LNV_API`（无第三方符号泄露）；静态安装传递依赖（`KI-024`）有明确且经 CI 验证的消费路径 | `T4S-ADR-01`、`T4S-ABI-01`、`T4S-SDK-01` |
| G-03 | **文档齐备** | `docs/api/reference/` 全部 14 份参考文档与公共头同步；入门与核心模块教程（`docs/guides/`）齐备；`SKILL.md`、`llms.txt`、`llms-full.txt` 由最新元数据与稳定 API 重生成并通过校验（含 `#152` `LnvWidgetCallbacks` 推荐 C99 指定初始化器）；`docs/migration/0.x-to-1.0.md` 迁移指南发布；`docs/status/feature-matrix.md`、`KNOWN_ISSUES.md`、`TECH_DEBT.md` 刷新无过期条目 | `T4S-DOC-01`、`T4S-TEST-01` |
| G-04 | **许可证与第三方声明** | 全部 `third_party/` 依赖完成许可证审计并核对 `third_party/MANIFEST.json` 哈希（含 `KI-002` 遗留项）；`THIRD_PARTY_NOTICES.txt` 完整收录各依赖许可及 Unicode License v3 原文（`KI-031`）；根 `LICENSE`（MIT，`ADR-0009`）复核完毕、新增根 `TRADEMARK.md` 发布、`ADR-0008` 专利边界复核完毕；名称/商标在 CNIPA/USPTO/EUIPO/WIPO 完成正式检索（`KI-001`、`assets/branding/BRAND.md` §9） | `T4S-LIC-01`、`T4S-BRAND-01` |
| G-05 | **CI 全平台与 Tier 1** | Windows x64（MSVC Debug/Release/ASan、clang-cl）、Linux x64（gcc Release、clang Debug 含 X11/Wayland、ASan+UBSan、TSan）、macOS arm64（Metal、Core Text、APFS 大小写严格、`shared.exports`）均为 Tier 1 且 CI 全绿；Android arm64 交叉编译与 `shared.exports` 保持全绿；`LNV_ENABLE_MEDIA=OFF` / `LNV_ENABLE_GAME2D=OFF` 零链接检查（含三平台 `--expect-present` 反证）全绿；SDK 与合并发行版（含 `core`/`render2d`/`ui`/`full` 配置档）可复现构建在 CI 通过 | `T4S-MAC-01`、`T4S-MAC-02`、`T4S-PLAT-01`、`T4S-TEST-01`、`T4S-SDK-01` |
| G-06 | **性能回归门槛** | 关键基准建立 1.0 回归基线与告警/门禁阈值（含 `B-LSP-INC` 1 万行增量单字符编辑 P95 ≤ 20 ms、热启动框架增量 ≤ 50 ms `KI-030`、`B-R2D-UI`、`B-LIST-1M`、`B-LAYOUT-PARSE` ≤ 20 ms、`B-AUDIO-DSP`、`B-G2D-RHYTHM`、`B-MEDIA-VIDEO`、`B-SIZE`、`B-MEM`、`B-IDLE`）；本机 Release 匿名化复测报告入库 `reports/`；R2 参考设备与无虚拟显示适配器参考机实测完成或由负责人确认例外（`KI-003`、`KI-029`、`KI-030`） | `T4S-PERF-01`、`T4S-VAL-01` |
| G-07 | **安全与 Fuzz 门槛** | `tests/CMakeLists.txt` 中全部 **27 个** libFuzzer 目标完成正式长时间运行与最小化语料归档，零未修复崩溃/ASan/UBSan（已登记上游豁免除外），且满足架构师定义的四项完成标准：① **Linux + Clang libFuzzer 同时开启 ASan 与 UBSan**（`-fsanitize=fuzzer-no-link,address,undefined`、`-fno-sanitize-recover=all`，Windows ASan 仅作补充不可替代）；② **时长与覆盖饱和**：每目标至少运行 **1 小时**，且**最后 25% 时间内新增覆盖边数 ≤ 总覆盖边数的 1%**，不满足则延长至满足（单目标上限 8 小时）；③ **语料归档**：经 `-merge=1` 最小化并按每目标大小上限（默认 2 MiB）裁剪后提交至 `tests/fuzz/corpus/<target>/`；④ **工具化报告**：由 `tools/fuzz/run_campaign.py` 生成报告并给出饱和判定，全部发现崩溃登记 `KI-*` 并补回归样本与单测。`KI-008` POSIX 路径逃逸与 osu! 设备名清洗补齐并配回归测试；第三方安全审计完成，**高危（High/Critical）问题清零**，中低危问题全部修复或登记跟踪 | `T4S-SEC-01`、`T4S-SEC-02` |

---

## 3. 执行顺序与依赖图

```
批次 0（范围审定与前置规范，活跃模块 ≤ 3）：
  T4S-SPEC-01 (1.0 范围与稳定清单) ──┬──> T4S-RFC-01 (TD-004 宿主接口表演进) ──> T4S-API-01 (API 冻结与稳定标注) ──┬──> T4S-ABI-01 (ABI 门禁) ──┐
                                     │                                                                              ├──> T4S-DOC-01 (1.0 文档) ──┤
                                     ├──> T4S-ADR-01 (ABI 工具/SDK/合并发行版) ──────────────────────────────────────┼──> T4S-SDK-01 (SDK/合并版) ──┤
                                     │                                                                              │                             │
  T4S-MAC-01 (macOS Core Text/断行) ─┴──> T4S-MAC-02 (macOS Tier 1 补齐与 CI 对齐) ──────────────────────────────────┴─────────────────────────────┤
                                                                                                                                                  ├──> T4S-REL-01
  T4S-PLAT-01 (KI-008/KI-011/#164/#166) ──> T4S-SEC-01 (解析器加固与 26 目标长时 Fuzz) ──> T4S-SEC-02 (第三方安全审计与清零) ───────────────────────┤    (1.0 RC 与发布)
                                                                                                                                                  │
  T4S-LIC-01 (许可审计/NOTICE/TRADEMARK) ─────────────────────────────────────────────────────────────────────────────────────────────────────────┤
  T4S-BRAND-01 (商标正式核验/品牌收尾) ────────────────────────────────────────────────────────────────────────────────────────────────────────────┤
  T4S-PERF-01 (1.0 性能回归门槛与复测) ────────────────────────────────────────────────────────────────────────────────────────────────────────────┤
  T4S-TEST-01 (未测路径补测与矩阵收敛) ────────────────────────────────────────────────────────────────────────────────────────────────────────────┤
  T4S-VAL-01 (负责人全量实机/硬件验收) ────────────────────────────────────────────────────────────────────────────────────────────────────────────┘
```

建议批次（每批严格遵守：活跃开发模块 ≤ 3、待审 PR ≤ 3）：

| 批次 | Neon（主要执行） | Claude（架构与审查） | 负责人 |
|---|---|---|---|
| 0（范围与前置决策） | 起草 `T4S-SPEC-01`（1.0 稳定模块清单）、`T4S-RFC-01`（`RFC-0021`，`TD-004` 宿主接口表与 ABI 兼容规则）、`T4S-ADR-01`（`ADR-0018`，ABI 门禁工具 + `KI-024` 静态安装 + 合并发行版/SDK 方案） | 审定 `phase4s-taskbook.md`、`T4S-SPEC-01`、`RFC-0021`、`ADR-0018` 并记入 `DECISIONS.md` | 启动商标正式检索（`KI-001`）、接洽第三方安全审计机构、确认 Opus 外部仓库策略（R-18） |
| 1（接口定型 + macOS 补齐 + 安全前置） | `T4S-API-01`（落地 `TD-004`/`TD-017` 与 `@stability` 标注）；`T4S-MAC-01`（macOS `Core Text` 字体发现与 `CFStringTokenizer`）；`T4S-PLAT-01`（`KI-008` POSIX 路径约束、`KI-011`、`KI-013`、`#164`、`#166`、`KI-009`/`TD-009` 收口） | 审查；逐头文件复核 API 冻结面 | 推进 `T4S-VAL-01` 中不依赖 4S 改动的实机验收（Gallery、R2 性能、BITPERFECT 回环、变速变调听感、`player-demo`、Narrator/NVDA） |
| 2（ABI 门禁 + macOS Tier 1 + 安全 Fuzz） | `T4S-ABI-01`（ABI 基线快照与 CI 门禁）；`T4S-MAC-02`（macOS APFS 大小写、线程/同步 CI、反证检查与 `T4-ANIM-02`/`T4-LSP-01` 收敛）；`T4S-SEC-01`（osu! 补充设备名清洗、全解析器自审与 26 目标长时间 Fuzz） | 审查；确认 ABI 门禁覆盖率与 Fuzz 报告 | 推进视频硬解 1 小时、Rhythm 240 Hz、Opus 72 小时、Android/macOS 真机硬解验收；交付外部安全审计 |
| 3（许可合规 + 性能门槛 + 测试收敛） | `T4S-LIC-01`（`KI-002`/`KI-031`、`deps.py notices`、`LICENSE` 复核与 `TRADEMARK.md`）；`T4S-PERF-01`（1.0 性能回归门槛、`KI-030` 适配器对比）；`T4S-TEST-01`（`#162` FFmpeg ABI、D3D11/Vulkan 未测路径、`feature-matrix.md` 全量收敛） | 审查；核对许可/专利边界与性能基线 | 复核 `LICENSE`/`TRADEMARK.md`/`THIRD_PARTY_NOTICES.txt` 与 `ADR-0008` 专利声明；跟进外部安全审计问题清单 |
| 4（SDK/合并版 + 文档 + 外审修复） | `T4S-SDK-01`（`KI-024`、`amalgamate` `ui`/`full`、三桌面 SDK 可复现构建）；`T4S-DOC-01`（API 参考、教程、`SKILL.md` `#152`、迁移指南）；`T4S-SEC-02`（修复外审高危与中低危问题）；`T4S-BRAND-01`（轮廓版字标 `KI-007`、`KI-006`） | 审查；复核全部外部文档与可复现构建校验 | 确认外部安全审计高危清零报告；确认商标正式检索结论 |
| 5（RC 冻结与 1.0 发布） | `T4S-REL-01`（RC 试构建、更新 `CMakeLists.txt` 与 `core/base.h` 版本号、逐项核对 G-01–G-07 与 Phase 4S DoD、生成 `CHANGELOG.md` 与校验和） | 终审全部 DoD 与已知限制清单 | 最终签字确认 `v1.0.0` 发布与例外项（如有） |

---

## 4. 前置决策、ADR 与 RFC（均在审定转 `Accepted` 后才进入实现）

> **强制规则**：下表只列出每份规范必须决定的问题，**不在本任务书中提前决定任何公共 API 签名或枚举值**。

| ID | 编号 | 内容 | 必须决定的事 | 依赖 | 尺寸 | 状态 |
|---|---|---|---|---|---|---|
| T4S-SPEC-01 | 1.0 稳定范围清单（`specs/1.0-stable-scope.md`，写入 `DECISIONS.md`） | 1.0 稳定模块边界与 `LNV_ERR_NOT_IMPLEMENTED` 处置 | 逐模块确定 1.0 `@stability stable` vs `@stability experimental` 清单（重点明确：`Animation` 时间线、**`基础 Audio`**、`Media` 音频与视频、`Game2D`、`lnvl-ls` 的归属）；确认 `docs/status/feature-matrix.md` 中 6 个仍返回 `LNV_ERR_NOT_IMPLEMENTED` 的 GPU 函数在 1.0 中的保留策略与文档表述；确认公共解析器是否继续约定进程使用 `"C"` locale 还是在 Core 新增 locale 无关浮点解析 | — | S | `done (PR #177, Accepted)` |
| T4S-RFC-01 | `RFC-0021`（`docs/rfc/0021-...`） | 宿主接口表演进机制（解决 `TD-004`）与 1.0 ABI 兼容规则 | 盘点全部由宿主填充并传入库内的接口表/回调结构体（至少包括 `LnvAllocator`、`LnvFileSystem`、`LnvLogSink`、`LnvJobExecutor`、`LnvPlatformHostServices`、`LnvListModel`、`LnvMediaReader`、`LnvWidgetCallbacks`、`LnvGpuBackend`，核查各自是否属于 1.0 稳定面并需要演进保护），统一决定加 `size` 字段还是按版本号查询函数表；定义 1.0 之后结构体追加成员、枚举扩展与废弃标记的兼容规则 | T4S-SPEC-01 | M | `not started` |
| T4S-ADR-01 | `ADR-0018`（`docs/adr/0018-...`） | 1.0 ABI 门禁工具、静态安装依赖（`KI-024`）与 SDK/合并发行版方案 | 1) 选定 CI ABI 兼容性检查工具/脚本与基线文件位置（例如基于公共头反射/导出符号表 + 跨平台布局 `_Static_assert` 测试，覆盖 Windows/Linux/macOS）；2) 决定 `KI-024` 二选一方案（将 `SDL3::SDL3-static` 一并安装进导出集，或在 `LunivectConfig.cmake` 中 `find_dependency(SDL3)`）；3) 确定 `tools/amalgamate/amalgamate.py` 的 `ui`/`full` 配置档范围、三桌面 SDK 归档目录布局及可复现构建校验方法 | T4S-SPEC-01 | S | `not started` |

---

## 5. 任务清单

### 5.1 API 冻结与 ABI 门禁

#### T4S-API-01 1.0 范围模块公共 API 审阅、冻结与 `@stability stable` 标注
- **范围**：`include/lunivect/` 下全部公共头文件（`core.h`、`core/*.h`、`image.h`、`platform.h`、`gpu.h`、`gpu_d3d11.h`、`gpu_vulkan.h`、`gpu_metal.h`、`backend/gpu.h`、`app.h`、`render2d.h`、`render2d_text.h`、`text.h`、`animation.h`、`ui.h`、`ui_widgets.h`、`layout.h`、`audio.h`、`media.h`、`media_ui.h`、`game2d.h`、`config.h`，具体稳定清单以 `T4S-SPEC-01` 定案为准）、`include/lunivect/shaders/render2d_custom.hlsli`、`src/render2d/shaders/render2d.hlsl`、`src/` 对应实现与调用方、`tests/`、`tools/checks/check_repo.py`、`docs/status/feature-matrix.md`、`TECH_DEBT.md`
- **交付**：
  - 按已接受的 `RFC-0021` 落地 `TD-004`（宿主接口表 `size`/版本字段及越界/旧版本安全校验），同步更新全部库内调用点、示例、测试与 `TECH_DEBT.md`；
  - 逐文件审阅所有公共头文件：按 `T4S-SPEC-01` 标注 `@stability stable` 或 `@stability experimental`；核对前缀一致性、`@thread`/`@ownership`/`@return` 注释、指针空值与错误码文档、C17/C++17 兼容与零 OS 头文件泄露；补记 PR `#150` 非阻塞项（在 `lnv_a11y_win32_create` 注释写明：嵌入式宿主 UI 线程完全未初始化 COM 时，Lunivect 会代为初始化 STA）；
  - 偿还 `TD-017`：抽取共享 `.hlsli` 片段让 `src/render2d/shaders/render2d.hlsl` 与 `include/lunivect/shaders/render2d_custom.hlsli` 共用同一份 SDF/R8 裁剪与颜色编码实现，消除手动同步漂移风险；
  - 逐项核对 `docs/status/feature-matrix.md` 中“未实现登记”表的 6 个 GPU 函数，确认与 1.0 承诺一致。
- **验收标准与测试要求**：
  - 自动化（CI）：全量 C17 与 C++17 双编译通过；针对 `TD-004` 新增旧尺寸/过小 `size`/非法版本结构体兼容与拒载单测；`tools/checks/check_repo.py`（含公共头无 OS 头、模块依赖图、`LNV_ERR_NOT_IMPLEMENTED` 第 9 项）全绿；`r2d_v2` 三后端 Golden 在 `TD-017` 重构后 0 像素回归；全平台预设与 ASan/UBSan/TSan 全绿。
- **完成的判定方式**：所有 1.0 范围头文件 `@stability` 标注与 `TD-004`/`TD-017` 变更经审查合并至 `main`，CI 全平台预设与仓库守卫全绿，即判定为 `done (CI)`。
- **不在范围**：1.x 模块的新功能扩展。
- **依赖**：T4S-SPEC-01, T4S-RFC-01 · **尺寸**：L · **状态**：`not started`

#### T4S-ABI-01 ABI 兼容性基线与 CI 门禁
- **范围**：`CMakeLists.txt`、`tests/shared/check_exports.cmake`、`tests/core/`、`tools/checks/`（新增 ABI 检查脚本与自测，按 `ADR-0018` 定名）、ABI 基线文件（路径由 `ADR-0018` 确定，如 `specs/` 下）、`.github/workflows/ci.yml`
- **交付**：
  - 确认单个动态库 `Lunivect::Lunivect`（`LNV_BUILD_SHARED=ON`）包含全部 1.0 稳定模块，且 Windows/Linux/macOS 三平台 `shared.exports` 严格核对仅导出 `LNV_API`（无第三方符号泄露）；
  - 按 `ADR-0018` 落地 1.0 C ABI 基线快照与自动化检查：覆盖稳定导出符号集合（禁止删除或改名稳定符号）、公共结构体大小/对齐/字段偏移编译期静态断言（`_Static_assert`）、枚举常量数值回归校验；
  - 将 ABI 检查接入 `.github/workflows/ci.yml` 成为必需门禁，并附带至少 3 项违规自测（删稳定符号、改结构体偏移、增非 `lnv_` 导出符号均须触发检查失败）。
- **验收标准与测试要求**：
  - 自动化（CI）：三桌面平台 `LNV_BUILD_SHARED=ON` 构建、`shared.exports` 与 ABI 门禁脚本全部通过；违规自测在 CI 中全部按预期拦截；Android arm64 交叉编译 `shared.exports` 继续通过。
- **完成的判定方式**：ABI 基线入库且 CI 门禁与违规自测全绿并合并至 `main`（注意 `KI-059` 修改 `.github/workflows/*` 时的合并流程），即判定为 `done (CI)`。
- **依赖**：T4S-ADR-01, T4S-API-01 · **尺寸**：M · **状态**：`not started`

---

### 5.2 macOS 升 Tier 1 与跨平台缺口补齐

#### T4S-MAC-01 macOS 系统字体发现（`Core Text`）与 SA 脚本断行（`CFStringTokenizer`）
- **范围**：`src/text/CMakeLists.txt`、`src/text/platform_macos.m`（新增）、`src/text/platform_stub.c`、`src/text/text_internal.h`、`src/text/font_match.c`、`src/text/boundaries.c`、`tests/text/test_text.c`、`tests/text/test_unicode_breaks.c`、`apps/gallery/`、`KNOWN_ISSUES.md`、`docs/status/feature-matrix.md`
- **交付**：
  - 按 `ADR-0005` 与 `RFC-0008` 实现 macOS `Core Text` 系统字体发现与多脚本回退（解决 `KI-048` macOS 部分），使 macOS 上不传自定义 `LnvUiDesc::fonts` 直接运行 Gallery 时中文/日文/拉丁/符号/Emoji 正常渲染而非 `.notdef`；
  - 按 `ADR-0005`（2026-12-04 修订，`KI-034`）在 `src/text/platform_macos.m` 接入 `CFStringTokenizer` 实现 macOS 上泰文、老挝文、高棉文、缅甸文等 `SA` 无空格脚本词级断行；
  - 遵守 `ADR-0012` 与仓库规范：Objective-C/Apple 系统头严格隔离在 `src/text/platform_macos.m` 内，公共头文件保持纯 C17/C++17。
- **验收标准与测试要求**：
  - 自动化（CI）：在 `macos-clang-debug`（及 `T4S-MAC-02` 评估新增的 macOS Release 预设）上新增不传自定义字体的系统字体发现与多脚本排版测试、泰文 `SA` 脚本词级断行测试，以及多线程并发排版与零泄漏检查；`apps/gallery` 离屏冒烟无 `.notdef`；`shared.exports` 不泄露 CoreText 符号；
  - 人工/硬件项（标注 `manual`）：Apple Silicon Mac 真机目视核对 Gallery 多语言页渲染。
- **完成的判定方式**：macOS CI 全部字体发现、SA 断行与 Gallery 冒烟测试通过，且更新 `KI-048`/`KI-034`/`docs/status/feature-matrix.md` 并合并至 `main`，即判定为 `done (CI)`（真机目视归 `T4S-VAL-01`）。
- **不在范围**：Android `AFontMatcher` 与 NDK ICU4C 断行（留 Phase 7）。
- **依赖**：— · **尺寸**：M · **状态**：`not started`

#### T4S-MAC-02 macOS Tier 1 能力补齐与全平台 CI 对齐
- **范围**：`src/core/fs.c`、`src/core/thread.c`、`tests/core/`、`tests/animation/`、`tests/layout/`、`CMakePresets.json`、`.github/workflows/ci.yml`、`docs/status/feature-matrix.md`、`KNOWN_ISSUES.md`
- **交付**：
  - 补齐 macOS `res://` 目录文件系统（`LnvDirFileSystem`，`src/core/fs.c`）在 APFS（默认大小写不敏感）上的大小写严格比对（与 Windows 最终路径比对语义对齐）；
  - 核查并完善 macOS 线程、互斥、条件变量、once、信号量、CPU 核数查询在 macOS CI 的测试覆盖，将 `docs/status/feature-matrix.md` 中相关 `implemented (untested on macOS)` 收敛为 `done (CI)`；对 `src/core/thread.c` 在 Apple 平台上的 `lnv_thread_set_priority` 评估实现（如 QoS / `pthread_set_qos_class_self_np`）或正式固化 `LNV_ERR_UNSUPPORTED` 契约并配测试；
  - 补齐 PR `#149` 非阻塞项：macOS 的 `LNV_ENABLE_GAME2D=OFF` 零链接检查增加 `--expect-present` 反证；
  - 核实 `T4-ANIM-02`（Animation 时间线）与 `T4-LSP-01`（`lnvl-ls`）在 Linux 与 macOS CI 的完整测试运行，将 `docs/status/feature-matrix.md` 中两项 `implemented (untested on Linux/macOS)` 收敛为 `done (CI)`；
  - 在 `.github/workflows/ci.yml` 评估增加 macOS Release 预设覆盖（控制 runner 排队时间，参考 `KI-005`），并在文档中明确 `KI-038`（Metal GPU 计时）与 `KI-039`（半虚拟化设备 `MTL_SHADER_VALIDATION=1`）在 1.0 中的限制表述。
- **验收标准与测试要求**：
  - 自动化（CI）：macOS CI 通过 APFS 大小写错误拒绝测试、全部 Core 并发测试、`LNV_ENABLE_GAME2D` 正反证零链接检查、`T4-ANIM-02` 与 `T4-LSP-01` 协议测试；Linux CI 同样通过 `T4-ANIM-02` 与 `T4-LSP-01` 全部测试；
  - 人工/硬件项（标注 `manual`）：Apple Silicon Mac 真机验证 `MTL_SHADER_VALIDATION=1` 与 Metal 真实渲染（`KI-039`、`RK-09`）。
- **完成的判定方式**：macOS CI（含新补齐测试与 `shared.exports`）及 Linux CI 对应测试全部通过并更新 `docs/status/feature-matrix.md` 合并至 `main`（注意 `KI-059`），即判定为 `done (CI)`。
- **依赖**：T4S-MAC-01 · **尺寸**：M · **状态**：`not started`

#### T4S-PLAT-01 跨平台已知缺陷与审查遗留清理（路径安全、定时器、CI 脚本）
- **范围**：`src/core/fs.c`、`src/core/time.c`、`src/core/thread.c`、`tools/ci/merge_on_green.py`、`tools/ci/test_merge_on_green.py`、`tests/core/`、`KNOWN_ISSUES.md`、`TECH_DEBT.md`
- **交付**：
  - **`KI-008`（POSIX 目录沙盒安全）**：在 `src/core/fs.c` 的 Linux/macOS `LnvDirFileSystem` 中实现符号链接逃逸防护（Linux 优先 `openat2(RESOLVE_BENEATH)` 并在不支持内核回退逐级 `O_NOFOLLOW` 检查；macOS 逐级 `O_NOFOLLOW` + 规范路径核对），使根目录内指向根外的符号链接被确定拒绝；
  - **`#164` & `KI-009`/`TD-009` 收口**：优化 `src/core/time.c` Windows `lnv_sleep_ns`，将高精可等待定时器句柄改为每线程缓存并在线程退出时安全释放（消除高频路径反复创建/销毁句柄开销）；核实 `KI-009` 与 `TD-009` 已随 `KI-058`（PR `#164`）解决并在 `KNOWN_ISSUES.md`/`TECH_DEBT.md` 中关闭；
  - **`KI-011`**：`src/core/thread.c` 的 Linux `lnv_cpu_info` 兼容 cgroup v1/v2 CPU 配额读取（取亲和性掩码核数与 cgroup 配额上限的较小值），避免容器内工作线程池过度创建线程；
  - **`KI-013`**：在 Windows 上编写并运行验证测试，核实注册了 `LNV_THREAD_PRIORITY_AUDIO`（MMCSS）的线程直接退出时系统资源是否正常回收，必要时在 `src/core/thread.c` 线程包装入口退出前显式调用 `AvRevertMmThreadCharacteristics`；
  - **`KI-012` / `KI-016` / `KI-056`**：核查 `GetFinalPathNameByHandleW(FILE_NAME_NORMALIZED)` 在特殊卷上的报错说明（`KI-012`）；在 Windows CI 测试日志中显式打印 D3D11 调试层是否可用（`KI-016`）；复查 `KI-056` Linux Wayland headless Weston 在长期 CI 中的稳定性；
  - **`#166`**：修复 `tools/ci/merge_on_green.py` 评论去重逻辑，改为分页读取全部 PR 评论（而非仅第一页 100 条），并在 `tools/ci/test_merge_on_green.py` 补齐多页自测。
- **验收标准与测试要求**：
  - 自动化（CI）：Linux/macOS CI 新增符号链接逃逸（含多级符号链接与循环链接）拒绝测试；Windows CI 通过 `time.short_sleep_resolution` 与高频调用压力测试（ASan 零句柄/内存泄漏）；Linux CI 新增 cgroup v1/v2 配额解析单测；Windows CI 通过重复创建/退出音频优先级线程压测；`test_merge_on_green.py` 多页评论去重自测通过。
- **完成的判定方式**：上述事项代码与测试全部合并至 `main`，CI 全绿且 `KNOWN_ISSUES.md` / `TECH_DEBT.md` 同步更新，即判定为 `done (CI)`。
- **依赖**：— · **尺寸**：M · **状态**：`not started`

---

### 5.3 安全加固、Fuzz 与第三方安全审计

#### T4S-SEC-01 不可信输入解析器加固与 27 目标长时间 Fuzz 门禁
- **范围**：`apps/player-demo/osu_importer.c`、`tests/apps/test_player_demo.c`、`tests/fuzz/`、`tools/fuzz/`、`.github/workflows/fuzz-extended.yml`、`third_party/CMakeLists.txt`、`docs/security/02-parser-self-audit.md`（新增）、`reports/`、`KNOWN_ISSUES.md`、`TECH_DEBT.md`
- **交付**：
  - **osu! 路径清洗补充加固（对齐并复用 `src/core/fs.c`）**：拒绝 `CON`/`NUL`/`AUX`/`PRN`/`CONIN$`/`CONOUT$`/`COM0`–`9`/`LPT0`–`9`/`COM¹`–`³`/`LPT¹`–`³`、尾随 `.`/空格与 `0x7F`（复用 `lnv_path_normalize` 单一事实来源），补单测与 `tests/fuzz/corpus/osu_parser/` 语料；
  - **系统性解析器自审**：对照硬上限、整数溢出、越界访问、路径穿越与 locale 约定，逐一复查仓库内全部不可信输入解析器（Image Wuffs、Text/FreeType/HarfBuzz/SheenBidi、Layout 词法/语法/语义增量/绑定/`.lnvlb`、`lnvl-ls` JSON-RPC、Media 音频/视频容器/元数据/字幕、`.lnvpak`、Rhythm `.lnvchart`/`.lnvcalib`、osu! 解析器、路径规范化与 `LnvDirFileSystem`），形成 `docs/security/02-parser-self-audit.md` 供第三方审计输入；
  - **27 目标长时间 Fuzz 活动（G-07 正式完成标准，PR #191 架构师审定）**：对 `tests/CMakeLists.txt`（`LNV_FUZZ_TARGETS`）中全部 **27 个** libFuzzer 目标执行长时间 fuzz，须同时满足四项硬标准：
    1. **平台与检测器**：在 **Linux** 上使用 Clang libFuzzer 同时开启 **ASan + UBSan**（`-fsanitize=fuzzer-no-link,address,undefined` 与 `-fno-sanitize-recover=all`）；Windows ASan 活动仅作补充，不能替代 Linux ASan+UBSan；
    2. **时长与覆盖饱和**：每个目标至少运行 **1 小时（3600 s）**，且在**最后 25% 时间内新增覆盖边数不超过总覆盖边数的 1%**；未饱和的目标继续延长直至满足，单目标最多 **8 小时**；
    3. **最小化语料归档**：使用 `-merge=1` 最小化并按每目标大小上限（默认 **2 MiB**，超出时保留覆盖贡献最高样本且保留既有回归种子）裁剪后提交至 `tests/fuzz/corpus/<target>/`，使常规 CI 的 60 s 冒烟测试从更强基线开始；
    4. **工具化报告与缺陷闭环**：由 `tools/fuzz/run_campaign.py` 直接生成 JSON/Markdown 报告入库 `reports/`（标注平台、检测器、提交号、每目标时长、执行次数、覆盖时间线与饱和判定，严禁手写数字），发现的全部崩溃须登记 `KI-*` 并附最小化复现样本与回归单元测试；
    - 全部 27 个目标清单：
      - Core（3）：`utf8`、`path`、`lnvpak`；
      - Image（2）：`image_png`、`image_jpeg`；
      - Render2D（1）：`r2d_path`；
      - Text（2）：`font`、`text_layout`；
      - UI（1）：`text_field`；
      - Media（11）：`media_wav`、`media_flac`、`media_mp3`、`media_ogg_opus`、`media_ogg_vorbis`、`media_meta_id3`、`media_meta_flac`、`media_meta_ogg`、`media_meta_mp4`、`media_video_container`、`media_subtitle`；
      - Layout / LSP（5）：`layout_syntax`、`layout_bind`、`layout_sema_inc`、`layout_binary`、`lnvl_lsp`；
      - Apps（2）：`rhythm_chart`、`osu_parser`；
  - **第三方 Sanitizer 豁免复核**：检查 `KI-052`（`libogg`）、`TD-015`（`SheenBidi`）、`TD-016`（`FreeType`）上游版本是否已有修复，确认保留或移除例外。
- **验收标准与测试要求**：
  - 自动化（CI）：新增 osu! 设备名拒载单测与语料；全部 27 个 libFuzzer 目标在 CI 60 s 冒烟与 ASan+UBSan 构建中 100% 通过；`tools/fuzz/test_run_campaign.py` 自测全绿；
  - 长时间活动复现：通过手动触发工作流 `.github/workflows/fuzz-extended.yml`（或 Linux 本机 `tools/fuzz/run_campaign.py`）跑完 27 个目标的 Linux Clang ASan+UBSan 活动，在 `reports/` 归档工具生成的汇总与饱和判定报告、在 `tests/fuzz/corpus/` 归档 `-merge=1` 最小化语料（≤ 2 MiB/目标），且 0 未修复崩溃。
- **完成的判定方式**：自审清单与加固修复全部合并、全部 27 目标满足 G-07 四项完成标准（Linux ASan+UBSan、≥ 1 h 且覆盖饱和、`-merge=1` 语料归档、工具报告 0 未修复缺陷）、CI 全绿，即判定为 `done (CI)`。
- **依赖**：T4S-PLAT-01 · **尺寸**：L · **状态**：`in progress`

#### T4S-SEC-02 第三方安全审计与高危问题清零
- **范围**：全仓库安全相关模块、`docs/security/03-third-party-audit.md`（新增脱敏闭环记录）、`DECISIONS.md`、`KNOWN_ISSUES.md`
- **交付**：
  - 协助负责人选定的第三方安全审计团队获取审计输入（`docs/security/01-threat-model.md`、`02-parser-self-audit.md`、Fuzz 语料与构建说明）；
  - 对审计发现的全部问题按严重级别分级登记：所有 **Critical / High** 级问题在 1.0 发布前必须 100% 修复并附先复现后验证的自动化回归测试；Medium / Low 级问题尽量在 4S 修复，确需延后的须经架构师与负责人确认并记入 `KNOWN_ISSUES.md`；
  - 在 `docs/security/03-third-party-audit.md` 归档脱敏后的审计范围、问题闭环记录与复测结论。
- **验收标准与测试要求**：
  - 自动化（CI）：每项已修复的审计缺陷均配有失败复现 → 修复通过的自动化回归测试（ASan/UBSan/TSan 全绿）；
  - 人工/外部验收（标注 `manual`）：第三方审计方出具复测确认（高危问题清零），负责人确认签收。
- **完成的判定方式**：第三方安全审计完成、全部高危问题修复经 CI 回归通过并获审计方与负责人确认，即判定为 `done (CI)`（人工签收记录归档完毕）。
- **依赖**：T4S-SEC-01（及负责人选定审计机构） · **尺寸**：L · **状态**：`blocked (待负责人选定并启动第三方安全审计)`

---

### 5.4 许可证、商标与合规

#### T4S-LIC-01 许可证审计、`THIRD_PARTY_NOTICES.txt` 补全与 `LICENSE` / `TRADEMARK.md` 发布
- **范围**：`LICENSE`（已有，复核）、`TRADEMARK.md`（新增）、`THIRD_PARTY_NOTICES.txt`、`third_party/MANIFEST.json`、`tools/deps/deps.py`、`tools/deps/test_deps.py`、`docs/adr/0009-project-license.md`、`docs/adr/0008-media-backends.md`、`KNOWN_ISSUES.md`
- **交付**：
  - 逐项核查 `third_party/MANIFEST.json` 全部运行时与构建期依赖的许可原文与 SHA-256，收口 `KI-002`：复核 `dav1d 1.5.5` 官方源站校验与 `Wuffs` 的 `"MIT OR Apache-2.0"` / 双许可适用说明；
  - 解决 `KI-031`：从 `unicode.org` 获取并核对 Unicode License v3 原文（覆盖 `libunibreak`、`HarfBuzz`、`SheenBidi` 与 `emoji-data.txt` 的 Unicode 数据表），扩展 `tools/deps/deps.py notices` 支持收录不属于单个 `third_party/` 子目录的公共许可声明并补 `test_deps.py` 自测，重新生成 `THIRD_PARTY_NOTICES.txt`；
  - 复核仓库根目录既有 `LICENSE`（MIT，与已接受的 `ADR-0009` 一致），起草并发布根目录 `TRADEMARK.md`（明确 Lunivect 名称与 `assets/branding/` 13 个品牌 SVG 资产的使用边界，引用 `assets/branding/BRAND.md`）；
  - 核对 `docs/adr/0008-media-backends.md`（Media 后端专利与可选动态 LGPL FFmpeg 边界）对外发布声明，供负责人终审。
- **验收标准与测试要求**：
  - 自动化（CI）：`tools/deps/deps.py` 依赖哈希校验、声明一致性检查与 `test_deps.py` 全绿；`tools/checks/check_repo.py` SPDX 许可证头检查全绿；
  - 人工/法务项（标注 `manual`）：负责人复核并批准 `LICENSE`、`TRADEMARK.md`、`THIRD_PARTY_NOTICES.txt` 与 `ADR-0008` 专利声明。
- **完成的判定方式**：CI 依赖与声明一致性检查全绿、负责人批准全部法律/许可文件且合并至 `main`，即判定为 `done (CI)`。
- **依赖**：— · **尺寸**：S · **状态**：`not started`

#### T4S-BRAND-01 名称/商标正式核验与品牌资产收尾
- **范围**：`assets/branding/BRAND.md`、`BRAND.md`、`assets/branding/`、`tools/brand/export.py`、`tools/brand/icons.sha256`、`KNOWN_ISSUES.md`、`docs/status/feature-matrix.md`
- **交付**：
  - 配合负责人完成 `KI-001`（`assets/branding/BRAND.md` §9）中 CNIPA、USPTO、EUIPO、WIPO 商标数据库的正式检索，将检索日期、检索类别与结论记入 `assets/branding/BRAND.md` §9 与 `DECISIONS.md`；
  - 解决 `KI-007`：通过 `tools/brand/export.py` 或受控流程生成字标“描边转路径”的轮廓版派生 SVG 并纳入校验清单；
  - 核实 `KI-006`：`tools/brand/export.py` 已产出 `favicon.ico` 兜底文件，确认 `assets/branding/BRAND.md` §6.6 与导出集合一致后关闭 `KI-006`；
  - 在域名与商标核验完成后确认反向域名 `app-id` 规范（供 Linux desktop / 打包使用）。
- **验收标准与测试要求**：
  - 自动化（CI）：`tools/brand/export.py` 导出校验与 `tools/brand/icons.sha256` 检查在 CI 通过；
  - 人工项（标注 `manual`）：负责人完成并确认四大商标库检索结论及 `app-id` 选定。
- **完成的判定方式**：商标正式核验结论入档、品牌派生资产校验在 CI 通过并关闭 `KI-001`/`KI-006`/`KI-007`，即判定为 `done (CI)`。
- **依赖**：— · **尺寸**：S · **状态**：`blocked (待负责人完成商标库正式检索)`

---

### 5.5 性能回归门槛与测试覆盖补齐

#### T4S-PERF-01 1.0 性能回归门槛建立与基准复测
- **范围**：`tools/bench/bench.py`、`tools/bench/test_bench.py`、`benchmarks/`、`reports/`、`docs/performance/01-budget.md`、`KNOWN_ISSUES.md`、`TECH_DEBT.md`、`.github/workflows/ci.yml`（按需）
- **交付**：
  - 建立 1.0 性能回归门槛配置与自动比对脚本（基于 `schemas/benchmark-report.schema.json`）：
    - 纳入 `B-LSP-INC`（1 万行 `.lnvl` 增量单字符编辑 P95 ≤ 20 ms，防止回退）；
    - 纳入热启动框架增量 ≤ 50 ms（`KI-030`）、`B-LAYOUT-PARSE` ≤ 20 ms（`KI-053`）、`B-R2D-UI`、`B-LIST-1M`、`B-AUDIO-DSP`、`B-G2D-RHYTHM`、`B-MEDIA-VIDEO`、`B-SIZE`、`B-MEM`、`B-IDLE`；
    - 明确区分 CI 防明显退化松阈值（非 sanitizer Release）与本机/参考机严格发布门槛，并复用 `bench.py` 环境干扰检测；
  - 执行 `KI-030` 遗留对比实验：在基线程序对比 `NULL` 适配器与 `EnumAdapterByGpuPreference` 高性能适配器各 30 次并单独计时 `CreateDXGIFactory2`/枚举/WARP，若显式选择显著更快则同步优化 `App`；
  - 核查审查遗留项 `#157`（字幕查询在开头存在超长字幕时最坏 O(N)）：以基准数据评估是否影响 1.0 体验，若不阻塞则正式登记入 `TECH_DEBT.md` 留 1.x 改区间树；
  - 产出 1.0 候选版全套本机 Release 匿名化基准报告入库 `reports/`（未覆盖硬件/平台明确标 `not tested`）。
- **验收标准与测试要求**：
  - 自动化（CI）：`tools/bench/test_bench.py` 新增回归门槛比对单测并全绿；基准烟雾测试在 CTest 通过；报告通过 `schemas/benchmark-report.schema.json` 校验且无个人进程名/虚拟适配器产品名泄露；
  - 人工/硬件项（标注 `manual`）：R2 设备性能与无虚拟显示适配器参考机热启动绝对值复测（归 `T4S-VAL-01`）。
- **完成的判定方式**：回归门槛脚本与自测在 CI 全绿、1.0 候选版基准报告入库且全部可测门槛达标，即判定为 `done (CI)`。
- **依赖**：T4S-API-01, T4S-PLAT-01 · **尺寸**：M · **状态**：`not started`

#### T4S-TEST-01 未测路径补测与功能矩阵收敛
- **范围**：`tests/gpu/`、`tests/media/`、`.github/workflows/ci.yml`、`docs/status/feature-matrix.md`、`KNOWN_ISSUES.md`
- **交付**：
  - **补测 `docs/status/feature-matrix.md` 中可自动化验证的 `untested` 项**：
    - GPU D3D11：补充低功耗适配器选择、`IMMEDIATE`（在支持 tearing 环境下或参数/能力校验）与 `FIFO` 呈现模式的自动化测试；
    - Media 动态 FFmpeg（`#162`）：在可控测试环境中补测 `libavcodec`/`libavutil` **59/57** 与 **61/59** 两组 ABI 兼容路径（若 CI 镜像不提供对应版本共享库，设计最小 ABI 桩库/偏移校验测试以验证加载、符号解析与版本分发逻辑，并在 `docs/status/feature-matrix.md` 精确注明已测范围）；
  - **明确登记无法由 CI 覆盖的硬件/工具限制**：Vulkan 1.1/1.2 `VK_KHR_dynamic_rendering`、Linux 真实显卡驱动交换链（`KI-021`）、非 NVIDIA 显卡 Golden 对比（`KI-018`）、DXC 调试名依赖（`KI-020`）、UIA 留 Phase 5 的 `E_NOTIMPL` 项（`#156`）及 `KI-014`/`KI-015`/`KI-028`/`KI-042`/`KI-049`/`KI-051`；
  - **全量刷新 `docs/status/feature-matrix.md`**：补齐 Phase 4 实际已完成但矩阵尚未同步的条目（例如 `Game2D` 当前仍标 `not started`、已关闭的 `KI-050` 仍挂在 `ListView` 行、以及 `Animation` 时间线与 `lnvl-ls` 在 Linux/macOS CI 验证后的状态），确保所有行仅使用规定的状态词。
- **验收标准与测试要求**：
  - 自动化（CI）：新增 D3D11 呈现模式/适配器测试与 FFmpeg 59/57、61/59 ABI 测试在 CI 通过；`tools/checks/check_repo.py` 全绿；`docs/status/feature-matrix.md` 无过时或非法状态词。
- **完成的判定方式**：补测 PR 与全量刷新的 `docs/status/feature-matrix.md` 合并至 `main` 且 CI 全绿，即判定为 `done (CI)`。
- **依赖**：T4S-API-01, T4S-MAC-02 · **尺寸**：M · **状态**：`not started`

---

### 5.6 SDK、合并发行版与可复现构建

#### T4S-SDK-01 SDK 打包、静态安装修复（`KI-024`）与合并发行版 `ui`/`full` 配置档
- **范围**：`CMakeLists.txt`、`tools/amalgamate/amalgamate.py`、`tests/amalgamation/`（与新增安装消费测试）、`.github/workflows/ci.yml`、`KNOWN_ISSUES.md`、`docs/status/feature-matrix.md`
- **交付**：
  - 按 `ADR-0018` 解决 `KI-024`（安装后的静态 `Lunivect::Platform` 与 SDL3 依赖关系），并在 CI 新增独立的“安装目录外部 CMake 工程消费测试”（同时验证动态库 `Lunivect::Lunivect` 与静态目标链接）；
  - 扩展 `tools/amalgamate/amalgamate.py`，在现有 `core`、`render2d` 配置档基础上新增 **`ui`** 与 **`full`**（覆盖 1.0 全部稳定模块）配置档，确保生成物附带 `THIRD_PARTY_NOTICES.txt` 且满足 C17/C++17 双编译；
  - 建立 Windows x64、Linux x64、macOS arm64 三桌面 Tier 1 平台的 SDK 发布归档脚本（包含头文件、静态/动态库、CMake 配置文件、`layoutc`/`lnvl-ls` 工具、`LICENSE`/`TRADEMARK.md`/`THIRD_PARTY_NOTICES.txt` 与 SHA-256 清单）；
  - 实现**可复现构建验证**：同一提交两次独立构建生成的合并发行版与 SDK 归档（规范化时间戳与文件排序后）SHA-256 逐字节一致。
- **验收标准与测试要求**：
  - 自动化（CI）：三桌面平台 CI 均跑通外部安装消费测试、`amal.*`（含新增 `ui`/`full` 配置档）C17/C++17 编译与测试、SDK 打包与双次构建可复现 SHA-256 比对。
- **完成的判定方式**：三桌面 SDK 打包、外部安装消费测试、合并版 `ui`/`full` 与可复现构建校验在 CI 全绿并合并至 `main`（注意 `KI-059`），即判定为 `done (CI)`。
- **依赖**：T4S-ADR-01, T4S-ABI-01, T4S-LIC-01, T4S-MAC-02 · **尺寸**：L · **状态**：`not started`

---

### 5.7 1.0 文档齐备

#### T4S-DOC-01 1.0 完整文档包（API 参考、教程、`SKILL.md`、迁移指南）
- **范围**：`docs/api/reference/`（全部 14 份参考文档）、`tools/docs/api_reference.py`、`tools/metagen/metagen.py`、`tools/metagen/skill_rules.md`、`SKILL.md`、`llms.txt`、`llms-full.txt`、`docs/guides/`（新增教程目录）、`docs/migration/0.x-to-1.0.md`（新增）、`docs/README.md`、`README.md`、`tools/checks/check_repo.py`、`tools/ai-eval/run_eval.py`
- **交付**：
  - **API 参考**：运行 `tools/docs/api_reference.py` 刷新 `docs/api/reference/`，核对全部 1.0 稳定函数、类型、常量与 `@stability` 标注完整生成，无缺失注释；
  - **教程（`docs/guides/`）**：补齐面向 1.0 开发者的核心教程（快速开始与构建/SDK/合并发行版接入、Render2D + Text 绘制、UI 控件与主题、Layout `.lnvl` / `layoutc` / `lnvl-ls` 工作流、Audio 播放与模式选择、嵌入既有 D3D11/Vulkan/Metal 引擎），代码示例与 `examples/` 下实际可编译示例保持一致；
  - **`SKILL.md`、`llms.txt` 与 `llms-full.txt`**：由最新元数据与 1.0 冻结 API 重生成并复核，重点落实审查遗留项 `#152`（确保 `tools/metagen/skill_rules.md` 与 `SKILL.md` 明确推荐使用 C99 指定初始化器初始化 `LnvWidgetCallbacks`，与头文件注释和 `docs/api/reference/ui.md` 保持一致）；顺带评估落实 PR `#122` 评测脚本改进建议（`tools/ai-eval/run_eval.py` 相似度阈值调优与“自由取值命中率”指标）；
  - **迁移指南（`docs/migration/0.x-to-1.0.md`）**：系统列出自 0.1–0.4 演进至 1.0 的全部破坏性变更（含 `TD-004` 宿主接口表变更、头文件/命名调整、`@stability experimental` 模块边界、`"C"` locale 约定及 1.0 已知限制）；
  - **文档链接校验**：在 `tools/checks/check_repo.py` 新增本地相对 Markdown 链接存在性基础检查（防止文档断链）。
- **验收标准与测试要求**：
  - 自动化（CI）：`tools/docs/api_reference.py` 与 `tools/metagen/metagen.py` 生成物一致性检查在 `check_repo.py` 全绿；新增 Markdown 相对链接检查与违规自测通过；教程引用的 `examples/` 构建与运行通过。
- **完成的判定方式**：API 参考、教程、`SKILL.md`/`llms.txt`/`llms-full.txt`（含 `#152` 核对）与迁移指南全部审查通过、CI 生成物一致性与链接检查全绿并合并至 `main`，即判定为 `done (CI)`。
- **依赖**：T4S-API-01, T4S-SDK-01 · **尺寸**：M · **状态**：`not started`

---

### 5.8 负责人实机验收与 1.0 发布

#### T4S-VAL-01 负责人全量实机与硬件验收清单
- **范围**：`apps/gallery/`、`apps/player-demo/`、`apps/rhythm/`、外部 Opus 仓库（待负责人按 R-18 决定）、`reports/`、`DECISIONS.md`、`KNOWN_ISSUES.md`
- **交付**：
  - 逐项执行并记录以下 **10 项实机/硬件验收**（每项须记录测试设备、系统/驱动版本、结果与问题跟踪号，未覆盖设备需在 `DECISIONS.md` 记明例外）：
    1. **Gallery 30 分钟体验（含真实输入法）**：Windows 11 正式版（及可选 Linux/macOS）连续使用 30 分钟，含微软拼音/搜狗/微软日语/韩语真实输入法组合、候选窗跟随与重新转换、文件对话框与窗口实时拖动/跨 DPI 拖动（关闭或更新 `KI-004`/`KI-025`/`KI-026`）；
    2. **R2 参考设备性能核对（RK-04）**：核对 Gallery `B-R2D-UI`/`B-START`/`B-MEM`/`B-IDLE` 预算及无虚拟显示适配器参考机热启动绝对值（`KI-003`/`KI-029`/`KI-030`）；
    3. **`BITPERFECT` 硬件回环测试**：SPDIF / USB 硬件环回采集验证 S16/S24/S32 逐样本无损直通；
    4. **变速变调听感评估**：0.5×–2.0× 变速与 ±12 半音变调盲听主观质量验收；
    5. **`apps/player-demo` 核心路径体验**：2 万首曲库滚动、播放控制、波形与频谱、主题/布局切换与背景视频联动体验；
    6. **Narrator / NVDA 屏幕阅读器听读**：使用 Windows 讲述人（Narrator）与 NVDA 完整遍历并纯键盘操作 Gallery 全部控件；
    7. **1 小时硬件视频解码**：1080p60 H.264 硬解 1 小时连续播放（零丢帧、音画同步、首帧体验）及可选 4K60 HEVC 10-bit 色彩对照；
    8. **Lunivect Rhythm 240 Hz 实机验收**：240 Hz 显示器 5 分钟高密度谱面、1 小时连续游玩零欠载、音频/视觉校准体验及可选光电+麦克风外测；
    9. **Opus 72 小时长稳与迁移验收**：72 小时连续播放零欠载、工作集无增长（在 `apps/player-demo` 或外部 Opus 仓库执行，依 R-18 决定）；
    10. **Android 与 macOS 真机视频硬解（及 macOS 真机 Metal 核对）**：Android 真机 `AMediaCodec` 硬解、Apple Silicon Mac 真机 VideoToolbox 硬解、Core Text 多语言目视及 `KI-039` `MTL_SHADER_VALIDATION=1` 核对（若无 Mac 或非 NVIDIA 设备，由负责人登记 `RK-09`/`KI-018`/`KI-029` 例外）。
  - 验收中发现的阻塞级缺陷回流为 4S 修复 PR（挂靠对应模块任务）；非阻塞问题登记至 `KNOWN_ISSUES.md`。
- **验收标准与测试要求**：
  - 人工/硬件验收（标注 `manual`）：10 项清单全部形成书面验收记录并入库 `reports/` 或 `DECISIONS.md`；回流的阻塞级缺陷全部修复并通过 CI。
- **完成的判定方式**：10 项实机验收全部由负责人完成（或对缺失硬件项书面确认例外）且回流阻塞缺陷全部修复经 CI 通过，即判定为 `done (CI)`（人工验收记录归档完毕）。
- **依赖**：T4S-MAC-02, T4S-PERF-01（其中不依赖 4S 改动的项目可在批次 1 并行开始） · **尺寸**：L · **状态**：`blocked (待负责人执行实机与硬件验收)`

#### T4S-REL-01 1.0 RC 冻结、全门禁复核与 `v1.0.0` 正式发布
- **范围**：`CMakeLists.txt`（`project(Lunivect VERSION ...)`）、`include/lunivect/core/base.h`（`LNV_VERSION_MAJOR`/`MINOR`/`PATCH`）、`CHANGELOG.md`（新增）、`DECISIONS.md`、`TASKS.md`、`PROJECT_STATUS.md`、`HANDOFF.md`
- **交付**：
  - 打出 `v1.0.0-rc1`（及必要时的后续 RC），在干净环境完整运行三桌面 Tier 1 平台 CI、ABI 门禁、SDK 打包、合并发行版 `core`/`render2d`/`ui`/`full` 与可复现构建校验；
  - 逐项核对本文档 §2 全部 7 项发布门槛（G-01–G-07）与 §7 Phase 4S DoD，编写 `CHANGELOG.md` 与 1.0 发布检查单及制品 SHA-256 清单；
  - 经负责人最终签字后，更新 `CMakeLists.txt` 与 `include/lunivect/core/base.h` 版本号为 `1.0.0`，发布 `v1.0.0` Tag 与 Release 制品（含三桌面 SDK、合并发行版、`LICENSE`、`TRADEMARK.md`、`THIRD_PARTY_NOTICES.txt` 与校验和）。
- **验收标准与测试要求**：
  - 自动化（CI）：RC 与正式发布提交在全部 CI 工作流 100% 绿灯，`LNV_VERSION` 单元测试与可复现构建校验一致；
  - 人工验收（标注 `manual`）：负责人复核发布检查单并签字授权打 Tag 与公开 Release。
- **完成的判定方式**：G-01–G-07 全部绿灯、负责人签字确认且 `v1.0.0` Tag 与 Release 制品校验通过，即判定为 `done (CI)`。
- **依赖**：T4S-ABI-01, T4S-SEC-02, T4S-LIC-01, T4S-BRAND-01, T4S-PERF-01, T4S-TEST-01, T4S-SDK-01, T4S-DOC-01, T4S-VAL-01 · **尺寸**：S · **状态**：`not started`

---

## 6. 需要负责人亲自操作的事项

以下事项无法由 AI 或托管 CI 代替，需负责人亲自推进、操作或签字确认：

1. **商标数据库正式检索（`KI-001`、`T4S-BRAND-01`）**：在 CNIPA、USPTO、EUIPO、WIPO 交互式检索 `"Lunivect"`（及 `lnv_` / `.lnvl` 相关类别），确认无商标冲突并决定是否启动注册及选定反向域名 `app-id`。
2. **第三方安全审计委托与验收（`T4S-SEC-02`）**：选定外部安全审计机构或独立安全专家（涉及费用与合同），确认审计范围、跟进高危问题清零并签收最终审计报告。
3. **许可证与法律边界终审（`T4S-LIC-01`）**：复核并批准根仓库 `LICENSE`（MIT）、新增 `TRADEMARK.md`、`THIRD_PARTY_NOTICES.txt`（含 Unicode License v3）以及 `docs/adr/0008-media-backends.md` 对外发布前的专利与可选动态 FFmpeg 法律边界表述。
4. **全量实机与硬件验收（`T4S-VAL-01`，共 10 项）**：
   - Gallery 30 分钟体验（含真实桌面输入法、文件对话框、跨 DPI 实时拖动，`KI-004`/`KI-025`/`KI-026`）；
   - R2 参考设备性能核对（RK-04）与无虚拟显示适配器参考机热启动绝对值测试（及可选将账户加入 `"Performance Log Users"` 组重跑 PresentMon/ETW，`KI-029`/`KI-030`）；
   - `BITPERFECT` 硬件回环（SPDIF/USB）实测；
   - 0.5×–2.0× 变速与 ±12 半音变调主观听感评估；
   - `apps/player-demo` 体验验收；
   - Windows 讲述人（Narrator）与 NVDA 听读遍历 Gallery 全部控件；
   - 1080p60 / 4K60 硬件视频解码 1 小时实机播放与色彩对照；
   - Lunivect Rhythm 240 Hz 实机 5 分钟高密度谱面、1 小时连续游玩与校准验收；
   - Opus 72 小时连续播放长稳实机验收（并决定外部 Opus 仓库迁移时机与方式，R-18）；
   - Android 真机与 Apple Silicon Mac 真机视频硬解及 Metal 核对（若无 Mac 或非 NVIDIA 设备，明确记录 `RK-09` / `KI-018` / `KI-029` 例外）。
5. **1.0 发布最终签字（`T4S-REL-01`）**：确认任何硬件例外项，审阅 `CHANGELOG.md` 与发布检查单，授权打出 `v1.0.0` Tag 并发布正式 Release 制品。

---

## 7. Phase 4S（1.0）完成定义（DoD，对齐 `ROADMAP.md`）

- [ ] **1.0 范围模块全部 `Stable`**：`T4S-SPEC-01` 审定的全部 1.0 范围模块标注 `@stability stable`，`TD-004` 宿主接口表演进机制与 `TD-017` 着色器复用落地，C17/C++17 双编译与仓库守卫全绿；
- [ ] **ABI 检查进入 CI 门禁**：1.0 C ABI 基线入库，ABI 兼容性检查与三桌面 `shared.exports` 接入 `.github/workflows/ci.yml` 成为必需门禁；
- [ ] **第三方安全审计与 Fuzz 达标**：全部不可信输入解析器完成加固（含 `KI-008`、osu! 补充设备名清洗）与 26 目标长时间 fuzz 零未修复崩溃；第三方安全审计完成，高危问题清零；
- [ ] **许可证审计与品牌/商标合规**：全部依赖许可证核验完成（含 `KI-002`、`KI-031`），`ADR-0009` 保持 `Accepted`，`LICENSE` 复核完毕、`TRADEMARK.md` 与完整 `THIRD_PARTY_NOTICES.txt` 发布；名称/商标在四大商标库完成正式核验（`assets/branding/BRAND.md` §9、`KI-001`）；
- [ ] **三桌面均为 Tier 1 且可复现构建**：Windows x64、Linux x64、macOS arm64（含 `Core Text` 字体发现、`CFStringTokenizer` 与 APFS 大小写严格）均为 Tier 1 且 CI 全绿；SDK（解决 `KI-024`）与合并发行版（含 `core`/`render2d`/`ui`/`full` 配置档）按发布方案产出并通过可复现构建校验；
- [ ] **性能回归门槛达标**：1.0 性能回归门槛建立并运行（含 `B-LSP-INC` P95 ≤ 20 ms 与热启动框架增量 ≤ 50 ms），1.0 候选版基准报告入库；
- [ ] **文档齐备**：API 参考（`docs/api/reference/`）、教程（`docs/guides/`）、`SKILL.md`（含 `#152` 核对）/`llms.txt`/`llms-full.txt` 与 0.x → 1.0 迁移指南全部就绪且与代码同步；
- [ ] **实机验收与发布签字**：负责人完成 10 项实机/硬件验收清单（或签署明确例外），`v1.0.0` 正式发布。
