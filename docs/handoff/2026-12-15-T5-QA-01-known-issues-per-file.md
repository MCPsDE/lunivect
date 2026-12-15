# 交接：2026-12-15 · T5-QA-01 已知问题拆分（每条一文件）

- **状态**：implemented（本地 Python 单测与核对脚本通过；待 CI）
- **分支**：`neon/T5-QA-01-known-issues-per-file`
- **决定依据**：PR `#246`（`DECISIONS.md` 2026-12-15）

## 交付内容

1. **`tools/known_issues.py`** 与单测 **`tools/checks/test_known_issues.py`**：
   - `migrate`：把 `KNOWN_ISSUES.md` 表中每条记录无损拆分为 `docs/known-issues/KI-<NNN>.md`（第一行 `# KI-<NNN>`，后接 `- 影响：…`、`- 状态：…`、`- 登记：…`，空一行后为描述正文；表格中的 `\|` 还原为 `|`，`<br>` 在正文还原为换行、在元数据字段还原为 2 空格缩进续行）。
   - `render`：按编号数值排序生成 `KNOWN_ISSUES.md` 快照，并在开头注明快照定位与生成命令。
   - `check`：校验文件命名与标题一致、元数据完整、编号唯一（含数值去重）、以及 `KNOWN_ISSUES.md` 中出现的每个编号均有对应条目文件（总表允许落后）。已接入 `tools/checks/check_repo.py`（检查项 15）。
   - `list [--open]`：终端列出全部或未关闭条目（与 `check_release.py` 共享关闭判定口径）。
2. **既有 112 条已知问题迁移**：
   - 执行 `python tools/known_issues.py migrate` 与 `render` 生成 `docs/known-issues/KI-001.md`..`KI-119.md`（共 112 个条目文件，与原表一致，其中 `KI-076..079/088/089/099` 原即为空号）。
   - 核对方式：迁移前备份原 `KNOWN_ISSUES.md`，迁移+渲染后按编号数值排序逐行逐字节比对全部 112 行——**0 字节差异**；表头仅新增一行快照提示；仅原表中未按序排列的 3 行（`KI-013` 原位于 `KI-033` 后，`KI-027`/`KI-028` 原位于 `KI-030` 后）按数值归位。
   - `tools/release/check_release.py` 切换为读取 `docs/known-issues/`（关闭/豁免规则不变），并对原表与新目录逐条对照验证：`closed=66`、`open_waived=13`、`open_unwaived=33`，三组 ID 集合完全一致。
3. **文档更新**：
   - 更新 `AGENTS.md`（§1 第 5 条、§2 第 3 条、§3 第 6 条）与 `docs/architecture/13-repo-layout.md`（`CONTRIBUTING.md` 原文未提及 `KNOWN_ISSUES.md`，保持未动），写明每条一文件规范、`handoff: YYYY-MM-DD 汇总` 渲染总表及编号分段（Neon `120–299`、Claude `300–399`、其他参与者 `400+`）。

## 后续跟进

- 本 PR 合并后，Neon 仍开放且改动过 `KNOWN_ISSUES.md` 的 PR（`#243`、`#247`）将改为增改对应 `docs/known-issues/KI-<NNN>.md` 并还原对 `KNOWN_ISSUES.md` 的直接改动。
