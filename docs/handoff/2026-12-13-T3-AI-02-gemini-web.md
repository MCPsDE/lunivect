# 2026-12-13 · T3-AI-02：Gemini 网页版 3 轮独立盲测评分入库（Neon）

状态：done（本机 `win-clang-debug` 下用 `tools/ai-eval/run_eval.py` 在干净工作树上执行评分；CI 运行中）

## 摘要

将负责人用 Gemini 网页版独立运行的 3 轮 30 题盲测结果（仅提供 `SKILL.md`、`llms.txt` 与题目文本，无编译器/`layoutc` 反馈，首次生成原样提交）逐文件提取到 `reports/ai-eval/2026-12-13-gemini-web-round{1,2,3}/`，未对候选解做任何人工修改，直接由 `tools/ai-eval/run_eval.py` 生成机器报告。

## 三轮评分汇总

基线提交：`89376dbedf1d80d054016d6f3e7715ba045e2974`（含 #142 对 `LnvMediaAudioFeederStats` 与 `SKILL.md` 的修正）。

| 轮次 | 通过率 | 中位参考相似度 | 最大参考相似度 | `>= 0.95` 标记数 | 报告 |
|---|---:|---:|---:|---:|---|
| Round 1 | **30 / 30** (100.0%) | 0.9361 | 1.0000 | 12 | `reports/2026-12-13-ai-eval-gemini-web-round1.{json,md}` |
| Round 2 | **30 / 30** (100.0%) | 0.9208 | 1.0000 | 9 | `reports/2026-12-13-ai-eval-gemini-web-round2.{json,md}` |
| Round 3 | **30 / 30** (100.0%) | 0.9405 | 1.0000 | 13 | `reports/2026-12-13-ai-eval-gemini-web-round3.{json,md}` |

对比 `2026-12-10-ai-eval-agy-round1`（29/30，唯一失败为 T30 因当时 `SKILL.md` 未列出 `LnvMediaAudioFeederStats` 改名后字段）：
- 三轮均 30/30 一次通过（全 6 个类别 100.0%），表明 #142 补齐 `SKILL.md` 后 T30 已稳定可一次写对；
- 三轮之间存在明显自然差异（38 个交付文件中，r1 vs r2 有 32 份不同、r1 vs r3 有 32 份不同、r2 vs r3 有 34 份不同）；
- `>= 0.95` 仍标记 9–13 题（集中于题目本身约束较紧、ID/绑定/控件结构几乎唯一的小题，如 T03/T05/T08/T11/T13/T16/T18/T24/T29），与 #122 审查记录的"0.95 相似度阈值在强约束短题上偏敏感"一致。

## 本机验证

- `python tools/ai-eval/run_eval.py --self-test`：`30/30` 参考解通过、`6/6` 反例在预期阶段拦截、`SKILL.md` 单块最大覆盖率 `0.793 < 0.80`。
- 三轮评分均在无已追踪改动的工作树上运行（`commit` 字段无 `-modified` 后缀），所有交付文件与报告均为 UTF-8 无 BOM、LF 行尾，未包含个人路径或用户名。
