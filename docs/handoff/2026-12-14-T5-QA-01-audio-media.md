# 交接 · T5-QA-01（Gemini 审查核实：audio / animation / media）

- 日期：2026-12-14
- 作者：Claude（云端会话）
- 范围：`src/audio`、`src/animation`、`src/media`，`include/lunivect/audio.h`、`animation.h`、`media.h`、`media_ui.h`；不改其他目录
- 核实记录：`docs/security/2026-12-14-gemini-triage-audio-media.md`
- KI：本任务使用 `KI-100`–`KI-109`

## PR 1：audio（分支 `claude/T5-QA-01-audio-media-1`，PR `#228`）

状态：`in progress`（等待 CI 与审查）。

11 条 audio 发现：确认 10 条（高 3、中 4、低 3），误报 1 条（`13#16`）。每条确认项都先写了修复前失败的回归测试，再修复；每个修复一个提交，每个中间提交都能单独编译（本机逐个用 `linux-clang-asan` 构建 `lnv_audio_tests` 确认）。登记 `KI-100`、`KI-101`、`KI-102`。

| 提交摘要 | 发现 | 回归测试 |
|---|---|---|
| reject audio specs with more than LNV_AUDIO_MAX_CHANNELS | `13#1` | `audio.core.qa_channels_over_max_rejected` |
| map NaN samples to silence before integer PCM conversion | `13#8` | `audio.core.qa_nan_to_integer_pcm` |
| ignore miniaudio stop notifications caused by our own stop/uninit | `13#3` | `audio.clock.qa_self_stop_no_reopen_loop` |
| make device reopen in lnv_audio_output_poll safe and consistent | `13#2`/`28#5`、`13#4`、`13#5`/`28#12` | `audio.core.qa_close_inside_on_event`、`audio.clock.qa_device_switch_keeps_dsp_spec`、`audio.clock.qa_device_switch_resampler_oom` |
| release taps of a sub-bus when the bus is destroyed | `13#11` | `audio.core.qa_bus_destroy_releases_taps` |
| keep the EOS mark when lnv_audio_stream_seek_reset returns BUSY | `13#12` | `audio.core.qa_seek_reset_busy_keeps_eos` |
| recompute dsp_active when stream/bus gain or pan changes | `13#15` | `audio.core.qa_dsp_active_clears` |
| never use a torn snapshot when a bounded seqlock read gives up | `27#5` | `audio.core.qa_seqlock_reader_fallback`、`audio.dsp.qa_limiter_torn_cfg_keeps_ceiling` |

公共头文件 `include/lunivect/audio.h` 只改了注释（`spec.channels` 上限、`lnv_audio_output_close` 可在 `on_event` 内调用、`lnv_audio_bus_destroy` 一并释放 Tap），没有改函数签名或结构体。`docs/api/reference/audio.md` 是由 `tools/docs/api_reference.py` 按头文件重新生成的（`tools/checks/check_repo.py` 要求与头文件一致）。

### 本机验证（Linux x86_64）

- 修复前：新增的 11 个测试全部失败（ASan heap-buffer-overflow / heap-use-after-free、UBSan NaN 转换、跟踪分配器释放尺寸 panic、断言失败）。
- 修复后：`linux-clang-asan`（按 CI 的 `ASAN_OPTIONS`/`LSAN_OPTIONS`/`LD_PRELOAD` 设置）`ctest -R "^(audio|media|anim)\."` 20/20 通过；`linux-clang-tsan` `ctest -R "^audio\."` 8/8 通过（含 `audio.rt_probe`）；`linux-gcc-release`（`-DLNV_WARNINGS_AS_ERRORS=ON`）构建 0 告警，同样 20/20 通过。
- 未在 Windows、macOS、Android 上测试：修复只涉及平台无关代码与 miniaudio 后端的通用路径。

### 待架构师决定

- `13#4` 的修复方式（存在 DSP/Tap 时重开沿用当前设备规格，还是重开后按新设备规格重建 DSP/Tap），见核实记录 §1.1。

## animation（计划 PR 2）

状态：`not started`。待核实：`13#6`、`13#7`、`13#9`、`13#10`、`13#13`、`28#30`、`13#14`。

## media（计划 PR 3）

状态：`not started`。待核实：`12#1`、`12#2`/`27#1`、`12#3`、`12#4`、`12#5`、`27#2`、`12#6`/`27#3`、`12#7`、`12#8`、`12#9`、`12#10`、`12#11`、`12#12`、`12#13`、`12#14`、`12#15`、`12#16`、`12#17`、`28#32`、`12#18`、`12#19`、`12#20`、`28#34`。
