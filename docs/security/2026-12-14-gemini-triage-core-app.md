# Gemini 代码审查核实记录：`src/core`、`src/platform`、`src/image`、`src/app`、`src/game2d`（T5-QA-01）

- 核实基线：`main` 的 `55c3e069`（行号以 Gemini 报告为准，修复后可能已变）。
- 构建：`linux-clang-asan`（ASan+UBSan），线程问题加跑 `linux-clang-tsan`；Windows 代码只用 mingw 做语法检查，未在 Windows 上运行。
- 结论只用四种：确认 / 误报 / 已知 KI / 重复。"确认"的条目先写失败测试，再修复。
- PR：#227（Game2D）、#233（Platform、App、Win32 无障碍）、分支 `claude/T5-QA-01-core-app-3`（Core 与本文档）。
- `src/image`：Gemini 没有报告这个目录的问题，本轮没有核实这个目录。

| 编号 | 来源报告 | 结论 | 核实后级别 | 证据 | 处理方式 |
|---|---|---|---|---|---|
| 1 | [06] `fs.c` `lnv_fs_check_exact_name_`/`lnv_fs_dir_open_` 联接逃出根目录 | 确认（未在 Windows 上测试） | 高 | `src/core/fs.c` `lnv_fs_check_exact_name_` 只比较最终路径末段的名字，从不和根目录的最终路径比对；KI-008 的描述与代码不符 | 分支 3；测试 `fs.dir_junction_escape`（仅 Windows）；KI-080 |
| 2 | [06][28#6] `backend_sdl3.c` `lnv_sdl_pointer_`/`lnv_sdl_translate_` 忽略入队 OOM 后写 `count-1` | 确认 | 高 | 入队失败后仍写 `queue.count-1` | PR #233；`conformance.platform.pointer_event_oom`；KI-083 |
| 3 | [06] `backend_sdl3.c` `lnv_sdl_set_size` 用 `win32_subclass` 判断 | 确认（未在 Windows 上测试） | 中 | a11y 子类化也置位 `win32_subclass` | PR #233；`conformance.platform.set_size_with_a11y_hook`；KI-083 |
| 4 | [06][27#7] `containers.c` `lnv_spsc_ring_count` 第三线程下溢 | 确认 | 中 | 先读 tail 后读 head；修复前测试返回 18446744073709551615 | 分支 3；`containers.spsc_count_observer`，头文件写明线程约束；KI-087 |
| 5 | [06] `platform.c` scale 为 INF/极大值转 int32 | 确认 | 中 | 未校验有限性和范围 | PR #233；`platform.host.scale_nonfinite`；KI-083 |
| 6 | [06] `platform.c`、`backend_sdl3.c` `timeout_ns` 加法溢出 | 确认 | 中 | `now + timeout_ns` 未饱和 | PR #233；`platform.host.wait_huge_timeout`；KI-083 |
| 7 | [06] `platform.c` `lnv_platform_window_set_title` 先写后查线程 | 确认 | 中 | 线程检查在写 title 之后 | PR #233；`platform.host.set_title_wrong_thread`；KI-083 |
| 8 | [06] `text.c` C locale 在 atexit 中释放 | 确认 | 中 | 修复前 TSan 3/3 次报数据竞争（`lnv_numfmt_c_locale_atexit_`） | 分支 3；ctest `core.numfmt_exit`；KI-087 |
| 9 | [06] `time.c:109` `lnv_sleep_ns` Sleep 回退分支溢出与 DWORD 截断 | 确认 | 低 | `Sleep((DWORD)((ns + LNV_NS_PER_MS - 1) / LNV_NS_PER_MS))`：ns 接近 `INT64_MAX` 时有符号溢出，超过约 49.7 天时截断，可能恰好变成 `INFINITE`；只在高精度计时器不可用时走到 | 修复（Neon，`neon/T5-QA-01-core-low`）：改用无符号无溢出向上取整并在循环内按 `<= 0x7FFFFFFFu` 分块调用 `Sleep`，杜绝溢出与 `INFINITE` |
| 10 | [06] `raw_input_win32.c:250` `WM_INPUT` 未调用 `DefWindowProcW` | 确认（未在 Windows 上测试） | 低 | 微软文档要求处理 `WM_INPUT` 后调用 `DefWindowProc` 做清理 | PR #233（无自动化测试：需要真实输入设备） |
| 11 | [06] `job.c:386,394` `lnv_job_parallel_for` uint64 回绕 | 确认（仅 386 行） | 低 | 386 行 `count + target - 1` 在 count 接近 `SIZE_MAX` 时回绕，grain 退化为 1（结果仍正确，只是分块极多）；394 行 `count - 1` 在 count ≥ 1 时不回绕 | 修复（Neon，`neon/T5-QA-01-core-low`）：改为无溢出向上取整 `(count / target) + (count % target != 0 ? 1 : 0)`；回归测试 `job.qa_parallel_for_size_max_no_wrap` |
| 12 | [06] `log.c:181` snprintf 失败时 message 无 NUL | 确认 | 低 | `lnv_log_ring_flush_one_` 中 `if (n < 0) n = 0;` 没有写 `buffer[0] = '\0'`（`log.c:85` 的同类代码写了）；只有事件名超过 `INT_MAX` 字节时才会失败，CI 中无法构造 | 修复（Neon，`neon/T5-QA-01-core-low`）：`if (n < 0) { n = 0; buffer[0] = '\0'; }` |
| 13 | [06] `alloc.c:125-147` `fail_after` TOCTOU | 确认 | 低 | 检查和递减分在两次加锁里；修复前两线程并发时 `fail_after(1)` 放行 2 次分配 | 分支 3；`alloc.tracking_fail_after_concurrent` |
| 14 | [06] `thread.h:109` 注释说 Apple 未实现 | 确认 | 低 | `src/core/thread.c` 的 Apple 分支用 `pthread_set_qos_class_self_np` 实现了 `lnv_thread_set_current_priority` | 修复（Neon，`neon/T5-QA-01-core-low`）：更新 `include/lunivect/core/thread.h:109` 注释并重新生成 API 文档 |
| 15 | [14] `a11y_win32.cpp` `Release()` 归零后被 `find_existing` 复活 | 确认（未在 Windows 上测试） | 高 | 计数归零与 `unlink_provider` 拿锁之间无保护 | PR #233；`a11y.win32.provider_release_lookup`（`try_add_ref` 拒绝 0）；KI-085 |
| 16 | [14] `a11y_win32.cpp` `Compare`/`CompareEndpoints`/`MoveEndpointByRange` 类型混淆 | 确认（未在 Windows 上测试） | 中 | 直接 `static_cast` 外来接口；只读越界 | PR #233；`a11y.win32.text_range_foreign_arguments`（私有 IID 校验）；KI-086 |
| 17 | [14] `g2d_assets.c` 引用计数不同步、超过 16 组泄漏 | 确认 | 高 | 见 PR #227 | PR #227；`g2d.assets_refcounts`；KI-082 |
| 18 | [14] `g2d_collision.c` `lnv_g2d_grid_create` 溢出与释放尺寸不一致 | 确认 | 高 | 见 PR #227 | PR #227；`g2d.grid_create_limits`；KI-082 |
| 19 | [14] `a11y_win32.cpp:654,692` `-count` 在 `INT_MIN` 溢出 | 确认（未在 Windows 上测试） | 低 | `-INT_MIN` 是未定义行为 | PR #233；`a11y.win32.text_range_extreme_counts` |
| 20 | [14][28#19] `a11y_win32.cpp:2324` 丢掉 `lnv_ui_set_semantic_observer` 的结果 | 确认（未在 Windows 上测试） | 中 | `(void)` 丢弃 `WRONG_THREAD` | PR #233；`a11y.win32.create_wrong_thread`；KI-086 |
| 21 | [14][28#8] `app.c` `lnv_window_create` 失败路径先销毁原生窗口 | 确认 | 中 | 失败路径不走延迟回收 | PR #233；`conformance.app.window_create_oom`；KI-084 |
| 22 | [14][28#31] `g2d_collision.c` `lnv_g2d_grid_upsert` OOM 后刚体消失 | 确认 | 中 | 见 PR #227 | PR #227；`g2d.grid_upsert_oom`；KI-082 |
| 23 | [14] `g2d_collision.c` NaN/INF 转整数 | 确认 | 中 | 见 PR #227 | PR #227；`g2d.grid_nonfinite`；KI-082 |
| 24 | [14] `g2d_sfx.c` 长音效被 500 ms 环形缓冲截断 | 确认 | 中 | 见 PR #227（上限改为实际可写帧数） | PR #227；`g2d.sfx_clip_length`；KI-082 |
| 25 | [14] `g2d_tilemap_particles.c` 缺 `isfinite` | 确认 | 中 | 见 PR #227 | PR #227；`g2d.emitter_nonfinite`；KI-082 |
| 26 | [14][28#20] `app.c` `lnv_app_create` OOM 泄漏 theme 引用 | 确认 | 低 | 修复前 1 个存活对象 | PR #233；`app.oom.create_theme` |
| 27 | [14] `app.c` `lnv_app_set_theme(NULL)` 失败后半更新 | 确认 | 低 | 先释放用户主题后刷新系统主题 | PR #233；`conformance.app.set_theme_oom` |
| 28 | [14] `a11y_win32.cpp:77` `LoadLibraryW` 未限定 System32 | 确认（未在 Windows 上测试） | 低 | 与 KI-066 同类 | PR #233（改为 `LoadLibraryExW(..., LOAD_LIBRARY_SEARCH_SYSTEM32)`） |
| 29 | [14] `g2d_camera_scene.c:351-352` uint32 乘法溢出 | 确认 | 低 | 见 PR #227 | PR #227；`g2d.atlas_grid_coords` |
| 30 | [28#7] `g2d_camera_scene.c` `lnv_g2d_atlas_create` OOM 释放未初始化指针 | 确认 | 高 | 见 PR #227 | PR #227；`g2d.atlas_oom`；KI-082 |
| 31 | [27#4] `alloc.c` `lnv_tracking_allocator_report` 持锁调用回调 | 确认 | 中 | 修复前测试挂死（`timeout 10` 退出 143） | 分支 3；`alloc.tracking_report_reentrant`；KI-087 |
| 32 | [27#8] `base.c` panic handler 与 user 分两个原子变量 | 确认 | 低 | 修复前测试每次都读到错配的一对 | 分支 3；`base.panic_handler_pair` |
| 33 | [27#9] owner-thread 入口缺线程检查（全目录排查） | — | — | 本轮只核实了 `lnv_platform_window_set_title`（第 7 条）与 `lnv_a11y_win32_create`（第 20 条） | 其余排查 not started |
| 34 | [27#10] `app.h:56,65`、`core/alloc.h:132`、`core/base.h:98` 回调未写调用线程 | 确认 | 低 | 注释缺失 | `app.h`：PR #233；`alloc.h`：分支 3；`base.h:98`：修复（Neon，`neon/T5-QA-01-core-low`，写明同步在触发线程调用且须线程安全） |
| 35 | [28#16] 11 个 `*_destroy` 不接受 NULL | 确认 | 低 | 违反 `07-memory-and-lifetime.md` §1；修复前 UBSan 在 `containers.c:22` 终止 | 分支 3；`base.destroy_accepts_null` |
| 36 | [28#18] `a11y_win32.cpp:2066-2089` 持 SRWLOCK 时 OOM 分支调用 `Release()` | 确认（未在 Windows 上测试） | 中 | 同上 | PR #233（先扩容再加引用）；KI-085 |
| 37 | [28#36] 失败路径不清零 `*out_*`、`lnv_vec_emplace(NULL)` 崩溃（Core 部分） | 确认 | 低 | `lnv_vec_emplace`/`lnv_str_intern` 传 NULL 直接空指针崩溃（ASan 复现 `containers.c:77`）；`lnv_pak_entry_info`/`lnv_path_normalize`/`lnv_res_uri_to_path`/`lnv_fs_read_all`/`lnv_handle_table_create`/`lnv_thread_create` 失败路径未先清零输出参数 | 修复（Neon，`neon/T5-QA-01-core-low`）：全部在参数检查前清零非空输出参数并为 `lnv_vec_emplace`/`lnv_str_intern` 补齐 `LNV_VERIFY_ARG`；回归测试 `containers.qa_out_params_zeroed_on_failure` |
| 新 | 核实中发现：`src/ui/ui_registry.c` OOM 释放尺寸不符 | 确认 | 中 | `value_names_const` 分配失败时用计数 0 释放 `value_names`，跟踪分配器 panic | 不在本任务范围，未修复；KI-081 |
