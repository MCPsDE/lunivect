# T5-QA-01 汇报：Gemini 审查核实（audio / animation / media）

- 日期：2026-12-14
- 执行：Claude（云端会话）
- 当前状态：`in progress`。云端额度用完，按负责人要求在 media 部分中途停下，这个会话不再继续。
- 详细证据（`文件:行号`、测试名）：`docs/security/2026-12-14-gemini-triage-audio-media.md`
- 交接文件：`docs/handoff/2026-12-14-T5-QA-01-audio-media.md`
- 没改 `TASKS.md`、`HANDOFF.md`、`PROJECT_STATUS.md`。没打 `merge-on-green` 标签，也没合并任何 PR。

---

## 1. PR 一览

| PR | 分支 | 目标分支 | 内容 | CI（最后一次看到的） |
|---|---|---|---|---|
| [#228](https://github.com/cux-rn/lunivect/pull/228) | `claude/T5-QA-01-audio-media-1` | `main` | audio 11 条（10 条确认、1 条误报），KI-100 到 KI-102 | 除 Fuzz smoke 和 CodeQL c-cpp 还在跑，其余全绿 |
| [#232](https://github.com/cux-rn/lunivect/pull/232) | `claude/T5-QA-01-audio-media-2` | `claude/T5-QA-01-audio-media-1`（叠放） | animation 7 条（全部确认），KI-103、KI-104 | 开 PR 后没再看；本地 asan、tsan、gcc-release 全部通过 |
| [#235](https://github.com/cux-rn/lunivect/pull/235) | `claude/T5-QA-01-audio-media-3` | `claude/T5-QA-01-audio-media-2`（叠放） | media：修了 4 条，2 条只读代码确认、没修，17 条 `not started`；KI-105 到 KI-109 | 刚开 PR，没看到结果 |

叠放的原因是 AGENTS.md §3.7：三个 PR 都要改核实记录、交接文件和 `KNOWN_ISSUES.md`，叠放可以避免冲突，代码本身互不依赖。前一个 PR 合并后，合并脚本会把下一个的目标分支改回 `main`。

---

## 2. 需要架构师决定的事

1. **A-04（13#4，PR #228）的修法。** 当前做法：只要存在 DSP 节点或 Tap，重开设备时就沿用当前设备规格，采样率差异交给 miniaudio 或系统在设备侧重采样。好处是改动小，RT 路径不变。备选做法：重开后按新设备规格重建所有 DSP 节点和 Tap。两种都不改公共头文件。如果选备选做法，需要另开任务。
2. **M-06（12#5）的 KI 编号和修法。** KI-100 到 KI-109 已经用完。修法需要解封装器保存 `avcC`/`hvcC`，再通过 `avcodec_parameters_alloc`/`avcodec_parameters_to_context` 传给 FFmpeg，mock 库也要导出这几个符号。
3. **M-05（12#3，KI-109 open）交给谁。** 这是 Windows MF 上的高危越界读，需要有人在 Windows 上修复并验证。修法建议见第 5 节。
4. **额外发现要不要登记 KI。** 见第 6 节，三条都没有编号。

---

## 3. audio（PR #228）：已完成

| 编号 | 来源 | 结论 | 级别 | 修复与测试 | KI |
|---|---|---|---|---|---|
| A-01 | 13#1 | 确认 | 高 | 非 BITPERFECT 模式也拒绝超过 8 声道；原生声道过多的设备由 miniaudio 降混；RT 侧兜底输出静音。测试 `audio.core.qa_channels_over_max_rejected` | KI-100 |
| A-02 | 13#2、28#5 | 确认 | 高 | 在 `on_event` 里调用 close 时推迟到 poll 结束再释放，修掉 UAF。测试 `audio.core.qa_close_inside_on_event` | KI-101 |
| A-03 | 13#3 | 确认 | 高 | 我方主动 stop/uninit 引起的 `stopped` 通知不再当作断连。测试 `audio.clock.qa_self_stop_no_reopen_loop` | KI-101 |
| A-04 | 13#4 | 确认 | 中（不是内存问题，是音频处理错误） | 见第 2 节第 1 条。测试 `audio.clock.qa_device_switch_keeps_dsp_spec` | KI-101 |
| A-05 | 13#5、28#12 | 确认 | 中 | 重采样器全部分配成功才提交；失败按正确尺寸释放；poll 不再吞掉错误。测试 `audio.clock.qa_device_switch_resampler_oom`（用 `fail_after` 扫描） | KI-101 |
| A-06 | 13#8 | 确认 | 中 | NaN 转整数 PCM 时当 0 处理。测试 `audio.core.qa_nan_to_integer_pcm` | KI-100 |
| A-07 | 13#11 | 确认 | 中 | 销毁总线时同时让绑定在它上面的 Tap 失效。测试 `audio.core.qa_bus_destroy_releases_taps` | KI-102 |
| A-08 | 13#12 | 确认 | 低 | 命令环满导致投递失败时恢复 `eos_write_pos`。测试 `audio.core.qa_seek_reset_busy_keeps_eos` | — |
| A-09 | 27#5 | 确认 | 低 | seqlock 读重试用尽后改用上一次一致的快照。测试 `audio.core.qa_seqlock_reader_fallback`、`audio.dsp.qa_limiter_torn_cfg_keeps_ceiling` | — |
| A-10 | 13#15 | 确认 | 低 | 增益、声像恢复后重新计算 `dsp_active`。测试 `audio.core.qa_dsp_active_clears` | — |
| A-11 | 13#16 | **误报** | — | RFC-0012 §545 规定 BITPERFECT 模式下静音不拒收，`set_muted` 的注释也没有要求返回 PRECONDITION | — |

---

## 4. animation（PR #232）：已完成

| 编号 | 来源 | 结论 | 级别 | 修复与测试 | KI |
|---|---|---|---|---|---|
| AN-01 | 13#6 | 确认 | 高 | 零时长组按 RFC-0016 §6.2.2 合并周期，大 `repeat_count` 不再让 UI 线程循环上十亿次。测试 `anim.timeline.qa_zero_duration_group_repeat_bounded` | KI-103 |
| AN-02 | 13#7 | 确认 | 中 | `LnvAnim` 加 `mutation_seq`；回调重入修改动画后，不再触发过期的后续回调和 AUTO_DESTROY。测试 `anim.qa_reentrant_mutation_aborts_stale_callbacks` | KI-104 |
| AN-03 | 13#9 | 确认 | 中 | `next_deadline_ns` 饱和到 `INT64_MAX`。测试 `anim.timeline.qa_deadline_saturates` | KI-104 |
| AN-04 | 13#10 | 确认 | 低 | 极大速度下的浮点转整数改为饱和转换。测试 `anim.timeline.qa_huge_speed_saturates` | — |
| AN-05 | 13#13 | 确认 | 中 | 绝对时钟动画在 `set_speed`/`retarget` 时重新锚定 `start_time_ns`。测试 `anim.qa_absolute_clock_speed_retarget_reanchor` | KI-104 |
| AN-06 | 28#30 | 确认 | 低 | 时间线 API 在回调后同时释放推迟销毁的 `LnvAnim`。测试 `anim.timeline.qa_api_flushes_deferred_anim_destroys` | — |
| AN-07 | 13#14 | 确认 | 低 | 时钟差值改用饱和减法。测试 `anim.timeline.qa_clock_difference_saturates` | — |

---

## 5. media（PR #235）：`in progress`

### 5.1 已核实并修复

| 编号 | 来源 | 结论 | 级别 | 修复与测试 | KI |
|---|---|---|---|---|---|
| M-01 | 12#1 | 确认 | 高 | Chained Ogg Vorbis：后一链节声道数或采样率变化时，停在链节边界并返回 `INVALID_DATA`（修复前 ASan 报堆越界读）。测试 `media.decode.qa_chained_vorbis_channel_change`，新增夹具 `ogg_vorbis_chained_2ch_then_1ch.ogg` 和 fuzz 种子 | KI-105 |
| M-02 | 12#2、27#1 | 确认 | 高 | 线程模式下 seek 的音频 reset 原来在 worker 线程调用，返回 `WRONG_THREAD` 后被丢弃；现在改由 owner 线程执行，`BUSY` 时下次重试。音频解码器 seek 失败也不再被吞掉。测试 `media.player.qa_threaded_seek_resets_audio`（修复前 5 次全部失败） | KI-106 |
| M-03 | 12#4 | 确认 | 中 | 不可 seek 来源的 `prefix_buf` 改为按分配容量释放。测试 `media.decode.qa_unseekable_prefix_free_size` | KI-107 |
| M-04 | 27#2 | 确认（未在 Windows 上测试） | 中 | MF 视频的 `IMFByteStream` 加上与 KI-066 相同的 detach/`closed` 防护，不再保存指向解码器内部的 `rt` 指针；`BeginRead` 一律异步完成。状态是 `implemented (untested on Windows)`：只做了 MinGW 语法检查，没有测试（Linux 上无法复现，Windows CI 也没有 MF 能解码的夹具） | KI-108 |

本地验证结果：
- `linux-clang-asan`：`ctest -R "^media\."` 11/11 通过，`fuzz.media_ogg_vorbis.replay` 通过。
- `linux-clang-tsan`（带 CI 的 `tsan.supp`）：`media.player` 连续 3 次 7/7 通过。
- `check_repo.py` 通过。
- 没跑 `linux-gcc-release` 全量构建，靠 CI。

### 5.2 只读代码确认，没修

| 编号 | 来源 | 结论 | 级别 | 说明与修法建议 |
|---|---|---|---|---|
| M-05 | 12#3 | 确认（未在 Windows 上测试） | 高 | MF 的 CPU NV12 路径有四个问题：① 按容器声明的尺寸拷贝，不是按解码输出尺寸；② `cur_len` 从未检查；③ 负 pitch 被转成 `size_t`；④ 奇数宽度时多读 1 字节。建议：尺寸取两者中较小的值；用 `IMF2DBuffer2::Lock2DSize` 拿到缓冲长度，拿不到就退回平面 `Lock`；拒绝负 pitch 和 `pitch < 2*ceil(w/2)`；边界计算写成跨平台辅助函数，这样能在 Linux 上测试，Android 也能复用。已登记 KI-109（open） |
| M-06 | 12#5 | 确认 | 中 | FFmpeg 层从不设置 extradata，解封装器也不保存 `avcC`/`hvcC`，所以 MP4 里的 H.264/HEVC 解不出帧。另外 `receive_frame` 的错误没有区分，冲刷后的错误会被当成 EOF。这只影响默认关闭的 `LNV_MEDIA_FFMPEG=ON`，是功能缺陷，不是内存安全问题。没有 KI 编号 |

### 5.3 读过部分代码，结论还没写进核实记录（下一位需要补测试或复核）

- **12#17（Android，`media_video_android.c`）**，三点初步判断都成立：
  1. `and_vid_read_frame_` 的 256 次 guard 用完后，返回 `LNV_OK` 且帧为 NULL，调用方会当成 EOF，这就是误报 EOF。
  2. CPU NV12 路径在奇数宽度、`stride == w` 时，最后一行 UV 多读 1 字节；缓冲区不够时错误码是 `OUT_OF_MEMORY`，应该是数据错误。
  3. 硬件路径 `configure` 成功但 `start` 失败时，codec 停在 Configured 状态，接着又对同一个 codec 调 `configure`（非法），而且先删除了 ImageReader。建议改为先删除并重建 codec。
- **28#32（`media_video_ffmpeg.c`）**：初步判断成立。`ff_frame_to_lnv_` 在分配失败和像素格式不支持时都返回 NULL，调用方一律映射成 `LNV_ERR_UNSUPPORTED`。

### 5.4 `not started`

12#6/27#3、12#7、12#8、12#9、12#10、12#11、12#12、12#13、12#14、12#15、12#16、12#17（见 5.3）、28#32（见 5.3）、12#18、12#19、12#20、28#34。

---

## 6. 额外发现（不在 Gemini 列表里，没修，没有 KI 编号）

1. **只能前向读取的 WAV 打不开。** 报错 "invalid WAV/RF64 header"。原因是 dr_wav 用 `SEEK_SET`，而 `dr_io_seek_common_` 在不可 seek 的来源上只支持向前的 `SEEK_CUR`。
2. **DLL 加载没限定系统目录。** `media_video_mf.c` 的 `win_mfv_open_` 仍用 `LoadLibraryW`，没有加 `LOAD_LIBRARY_SEARCH_SYSTEM32`；音频那边在 KI-066 第 ③ 项已经改过。
3. **内置 libvorbis 会跳过第一条链节。** 在可 seek 模式下，如果第一条链节只有一页音频，会被整条跳过。所以新夹具用 0.5 s 的链节、每页 100 ms。

---

## 7. KI 编号使用

| KI | 内容 | 状态 |
|---|---|---|
| KI-100 | audio：声道数越界写（A-01）、NaN 转整数（A-06） | fixed（#228） |
| KI-101 | audio：设备事件与重开相关（A-02 到 A-05） | fixed（#228） |
| KI-102 | audio：销毁总线后 Tap 仍然有效（A-07） | fixed（#228） |
| KI-103 | animation：零时长组重复导致 UI 线程卡死（AN-01） | fixed（#232） |
| KI-104 | animation：重入、截止时间、重新锚定（AN-02、AN-03、AN-05） | fixed（#232） |
| KI-105 | media：Chained Vorbis 越界读（M-01） | fixed（#235） |
| KI-106 | media：线程模式 seek 的音频复位失效（M-02） | fixed（#235） |
| KI-107 | media：`prefix_buf` 释放尺寸（M-03） | fixed（#235） |
| KI-108 | media：MF 视频字节流生命周期（M-04） | implemented (untested on Windows)（#235） |
| KI-109 | media：MF NV12 越界读（M-05） | open |
