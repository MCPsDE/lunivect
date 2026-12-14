# Gemini 审查结果逐条核实记录（2026-12-14，`T5-QA-01`）

> 规则（`T5-QA-01`）：
> - 本文件记录对 Gemini 审查报告（`06`–`17`）的逐条人工/实测核实结论，原始输出不入库；
> - 结论仅使用：`确认` / `误报` / `已知 KI` / `重复`；
> - 每条给出具体 `文件:行号` 证据；误报须写明理由；确认的中危及以上问题须配复现失败测试、修复并登记 `KI-*`；
> - 严重程度以核实后为准。

---

## 批次 0：GitHub Actions 与自动合并（来源：`16-ci.md`，归口 PR `#220` / `T5-SEC-01`）

| 编号 | 核实结论 | 核实级别 | 证据（`文件:行号`） | 处理与测试 / KI |
|---|---|---|---|---|
| `16-ci` 1.1 | 确认 | 低 | `.github/workflows/merge-on-green.yml:21-25,34-36`（原顶层声明写权限，且 `jobs.merge.if` 未前置拦截 fork PR 与失败的 `workflow_run`） | 已在 PR `#220` 修复：顶层收紧为 `permissions: {}`，权限下沉至 `jobs.merge`；`jobs.merge.if` 前置过滤同仓库 PR 与 `workflow_run.conclusion == 'success'`。 |
| `16-ci` 1.2 | 确认 | 低 | `.github/workflows/ci.yml`（6 处）、`fuzz-extended.yml`（3 处）、`shaders-macos.yml`（1 处）的 `actions/checkout` 未显式设置 `persist-credentials: false` | 已在 PR `#220` 修复：全仓库 6 个工作流的全部 `actions/checkout` 均显式设置 `persist-credentials: false`，顶层 `permissions` 全部收紧为 `{}` 并下沉至 job 级。 |
| `16-ci` 4.1 | 确认 | 中（写权限工作流）/ 低（只读工作流） | `.github/workflows/merge-on-green.yml:39`、`ci.yml`（13 处）、`fuzz-extended.yml`（8 处）、`shaders-macos.yml:34` 使用可变主版本标签（`@v6`/`@v7`） | 已在 PR `#220` 修复并计入 `KI-074`：全仓库 6 个工作流全部 29 处 `uses:` 均固定为经 GitHub API 核验的完整 40 位提交 SHA（`checkout` `v7.0.1`、`cache` `v6.1.0`、`upload-artifact` `v7.0.2`、`download-artifact` `v7.0.0`、`codeql-action` `v4.39.6`、`scorecard-action` `v2.6.0`）。 |
| `16-ci` 6.1 | 确认 | 高 | `tools/ci/merge_on_green.py:100-115`（`skip_reason` 仅检查标签存在，打标后新推送/强推提交会被自动合并） | 已登记 `KI-074` 并在 PR `#220` 修复：① `.github/workflows/merge-on-green.yml` 新增 `pull_request_target: [synchronize]` 触发的 `unlabel-on-push` 作业（不检出任何代码、仅持 `pull-requests: write`、限同仓库 PR），新推送立即移除 `merge-on-green` 标签（堵住“先本地提交、后打标、再推送”的漏洞）；② `merge_on_green.py` 保留 `label_freshness_error()` 时间线校验作为第二道防线并注明局限；③ 补齐 `LabelFreshness` + `test_synchronize_unlabels_even_when_commit_predates_label` 回归单测。 |
| `16-ci` 6.2 | 确认 | 高 | `.github/workflows/merge-on-green.yml:18-19,21-25`（`pull_request: [labeled]` 在同仓库 PR 上以写权限运行 PR 分支版本的工作流文件） | 已登记 `KI-074` 并在 PR `#220` 修复：改为 `pull_request_target: [labeled]`（始终执行默认分支版本工作流），严格过滤同仓库 PR，且仅检出 `default_branch` + `persist-credentials: false`，绝不检出 PR 代码（保留 `KI-036` 说明：公开库若限制 `pull_request_target` 则仍由 `workflow_run` 驱动合并）。 |
| `16-ci` 6.3 | 确认 | 中 | `tools/ci/merge_on_green.py:45,77-83`（`REQUIRED_WORKFLOWS = ("CI",)` 未包含条件触发的 `Shaders (macOS)`） | 已登记 `KI-074` 并在 PR `#220` 修复：新增 `requires_shaders_workflow()` 拉取 `pulls/{number}/files`，变更命中 `**/shaders/**`、`tools/shaderc/**` 或 `.github/workflows/shaders-macos.yml` 时强制要求 `.github/workflows/shaders-macos.yml` 成功完成；同步将 `CodeQL` 加入 `merge-on-green.yml` 的 `workflow_run.workflows` 防止等待漏唤醒；先写 3 个失败单测再修复并通过。 |
| `16-ci` 6.4 | 确认 | 中 | `tools/ci/merge_on_green.py:44-46,56-65,77-97`（按显示名 `name` 匹配工作流和自忽略、未验 `event == "pull_request"`、必需工作流放行 `skipped`/`neutral`、自忽略 Check Run 未验 `app == "github-actions"`） | 已登记 `KI-074` 并在 PR `#220` 修复：`RUN_FIELDS` 增 `event`、`CHECK_FIELDS` 增 `app: .app.slug`；必需工作流按精确 `path` + `event == "pull_request"` + `conclusion == "success"` 校验；自忽略改按 `path == ".github/workflows/merge-on-green.yml"` 与 `app == "github-actions"`；先写 4 个失败单测再修复并通过。 |
