# 2026-12-13 Parser 专项审查中低危项核实与修复

- **分支**：`neon/T4-AUDIT-01-parser-hardening`
- **状态**：`implemented (untested on Linux/macOS)`（Windows `win-clang-debug` / `win-msvc-asan` 本地全过，待 CI 验证全平台）

## 背景

依据只读分析报告 `03.md` / `03-2.md`（高危 3 项已由 #170 修复），逐条核实剩余中低危项：先写可复现的失败测试证明，再修复实证成立的问题，对不成立或属仓库全局约定的条目如实说明。同时将 #170 的 MP4 `stsz` 预分配复现样本加入 fuzz corpus。

## 核实与修复清单

### 实证成立并已修复（均先写失败测试复现，再修复通过）

1. **osu! 目录扫描与路径边界（`apps/player-demo/osu_importer.c`，`03-2.md #7` / `03.md #10`）**：
   - Windows 路径改用 `lnv_utf8_to_utf16` / `lnv_utf16_to_utf8` + `FindFirstFileW` / `FindNextFileW` + `_wfopen`（对齐 `src/core/fs.c`），支持非 UTF-8 代码页下的中日韩谱面目录与文件名；
   - 修复全部 `snprintf` 截断检查为 `n >= 0 && (size_t)n < sizeof(dst)`；
   - 合并同目录 `.osb` 时仅作用于 `strcmp(out_entries[i].source_dir, dir_path) == 0` 的本目录谱面，消除根目录散落 `.osb` 污染子目录谱面的缺陷。
2. **osu! 路径字段内嵌 NUL 字节（`apps/player-demo/osu_importer.c`，`03.md #9`）**：
   - `AudioFilename`、`Sprite`/`Animation`、背景图与视频路径在拷贝前检查 `memchr(..., '\0', len) == NULL`，命中时拒绝并置位 `rejected_unsafe_path = true`。
3. **osu! `osu_parse_i64_strict_` 整数溢出未检测（`apps/player-demo/osu_importer.c`，`03-2.md #12`）**：
   - `strtoll` 前清零 `errno` 并检查 `errno != 0`，防止超 64 位整数（如 20 位 `BeatmapID`）静默饱和为 `INT64_MAX`/`INT64_MIN`。
4. **Rhythm 校准持久化分隔符注入与序列化上限（`apps/rhythm/rhythm_core.c`，`03.md #7,#8` / `03-2.md #8,#10`）**：
   - `rhythm_calib_store_upsert` 与 `rhythm_calib_store_serialize` 拒绝含 `|`、控制字符（`< 0x20`/`0x7F`）或以 `#` 开头的 `audio_device_id`/`display_id`；`rhythm_chart_serialize` 拒绝含 `\r`/`\n` 的元数据字段；
   - `rhythm_sb_append_` 增加 `max_bytes` 参数并带溢出检查与 `max_bytes + 1` 钳制，校准序列化改用 `RHYTHM_MAX_CALIB_BYTES`。
5. **Rhythm 校准时间戳与偶数中位数有符号溢出 UB（`apps/rhythm/rhythm_core.c`，`03.md #6` / `03-2.md #5`）**：
   - `rhythm_calib_session_record_tap` 改用无符号差值按 `period_ns` 取模；`rhythm_calib_session_finish_phase` 偶数中位数改用无溢出分段求平均。
6. **Rhythm 合成器大帧号浮点转整数 UB（`apps/rhythm/rhythm_core.c`，`03-2.md #6`）**：
   - `rhythm_synth_track_pcm` 对 `bpm` 钳位 `[20, 999]`、`t * 1e9` 饱和到 `INT64_MAX`、`beat_idx` 用 `fmod(floor(t / beat_s), 32.0)` 计算。
7. **Rhythm BPM 查找与时间编译 $O(N \cdot M)$ 退化（`apps/rhythm/rhythm_core.c`，`03.md #5` / `03-2.md #9`）**：
   - `rhythm_chart_compile_times` 音符起点改用单调前进指针，长条终点与 `rhythm_chart_beat_to_ns`/`rhythm_chart_bpm_at_ns` 改用二分查找。
8. **Rhythm 编辑器编译失败未回滚（`apps/rhythm/rhythm_core.c`，`03.md #11` / `03-2.md #11`）**：
   - `rhythm_editor_add_note`、`rhythm_editor_move_note`、`rhythm_editor_add_bpm` 均在临时副本上修改并编译通过后再提交替换 `ed->chart` 与 `ed->dirty`（避免 `qsort` 后失败导致原谱面损坏）。
9. **MP4 `mdia` 内 `minf` 早于 `hdlr` 的 box 顺序依赖（`src/media/media_video_demux.c`，`03.md #12` / `03-2.md #14`）**：
   - `mp4_parse_trak_` 记录 `stbl` 区间，待扫描完整条 `trak` 拿到 `handler_fourcc` 后再解析 `stbl`。
10. **#170（KI-064）fuzz corpus 种子**：
    - 新增 `tests/fuzz/corpus/media_video_container/mp4_stsz_declared_count.mp4`（262 字节，固定尺寸 1、声明 524,288 sample、1 chunk）。

### 经核实不成立或属全局约定的条目

- **`03.md #4` / `03-2.md #4`（`lnv_media_ivf_probe_` 错误路径泄漏）**：**不成立（非泄漏）**。`src/media/media_source.c:624` 统一在 `lnv_media_sniff_and_probe_` 返回非 `LNV_OK` 时调用 `lnv_media_video_demux_free_(src)`，且命中 `"DKIF"` 后不会回退其他容器。已补 `media.video.ivf_probe_fail_no_leak` 用 `LnvTrackingAllocator` 证明 0 字节泄漏。
- **`03.md #13`（`strtod` 受 `LC_NUMERIC` 影响）**：**仓库全局约定，非孤立缺陷**。`lnvl_lexer.c`、`lnvl_sema_values.c`、`media_metadata.c`、`lnvl_json.c`、`osu_importer.c`、`rhythm_core.c` 均假定 `"C"` locale；若需支持非 C locale 宿主嵌入，应在 Phase 4S 统一在 Core 提供 locale 无关浮点解析。
- **`03-2.md #13`（`src/core/pak.c:1455-1475` Windows `/` 与 `\\?\`）**：**与 `src/core/fs.c:153-178` 一致，非缺陷**。Windows `CreateFileW` 对常规路径原生支持 `/`，`wlen < 32767u` 与 `lnv_fs_native_open_` 对齐，调用方可直接传入 `\\?\` 路径。

## 验证

- `win-clang-debug` / `win-msvc-asan`：`app.player_demo.osu_audit_regressions`、`app.rhythm.parser_and_math_audit_regressions`、`media.video.*`（含 `ivf_probe_fail_no_leak`、`mp4_minf_before_hdlr`）及 `fuzz.{media_video_container,rhythm_chart,osu_parser}.replay` 全部通过（0 ASan/泄漏）。
- Linux / macOS：`implemented (untested on Linux/macOS)`，待 CI 验证。
