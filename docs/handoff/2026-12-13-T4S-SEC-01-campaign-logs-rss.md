# 交接：2026-12-13 — T4S-SEC-01（`run_campaign.py` 保存每个 chunk 的 libFuzzer 日志与 RSS 时间线）

- **任务**：`T4S-SEC-01`（G-07 长时 fuzz 诊断工具补强）
- **分支**：`neon/T4S-SEC-01-campaign-logs-rss`（叠在 `#198` `neon/T4S-SEC-01-g07-r1-corpus-archive` 上，目标分支指向 `#198`）
- **状态**：`done (local)`（待 CI 验证与 `#198` 合并后复核）
- **改了工作流文件**：修改 `.github/workflows/fuzz-extended.yml`（向 `run_campaign.py` 传入 `--logs-out out/logs` 并在 `g07-result-<target>` 上传 `out/logs/${{ matrix.target }}`）；按 `KI-059` 需审查者在 CI 全绿后手动合并。

## 变更摘要

1. **逐 chunk libFuzzer 日志归档**（`tools/fuzz/run_campaign.py`）：
   - 新增 `--logs-out DIR` 与 `--log-tail-lines N`（默认 300）；
   - 新增 `extract_chunk_log_excerpt`：每个 chunk 写入 `<target>-chunk-<NN>.log`，保留开头启动信息、最早命中 ASan/UBSan/LSan/ALARM/断言/libFuzzer 报错行前 20 行至结尾的完整诊断栈，以及至少最后 300 行日志，避免大日志丢失崩溃栈。
2. **RSS 随时间变化记录**（`tools/fuzz/run_campaign.py`）：
   - 流式解析 libFuzzer 状态行的 `rss: <N>Mb`，记录带时间戳的 `rss_timeline`（每遇新高、波动 ≥ 8 MB 或每 30 s 采样一次，超出 240 点时用 `downsample_rss_timeline` 压缩并强制保留首点、末点与全局峰值）；
   - 在 JSON 中记录 `rss_start_mb`、`rss_end_mb`、`rss_timeline`、`log_files`，并将 `peak_rss_mb` 取 `stat::peak_rss_mb` 与状态行最大 `rss:` 的较大值（即使 OOM 中止未打印最终统计也能拿到峰值）；
   - 在 Markdown 报告中展示 `start -> peak`（对不含 `rss_start_mb` 的第一轮旧 JSON 保持逐字节兼容）并追加 `## RSS Timeline Summary` 汇总表。
3. **工作流与自测**（`.github/workflows/fuzz-extended.yml`、`tools/fuzz/test_run_campaign.py`）：
   - `fuzz-extended.yml` 传入 `--logs-out out/logs` 并上传 `out/logs/${{ matrix.target }}`；
   - `test_run_campaign.py` 新增 sanitizer 完整报告 + 300 行尾部截断测试、RSS 峰值保留降采样测试、OOM 无最终统计解析测试以及一/二轮混合报告渲染测试。

## 本机验证

- `python tools/fuzz/test_run_campaign.py`：6/6 PASS。
- 兼容性验证：`python tools/fuzz/run_campaign.py --merge-json reports/2026-12-13-g07-fuzz-linux-round1.json ...` 重新渲染的第一轮 Markdown 与原归档逐字节一致（`True`）。
