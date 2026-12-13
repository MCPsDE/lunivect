# 交接：2026-12-13 — T4S-SEC-01（G-07 完成标准入文档、饱和判定/语料最小化工具与手动 CI 工作流）

- **任务**：`T4S-SEC-01`（G-07 正式完成标准与 Linux ASan+UBSan 长时运行基础设施）
- **分支**：`neon/T4S-SEC-01-g07-workflow-and-spec`（叠在 `#191` `neon/T4S-SEC-01-g07-fuzz-and-mf-fix` 上）
- **状态**：`in progress`（文档、工具与工作流就绪；待合并后在 `main` 触发 `Fuzz extended (G-07)` 工作流完成全部 27 目标的 Linux ASan+UBSan ≥ 1 h 活动与 `-merge=1` 语料归档）
- **改了工作流文件**：新增 `.github/workflows/fuzz-extended.yml`（`KI-059`：合并时若触发工作流权限错误，需审查者手动 `gh pr merge --merge --match-head-commit <sha>` 或同步 `main` 后合并）

## 变更摘要

1. **`docs/tasks/phase4s-taskbook.md`**（§2 门禁表 G-07 行 & §5.3 `T4S-SEC-01`）：
   - 将目标数从 26 同步更新为 27（含 `layout_sema_inc`）；
   - 写入架构师在 PR `#191` 中审定的 G-07 四项完成标准：① Linux Clang libFuzzer 同时开启 ASan + UBSan（`-fsanitize=fuzzer-no-link,address,undefined`、`-fno-sanitize-recover=all`）；② 每目标 ≥ 1 小时且最后 25% 时间内新增覆盖边数 ≤ 总数 1%，未满足则延长至最多 8 小时；③ `-merge=1` 最小化并按每目标大小上限（默认 2 MiB）归档至 `tests/fuzz/corpus/<target>/`；④ 工具化报告含饱和判定、崩溃全登记 `KI-*` 与回归样本。
2. **`tools/fuzz/run_campaign.py` 与 `tools/fuzz/test_run_campaign.py`**：
   - 改为流式读取 libFuzzer 输出并记录带时间戳的覆盖时间线，实现精确的最后 25% 覆盖饱和判定（`evaluate_saturation`）与自适应分段延长（`--min-seconds` / `--max-seconds` / `--chunk-seconds`）；
   - 新增 `-merge=1` 最小化与每目标字节上限裁剪（`minimize_corpus` / `cap_corpus_dir`，保留全部既有种子，默认 2 MiB 上限）；
   - 在 JSON / Markdown 报告中新增 `Last 25% Gain`、`Saturated`、`Minimized` 列及严格的 `G-07 Gate Verdict`（`PASS` / `INCOMPLETE` + 原因列表）。
3. **`.github/workflows/fuzz-extended.yml`**（手动 `workflow_dispatch`）：
   - `build` 作业一次编完全部 27 个 Linux Clang `fuzzer-no-link;address;undefined` 目标并上传（排除 `*_replay`）；
   - `fuzz` 矩阵作业（`max-parallel: 9`，单任务 `timeout-minutes: 350` < 6 h 上限，默认 `min=3600 s` / `max=18000 s` / `chunk=1800 s`，支持 `targets` 逗号子集单独延长慢目标）执行自适应活动与 `-merge=1` 最小化并上传产物；
   - `aggregate` 作业合并全部单目标 JSON 产出总报告并写入 `$GITHUB_STEP_SUMMARY`。

## 本机验证

- `python tools/fuzz/test_run_campaign.py`：4/4 PASS（覆盖日志解析、饱和判定、2 MiB 语料裁剪、G-07 门禁正反判定）。
- 本机端到端冒烟（`run_campaign.py --targets utf8 --min-seconds 2 --max-seconds 4 --chunk-seconds 2 --minimize-out ... --max-corpus-bytes 4096`）：验证流式采样、饱和判定、`-merge=1` 最小化（243 -> 175 文件，3.9 KiB ≤ 4096 B）与 `G-07 Gate Verdict: INCOMPLETE`（正确拒绝非 Linux / < 3600 s 报告）。
- `python tools/checks/check_repo.py`：除未跟踪 `.agy/` 与本地未配 `LNV_DXC` 着色器项外零错误。
