# Gemini 审查核实记录：audio / animation / media（2026-12-14，`T5-QA-01`）

> 规则（`T5-QA-01`）：
> - 范围：`src/audio`、`src/animation`、`src/media`，以及 `include/lunivect/audio.h`、`animation.h`、`media.h`、`media_ui.h`；
> - 以核实时的 `main` 为准（音频、动画部分基于 `55c3e069`），行号与 Gemini 报告可能不同；
> - 结论只用：`确认` / `误报` / `已知 KI` / `重复`；严重程度以核实后为准，Gemini 的评级只作参考；
> - `确认` 的条目先写出修复前失败的测试（放进现有 CTest 目标），再修复；中危及以上登记 `KI-100`–`KI-109`；
> - Gemini 原始报告不入库；"来源报告"一列写报告编号与条目号（例如 `13#1` 是第 13 份报告第 1 条）。

核实环境：Linux x86_64，`linux-clang-asan`（ASan + UBSan，`-fno-sanitize-recover=all`）与 `linux-clang-tsan` 预设，另用 `linux-gcc-release` 编译确认无告警。音频测试只用离线后端（`LNV_AUDIO_ENGINE_OFFLINE`）与 miniaudio 空设备（`lnv_audio_engine_create_null_for_test_`），不依赖声卡。

证据列中，"修复前"的行号指 `main@55c3e069`，"修复"的行号指本 PR 合并后的文件。

---

## 1. audio（PR `#228`，分支 `claude/T5-QA-01-audio-media-1`）

| 编号 | 来源报告 | 结论 | 核实后级别 | 证据（`文件:行号`） | 处理方式（测试 / KI） |
|---|---|---|---|---|---|
| A-01 | `13#1` | 确认 | 高 | 修复前：`src/audio/audio_engine.c:745-748` 只在 `BITPERFECT` 下校验 spec；`:793` RT scratch 按 `4096 × LNV_AUDIO_MAX_CHANNELS(8)` 分配；`src/audio/backend_miniaudio.c:509` 把 `spec.channels` 原样交给 miniaudio，原生多于 8 声道的设备（7.1.4 等）也会原样返回；`src/audio/audio_mixer.c:1046` RT 渲染不检查声道数。空设备 16 声道、4096 帧周期时 ASan 在 RT 线程报 heap-buffer-overflow | 修复：`audio_engine.c:759` 所有模式下 `channels > 8` 返回 `LNV_ERR_INVALID_ARGUMENT`；`backend_miniaudio.c:556-569` 原生声道过多时让 miniaudio 降混到 8 声道，仍超限则拒绝；`audio_mixer.c:1050` RT 侧兜底输出静音。测试 `audio.core.qa_channels_over_max_rejected`（修复前 open 返回 `LNV_OK` 并触发 ASan）。`KI-100` |
| A-02 | `13#2`、`28#5` | 确认 | 高 | 修复前：`src/audio/audio_engine.c:1029,1040,1050,1073,1087` 调用 `on_event` 后继续读写 `output`；回调里调用 `lnv_audio_output_close`（对断连的自然反应）会立即释放 `output` | 修复：`audio_engine.c:931-942` poll 派发期间 close 只置 `close_deferred`，poll 停止派发、返回前释放（`:1180-1198`）；`audio.h` 注释写明可在 `on_event` 内调用。测试 `audio.core.qa_close_inside_on_event`（修复前 ASan heap-use-after-free）。`KI-101` |
| A-03 | `13#3` | 确认 | 高 | 修复前：`src/audio/backend_miniaudio.c:336-338` 把每个 `stopped` 通知都当成断连；`third_party/miniaudio/miniaudio.h:43022-43035` 在应用自己调用 `ma_device_stop`/`ma_device_uninit` 后也会发 `stopped`。于是 poll 里的重开（`SWITCH_TO_DEFAULT`）或暂停（`PAUSE`）又置位断连标志，之后每次 poll 都重开设备或重复上报 `DEVICE_DISCONNECTED` | 修复：`backend_miniaudio.c:304-311,346-350` 我方 stop/uninit 前标记 `self_stopping`，通知回调忽略这类 `stopped`；中断与改路由照常上报。测试 `audio.clock.qa_self_stop_no_reopen_loop`（空设备；修复前 5 次额外 poll 共收到 6 次 `DEVICE_SWITCHED` / 2 次 `DEVICE_DISCONNECTED`，期望 1 次）。`KI-101` |
| A-04 | `13#4` | 确认 | 中 | 修复前：`src/audio/audio_engine.c:1010,1061` 重开时用 `desc.spec` 协商，新设备可能是另一采样率/声道数；EQ、限幅器、分析 Tap 仍按旧规格创建（`audio_engine.c` DSP/Tap 创建处读取 `chain_info.device_spec`），切换后按旧采样率滤波。核实：scratch 按 8 声道 × 4096 帧分配，不会越界，所以不是内存问题，而是音频处理错误 | 修复：`audio_engine.c:1008-1033` 只要存在 DSP 节点或 Tap，非 `BITPERFECT` 重开就请求当前设备规格，差异由设备侧 SRC/混音吸收（设计取舍见下文"待架构师决定"）。测试 `audio.clock.qa_device_switch_keeps_dsp_spec`（48 kHz → 96 kHz 设备；修复前 EQ/限幅器仍是 48000）。`KI-101` |
| A-05 | `13#5`、`28#12` | 确认 | 中 | 修复前：`src/audio/audio_engine.c:921-959` 逐个提交重采样器与缓冲区，部分 OOM 后 `cap` 为 0 而缓冲区仍在，之后以尺寸 0 释放（跟踪分配器 panic：`free size/alignment does not match`）；`:1013,1063` 用 `(void)` 丢掉失败。RT 侧因 `cap` 为 0 不会越界，所以定为中危 | 修复：`audio_engine.c:944-1005` 每条流全部成功才提交，失败按正确尺寸释放；poll 返回首个错误，下次 poll 重试并在成功后才发布图。测试 `audio.clock.qa_device_switch_resampler_oom`（`LnvTrackingAllocator.fail_after` 扫描 0–23 次分配）。`KI-101` |
| A-06 | `13#8` | 确认 | 中 | 修复前：`src/audio/audio_mixer.c:15-20` 的 clamp 只用比较，NaN 原样通过，`:68,78,93` 在 RT 线程把 NaN 转成整数（未定义行为；x86 上得到 `INT_MIN`，满幅爆音）。UBSan：`nan is outside the range of representable values of type 'short'` | 修复：`audio_mixer.c:15-18` NaN 视为 0。测试 `audio.core.qa_nan_to_integer_pcm`（S16/S24/S32 设备）。`KI-100` |
| A-07 | `13#11` | 确认 | 中 | 修复前：`src/audio/audio_engine.c:1872-1933`（`lnv_audio_bus_destroy`）释放 DSP 节点但不处理 `bus_index` 指向该槽位的 Tap；新总线复用槽位后，旧 Tap 句柄仍有效并计量新总线 | 修复：`audio_engine.c:2043-2054` 同时把这些 Tap 挂到 `pending_retire_taps`（不分配内存），句柄失效；`audio.h` 注释写明。测试 `audio.core.qa_bus_destroy_releases_taps`（修复前 `read_meter` 返回 `LNV_OK`）。`KI-102` |
| A-08 | `13#12` | 确认 | 低 | 修复前：`src/audio/audio_engine.c:1452` 先清 `eos_write_pos`，命令环满时 `:1464` 返回 `LNV_ERR_BUSY`，流的 EOS 标记丢失（之后还能越过 EOS 写入，流不会结束）。只在 512 条命令的环写满时出现，调用方会收到 `BUSY`，定为低危 | 修复：`audio_engine.c:1562,1574-1577` 用 exchange 清除，投递失败时恢复。测试 `audio.core.qa_seek_reset_busy_keeps_eos`（修复前 `write_pcm` 返回 `LNV_OK` 而不是 `PRECONDITION`） |
| A-09 | `27#5` | 确认 | 低 | 修复前：`src/audio/dsp/dsp_limiter.c:41-57`、`src/audio/audio_engine.c:1549-1567`（position）、`:2158-2173`（meter）的有界 seqlock 重试用尽后，直接使用最后一次读到的值，可能是两次更新的混合或全零初值。需要写者在更新中途被抢占超过 32/64 次重读，概率低；后果是限幅器某一块超过上限、position/meter 返回错误值 | 修复：只采用两次序号一致的快照，否则用上一次一致的缓存（限幅器为 RT 私有字段 `dsp_limiter.c:34-64,208-216`，position/meter 为 owner 私有字段 `audio_engine.c:1656-1688,2289-2310`）。RT 路径不分配、不加锁。测试 `audio.core.qa_seqlock_reader_fallback`、`audio.dsp.qa_limiter_torn_cfg_keeps_ceiling`（把序号强制为奇数） |
| A-10 | `13#15` | 确认 | 低 | 修复前：`src/audio/audio_engine.c:1489,1512,1958` 增益离开 1 / 声像离开 0 时置 `dsp_active = true`，回到 1 / 0 时不清除 | 修复：改为调用 `lnv_audio_refresh_chain_dsp_metrics_`（`audio_engine.c:574`）按整张图重算。测试 `audio.core.qa_dsp_active_clears` |
| A-11 | `13#16` | 误报 | — | `docs/rfc/0012-audio-api.md:545` 规定 `BITPERFECT` 下只拒收 gain≠1 / pan≠0，静音不拒收；`include/lunivect/audio.h:436-444` 的 `set_muted` 注释没有说 `BITPERFECT` 下返回 `PRECONDITION`（`@return` 列表是这一组函数共用的）；`src/audio/audio_mixer.c:496-506` 把 `BITPERFECT` 静音实现为逐位全零输出，仍是位精确的 | 不修改 |

### 1.1 待架构师决定

- **A-04 的修复方式**：本 PR 选择"存在 DSP 节点或 Tap 时，重开设备沿用当前设备规格"，好处是改动小、RT 路径不变、不需要在 poll 里重建 DSP/Tap（重建要分配内存，失败处理复杂）；代价是切到原生采样率不同的设备后，由 miniaudio/系统做设备侧重采样，而不是 Lunivect 自己的高质量重采样。备选方案：重开后按新设备规格重建全部 DSP 节点与 Tap（保留参数），失败时回退。两者都不改公共头文件。若选备选方案，另开任务。

---

## 2. animation（PR `#232`，分支 `claude/T5-QA-01-audio-media-2`）

动画测试在 `tests/animation`（CTest `anim.core`），只用公共 API 黑盒测试；时间都是测试直接传给 `lnv_anim_driver_step(_clock)` / `lnv_timeline_sync_clock` 的值，不依赖真实时钟。

| 编号 | 来源报告 | 结论 | 核实后级别 | 证据（`文件:行号`） | 处理方式（测试 / KI） |
|---|---|---|---|---|---|
| AN-01 | `13#6` | 确认 | 高 | 修复前：`src/animation/anim_storyboard.c:1453-1495`（标记收集 Case 1，零时长组）对 `repeat_count + 1` 个周期逐个访问（`:1466` 的 `for (k = 0u; k < iters; ++k)`），每个周期再递归访问子组；构建时只拒绝零时长组的无限重复（`:1460` 注释），有限重复最多 `0xFFFFFFFE`，可嵌套到 `LNV_TIMELINE_MAX_DEPTH` 层。RFC-0016 §6.2.2 的周期合并只在 Case 3（`D_iter > 0`）里做。两层各 `0xFFFFFFFE` 次重复时一次 `lnv_anim_driver_step` 要访问约 1.8e19 次，UI 线程卡死（gdb 看到停在 `sb_collector_push_` 的循环里）；1000 个周期会产生 1000 个事件，被截成最新的 256 个（第一个事件 `iteration` 744、`dropped_count` 744），没有按规范合并 | 修复：`anim_storyboard.c:1398-1433` 新增 `sb_visit_zero_dur_iter_`（访问一个周期）；Case 1（`:1489-1530`）只用计数模式数一个周期，计数模式下乘以周期数，否则只发出时间上最后一个周期（带 `LNV_TIMELINE_MARKER_COALESCED`），其余记入 `dropped_count`（饱和运算）。测试 `anim.timeline.qa_zero_duration_group_repeat_bounded`（999 次重复：1 个事件、`iteration` 999、`dropped_count` 999；两层 `0xFFFFFFFE`：立即返回 1 个事件）。`KI-103` |
| AN-02 | `13#7` | 确认 | 中 | 修复前：`src/animation/anim_driver.c:1036-1043`（step 循环）在 `on_update` 之后不检查动画是否已被回调重放、取消、seek 或 retarget，照样调用 `on_complete`，`AUTO_DESTROY` 还会回收已经重放的动画；`lnv_anim_cancel`（`:782-795`）的 `on_cancel`、`lnv_anim_finish`（`:798-815`）的 `on_update` 同样没有复检。`LnvTimeline` 用 `mutation_seq` 处理同样的情况（`src/animation/anim_timeline.c:436-440`），`LnvAnim` 没有 | 修复：`anim_driver.c:59` 给 `AnimRec_` 加 `mutation_seq`，play/cancel/finish/seek/retarget/destroy 时递增（`:184,733,794,816,841,892`）；step（`:1047,1071-1073`）、cancel（`:797`）、finish（`:820-823`）在回调后序号变了就不再触发后续回调和 `AUTO_DESTROY`。测试 `anim.qa_reentrant_mutation_aborts_stale_callbacks`（4 种重入场景，修复前 6 项检查失败）。`KI-104` |
| AN-03 | `13#9` | 确认 | 中 | 修复前：`src/animation/anim_driver.c:1100,1104`、`src/animation/anim_timeline.c:638,643` 计算 `next_deadline_ns` 时把 `ceil(off)` 直接转成 `int64_t` 再做有符号加法。`delay_ns = INT64_MAX`、`speed = 0.5` 这类合法参数使 `off` 约为 1.8e19，转换是未定义行为（x86 上得到 `INT64_MIN`，调度器以为截止时间已过）；`start_time_ns` 接近 `INT64_MAX` 时加法溢出。UBSan：`1.84467e+19 is outside the range of representable values of type 'long'` | 修复：`src/animation/anim_internal.h:45-54` 新增 `lnv_anim_deadline_after_`，结果饱和到 `INT64_MAX`；用于 `anim_driver.c:1132,1136`、`anim_timeline.c:638,643`。测试 `anim.timeline.qa_deadline_saturates`（`LnvAnim`/`LnvTimeline` 各两种时钟）。`KI-104` |
| AN-04 | `13#10` | 确认 | 低 | 修复前：`src/animation/anim_timeline.c:460,477,993` 用 `(int64_t)llround(...)`，速度极大（例如 `1e30`，`isfinite` 且大于 0，被接受）时超出范围，结果未指定（x86 上为 `INT64_MIN`），时间线退回 `DELAYED`；`anim_driver.c:378` 的 `(uint64_t)floor(...)`，`anim_storyboard.c:1017,1046,1575-1576`（组/轨道速度）的浮点转整数是未定义行为。UBSan 报在 `anim_driver.c:378`；`linux-gcc-release` 下时间线状态为 `DELAYED`。需要不合理的速度值才会触发，定为低危 | 修复：`anim_internal.h` 新增 `lnv_anim_llround_sat_`、`lnv_anim_trunc_i64_sat_`、`lnv_anim_iter_u64_sat_`，用于 `anim_timeline.c:460,477,993`、`anim_driver.c:381`、`anim_storyboard.c:1017,1046,1607-1608`。测试 `anim.timeline.qa_huge_speed_saturates`（修复前 6 项检查失败） |
| AN-05 | `13#13` | 确认 | 中 | 修复前：`LNV_ANIM_ABSOLUTE_CLOCK` 动画每次 step 按 `(clock - start_time_ns) * speed` 重新计算本地时间（`src/animation/anim_driver.c:1020`）。`lnv_anim_set_speed`（`:847-855`）只改 `speed`，下一次 step 把已经过去的全部时间按新速度重算，值发生跳变，与 `animation.h` 中"without a discontinuous jump"的说明不符；`lnv_anim_retarget`（`:857-920`）把 `local_ns` 清零，但下一次 step 又从原 `start_time_ns` 算起，重定目标后直接跳到（或越过）终点。`lnv_timeline_set_speed` 已经重新锚定（`anim_timeline.c:990-995`），`LnvAnim` 没有 | 修复：`anim_driver.c:865-872` set_speed 移动 `start_time_ns`，使当前时钟时间的本地时间不变；`:928-933` retarget 把 `start_time_ns` 设为当前时钟时间，本地时间从 0 开始。时钟还没有采样时没有"当前时间"可锚定，保持不变。测试 `anim.qa_absolute_clock_speed_retarget_reanchor`（修复前 5 项检查失败：改速后立即 `FINISHED`，重定目标后值跳变）。`KI-104` |
| AN-06 | `28#30` | 确认 | 低 | 修复前：`src/animation/anim_timeline.c:883,912,979,1042`（`lnv_timeline_cancel`/`finish`/`seek`/`sync_clock`）在回调结束后只调用 `lnv_timeline_driver_flush_pending_`，回调里销毁的 `LnvAnim` 留在 `driver->pending_destroys`，直到下一次 step 或 `LnvAnim` API 调用才释放。不会泄漏（`lnv_anim_driver_destroy` 会全部释放），也不会 UAF（记录已标记 `destroyed`，`lnv_anim_driver_count` 扣除待释放数），只是句柄槽位和关键帧块在这段时间里不能复用，下一个关键帧动画要新分配 | 修复：`anim_driver.c:196-206` 把 `LnvAnim` 的延迟释放函数改为 `lnv_anim_driver_flush_pending_`（它同时释放延迟销毁的时间线），声明在 `anim_internal.h:312`，四个时间线 API 改为调用它（`anim_timeline.c:883,912,979,1042`）。测试 `anim.timeline.qa_api_flushes_deferred_anim_destroys`（跟踪分配器计数；修复前四处都多分配 1 次） |
| AN-07 | `13#14` | 确认 | 低 | 修复前：`src/animation/anim_driver.c:698,1020,1029`、`src/animation/anim_timeline.c:454,456,458,471,757,992,994` 用普通 `int64_t` 减法计算 `clock - start_time_ns`、`clock - last_sample_time_ns`、`scaled - delay_ns`、`t_now - new_offset`；时钟值和 `start_time_ns` 都由调用方提供，两者相差超过 2^63 时有符号溢出（未定义行为）。UBSan：`signed integer overflow: 1000000 - -9223372036854775798 cannot be represented in type 'int64_t'`。需要极端的时钟值，定为低危 | 修复：`anim_internal.h:58-63` 新增饱和减法 `lnv_anim_sub_sat_i64_`（范围内结果不变，`speed == 1` 的精确路径仍然确定），用于 `anim_driver.c:701,869,871,1050,1059`、`anim_timeline.c:454,456,458,471,757,992,994`。测试 `anim.timeline.qa_clock_difference_saturates` |

---

## 3. media

状态：not started（由 `T5-QA-01` 的第 3 个 PR 补充）。
