# 交接 · 2026-12-14 · `T5-QA-01`（`#228` 跟进：音频 RT 线程重采样器重建竞争与 `eos_write_pos` CAS，`KI-076`）

- **状态**：`implemented (CI pending)`
- **分支**：`neon/T5-QA-01-audio-rt-reconfig-race`（基于 `#228` 分支 `claude/T5-QA-01-audio-media-1`；`#228` 合并后目标分支自动改回 `main`）
- **范围**：`src/audio/audio_engine.c`、`tests/audio/test_audio.c`、`KNOWN_ISSUES.md`、`docs/security/2026-12-14-gemini-triage-audio-media.md`

## 完成内容

1. **修复 `#228` 遗留的高危 RT 线程数据竞争（`KI-076`，核实记录 `A-12`）**：
   - `lnv_audio_swap_graph_`：在 `output->resampler_reconfig_pending == true` 期间仅更新 `output->owner_graph`，**不发布** `output->active_graph`（保持为 `NULL`，使 RT 线程在 `audio_mixer.c:1050` 直接输出静音、不访问任何流的 `resampler`）。
   - `lnv_audio_output_poll_body_`：第 2 步重试成功清零 `resampler_reconfig_pending` 后再发布新图（即使快照池短暂耗尽也会直接发布已有效的 `owner_graph`）；第 3/4 步重开失败恢复 `active_graph` 时同样受 `!output->resampler_reconfig_pending` 守卫。
2. **修复 `lnv_audio_stream_seek_reset` 投递失败恢复 `eos_write_pos` 的竞态**：
   - `src/audio/audio_engine.c:1575` 由 `lnv_atomic_store_u64` 改为 `lnv_atomic_cas_u64`（仅在 `eos_write_pos` 仍为 `UINT64_MAX` 时恢复 `prev_eos`，避免覆盖期间 feeder 线程并发写入的新 EOS 位置）。
3. **先复现后验证**：
   - 新增 `audio.concurrency.qa_reconfig_retry_tsan`（基于真实 miniaudio 空设备 RT 回调线程 + `LnvTrackingAllocator.fail_after` 注入重采样器重建 OOM + pending 期间穿插图变更 + RT 线程运行期间重试，修复前在 `active_graph == NULL` 断言立即失败；修复后通过）。
   - 新增 `audio.core.qa_seek_reset_busy_cas_preserves_new_eos`（命令环满 `LNV_ERR_BUSY` 期间并发 feeder 调 `mark_eos`，验证新 EOS 不被覆盖）。
   - 本机 `win-msvc-debug` 运行全量 `lnv_audio_tests`：**32/32 PASS**（0 泄漏）。Linux TSan 将由 CI `linux-clang-tsan` 验证。
