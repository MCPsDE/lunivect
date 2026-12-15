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

## PR 2：animation（分支 `claude/T5-QA-01-audio-media-2`，PR `#232`）

状态：`in progress`（等待 CI 与审查）。

PR 2 叠在 PR `#228` 的分支上（AGENTS.md §3.7），目标分支先设为 `claude/T5-QA-01-audio-media-1`，`#228` 合并后由合并脚本改回 `main`。动画代码与 `#228` 没有依赖，叠放只是为了让核实记录、交接文件和 `KNOWN_ISSUES.md` 不和 `#228` 冲突。

7 条 animation 发现全部确认（高 1、中 3、低 3），没有误报。每条都先写了修复前失败的回归测试（`tests/animation`，CTest `anim.core`），再修复；每个修复一个提交。登记 `KI-103`（`13#6`）、`KI-104`（`13#7`、`13#9`、`13#13`）；低危的 `13#10`、`28#30`、`13#14` 只写进核实记录。没有改公共头文件。

| 提交摘要 | 发现 | 回归测试 |
|---|---|---|
| coalesce the cycles of 0-duration storyboard groups | `13#6` | `anim.timeline.qa_zero_duration_group_repeat_bounded` |
| abort stale LnvAnim callbacks after a reentrant mutation | `13#7` | `anim.qa_reentrant_mutation_aborts_stale_callbacks` |
| saturate animation deadlines at INT64_MAX | `13#9` | `anim.timeline.qa_deadline_saturates` |
| saturate speed-scaled animation times instead of overflowing | `13#10` | `anim.timeline.qa_huge_speed_saturates` |
| saturate clock differences in animation time arithmetic | `13#14` | `anim.timeline.qa_clock_difference_saturates` |
| re-anchor absolute-clock LnvAnim on set_speed and retarget | `13#13` | `anim.qa_absolute_clock_speed_retarget_reanchor` |
| release deferred LnvAnim destroys after timeline API callbacks | `28#30` | `anim.timeline.qa_api_flushes_deferred_anim_destroys` |

### 本机验证（Linux x86_64）

- 修复前：新增的 7 个测试全部失败（UI 线程卡死、UBSan 浮点转整数越界与有符号溢出、断言失败、跟踪分配器多出分配）。
- 修复后：`linux-clang-asan`（按 CI 的环境变量）`lnv_anim_tests` 21/21 通过，`ctest -R "^(anim|ui)"` 16/16 通过；`linux-clang-tsan` `lnv_anim_tests` 21/21 通过；`linux-gcc-release`（`-DLNV_WARNINGS_AS_ERRORS=ON`）全量构建 0 告警，`ctest -R "^(anim|ui)"` 16/16 通过；`tools/checks/check_repo.py` 通过。
- 未在 Windows、macOS、Android 上测试：修改只涉及平台无关的 `src/animation`。

### 说明

- `13#13`：绝对时钟动画在时钟还没有采样时调用 set_speed/retarget，没有"当前时间"可锚定，行为不变（与 `lnv_timeline_set_speed` 要求 `has_clock_sample` 一致）。

## PR 3：media（分支 `claude/T5-QA-01-audio-media-3`）

状态：`in progress`。云端额度用完，按负责人要求在这里收尾。PR 3 叠在 PR 2 的分支上（目标分支 `claude/T5-QA-01-audio-media-2`）。

已修复（详见核实记录 §3）：
- M-01 `12#1` Chained Ogg Vorbis 后续链节声道变少时堆越界读（高，KI-105），测试 `media.decode.qa_chained_vorbis_channel_change`，新增夹具和 fuzz 种子。
- M-02 `12#2`/`27#1` 线程模式 seek 的音频 reset 在 worker 线程调用而失效（高，KI-106），测试 `media.player.qa_threaded_seek_resets_audio`。
- M-03 `12#4` 不可 seek 来源的 `prefix_buf` 释放尺寸错误（中，KI-107），测试 `media.decode.qa_unseekable_prefix_free_size`。
- M-04 `27#2` MF 视频字节流缺少 KI-066 的生命周期防护（中，KI-108），`implemented (untested on Windows)`，只做了 MinGW 语法检查。

本地验证：`linux-clang-asan`（CI 环境变量）`ctest -R "^media\."` 11/11 通过，`fuzz.media_ogg_vorbis.replay` 通过；`linux-clang-tsan`（CI 的 `tsan.supp`）`lnv_media_tests media.player` 连续 3 次 7/7 通过、无报告。未跑 `linux-gcc-release` 全量构建，靠 CI。

只读代码确认、未修复：
- M-05 `12#3` MF CPU NV12 拷贝越界读（高，KI-109 open，未在 Windows 上测试），修法建议见核实记录。
- M-06 `12#5` FFmpeg 层没有 extradata，MP4 H.264/HEVC 解不出帧（中，功能缺陷）。KI-100 至 KI-109 已用完，需要架构师分配编号。

额外发现（不在 Gemini 列表里，未修复）：
- 只能前向读取的 WAV 打不开（“invalid WAV/RF64 header”）：dr_wav 用 `SEEK_SET`，而 `dr_io_seek_common_` 在不可 seek 来源上只支持向前的 `SEEK_CUR`。
- `media_video_mf.c` 的 `win_mfv_open_` 仍用不带 `LOAD_LIBRARY_SEARCH_SYSTEM32` 的 `LoadLibraryW`（音频那边在 KI-066 ③ 已改）。
- 内置 libvorbis 在可 seek 模式下，第一条链节只有一页音频时会整条跳过（因此新夹具用 0.5 s、每页 100 ms）。

`not started`：`12#6`/`27#3`、`12#7`、`12#8`、`12#9`、`12#10`、`12#11`、`12#12`、`12#13`、`12#14`、`12#15`、`12#16`、`12#17`、`28#32`、`12#18`、`12#19`、`12#20`、`28#34`。
