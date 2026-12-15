# Gemini 代码审查核实记录：`src/ui` 与 `include/lunivect/ui*.h`（T5-QA-01）

- 日期：2026-12-14
- 范围：`src/ui/**`、`include/lunivect/ui*.h`。Gemini 原始报告不入库；"来源报告"列沿用任务书里的编号（`10#n` 是第 10 份报告的第 n 条，`28#n` 同理）。
- 结论只用四种：确认 / 误报 / 已知 KI / 重复。级别以核实后的判断为准。
- 每条"确认"都先写测试，并在未修复的代码上看到它失败，再提交修复。测试在 `lnv_ui_tests` 里，CI 通过 `ctest` 的 `ui.*` 前缀运行。
- 统一修复机制：回调前后 `callback_depth++/--`，回调期间的销毁走 `deferred_destroys`，回调之后按句柄重新查找（`lnv_ui_get_node_`）。规则写在 `src/ui/ui_internal.h` 的 `callback_depth` 旁（PR `#230`）。

## 核实结果

| 编号 | 来源报告 | 结论 | 核实后级别 | 证据 | 处理方式 |
|---|---|---|---|---|---|
| 1 | 10#4、28#4 | 确认 | 高 | `property_changed` 回调销毁自身后，`ui_props.c` 的 `set_own_`、`apply_node_`、`reconcile_rec_` 和 `ui_theme.c` 继续使用 `n`；UBSan 报 `ui_props.c:35` | PR `#230`；`ui.core.reentry_style_prop_changed_destroy`、`ui.core.reentry_set_prop_changed_destroy`；KI-090 |
| 2 | 10#2、28#2 | 确认 | 高 | `ui_binding.c` 调用 convert 与 model 的 get/set/subscribe 时没有提升 `callback_depth`；ASan heap-use-after-free（`on_prop_set_`、`lnv_node_bind`） | PR `#230`；`ui.binding.reentry_convert_and_model`；KI-090 |
| 3 | 10#3 | 确认 | 高 | destroy、insert_before、detach 解除链接时同步派发 FOCUS_LOST/GAINED，处理器里销毁同一子树后节点被中途回收、槽位复用 | PR `#230`；`ui.core.reentry_destroy_focus_lost`、`ui.core.reentry_move_focus_lost`、`ui.core.reentry_detach_focus_lost`（detach 在 main 上没有可观察现象，作为回归保护）；KI-090 |
| 4 | 10#5 | 确认 | 高 | `widget_tab_view.c:215-218` 写回选中下标时绑定回调销毁了 TabView，随后写 `st->suppressing_change`；ASan `widget_tab_view.c:217` | PR `#230`；`ui.widgets.overlays.tab_view_destroyed_by_selected_index_write_back`；KI-090 |
| 5 | 28#3 | 确认 | 高 | `ui_anim.c` 的 `on_complete_` 在回调后继续写 `anim_slots` 裸指针，回调里启动动画会扩容；ASan `ui_anim.c:189` | PR `#230`；`ui.core.reentry_anim_complete_grows_slots`；KI-090 |
| 6 | 10#6、28#1 | 确认 | 中（只在 OOM 时） | `ui_registry.c` 注册控件：`inheritable_props` 入队失败后，同一属性条目先按局部变量 `pe` 释放、又按 `ui->props` 里的副本释放（double free）；`value_names_const` 分配失败时按 0 字节释放 `value_names`；事件与 id 计数器不回滚 | PR `#234`；`ui.core.register_widget_oom_sweep`；KI-093 |
| 7 | 10#1 | 确认 | 高 | `widget_list_view.c:822-830` INSERT 的 `cnt` 超出 `LNV_LIST_MAX_ITEMS - old_count` 时 `uint32` 下溢，memmove 越界写；ASan SEGV `widget_list_view.c:827` | PR `#234`；`ui.widgets.extended.list_view_insert_count_overflow`；KI-091 |
| 8 | 10#7 | 确认 | 中 | `ui_events.c:248`（`set_managed_state_`）与 `ui_theme.c` 的 `lnv_node_set_state` 把 `LNV_STATE_*` 原样传给 `lnv_uisem_notify_state_`（`ui_semantics.c:1098`），观察者按 `LNV_SEM_STATE_*` 解读：DISABLED 0x10 被读成 READ_ONLY，CHECKED 0x20 读成 REQUIRED，SELECTED 0x40 读成 INVALID，INVALID 0x80 读成 SELECTED。`ui_semantics.c:1267-1276` 还把 `sem.states` 同时作为旧值和新值发送 | `neon/T5-QA-01-ui-med`；`ui.semantics.ex.state_changed_bits_and_prop_diffs`；KI-097 |
| 9 | 10#8 | 确认（`ui_binding.c` 部分）；`ui_value.c` 部分误报 | 中 | `ui_binding.c` 的 store 字符串按 `len + 1` 分配、按 `strlen + 1` 释放，内嵌 `\0` 时尺寸不符。`ui_value.c:39-43` 的 `lnv_uival_strfree_` 只用于长度来自 `strlen` 的字符串（路径、名字、主题字符串），属性字符串走驻留池并按 `len + 1` 释放（`ui_value.c:76`、`ui_value.c:217`） | PR `#234`；`ui.binding.store_string_with_nul_bytes`；KI-094 |
| 10 | 10#9 | 确认 | 中 | `ui_events.c` 的 `lnv_uiev_fire_timers_` 每次按当前 `timers.count` 重新扫描；TIMER 处理器用已过期的时间重新请求定时器会被同一循环再次触发，`lnv_ui_update` 不返回 | 本 PR；`ui.events.timer_rerequested_when_due_waits_for_next_frame`（main 上同一帧触发 1000 次，测试封顶）；KI-096 |
| 11 | 10#10 | 误报 | — | `tr` 指向固定数组 `ui->pointers[LNV_UI_MAX_ACTIVE_POINTERS]`（`ui_internal.h`），不会被重新分配；输入事件先入队（`lnv_ui_push_event`），在 `process_queue_` 里逐个处理，一次分发中不会复用槽位；节点分离时的清理（`ui_events.c:1383-1400`）只是 memset 槽位，之后对已清空槽位的 `clear_pointer_` 无害 | 无 |
| 12 | 10#11 | 确认 | 中 | `ui_tree.c` 的 `lnv_ui_update` 在第 5b 步（PROPERTY_CHANGED 事件）和第 7 步（语义观察者）之后无条件 `tree_dirty = 0`，这些回调里产生的脏标记被丢掉，`lnv_ui_needs_frame` 返回 false；要等下一次别处标脏才恢复 | `neon/T5-QA-01-ui-med`；`ui.core.update_preserves_dirty_from_late_callbacks`；KI-098 |
| 13 | 10#12、28#11 | 确认 | 10#12 中（只在 OOM 时）；28#11 高 | `widget_list_view.c`：`active_tmp` 扩容失败时已回收的行留在 `active` 里，下一帧再次回收，同一节点被绑定两次；delegate 回调里对同一个 ListView 调用 `set_model`/`set_delegate`，回收循环继续用已释放的数组（SEGV `widget_list_view.c:1390`） | PR `#234`；`ui.widgets.extended.list_view_realize_oom_no_double_recycle`、`ui.widgets.extended.list_view_delegate_cannot_replace_its_list`；KI-092、KI-093。新的文档化行为（只改 `ui.h` 注释）：在同一个 ListView 的 delegate 回调里调用这两个函数返回 `LNV_ERR_PRECONDITION`，待架构师确认 |
| 14 | 10#13 | 确认 | 低 | `ui_semantics.c` 的 `notify_node_destroyed_` 用固定 64 个虚拟子节点的缓冲，超出部分不通知；`sem_str_buf` 在一帧内随 announce 次数增长（先复制再去重）；uint32 偏移要超过 4 GiB 才截断。调用方是应用自身 | `not started` |
| 15 | 10#14 | 确认 | 低（只在 OOM 时） | `ui_theme.c` 的 `lnv_uistyle_compile_theme_` 在规则循环里失败时，正在编译的那条规则（选择器、驻留字符串引用）没有释放；LSan 报泄漏 | PR `#234`；`ui.style.compile_theme_oom_sweep` |
| 16 | 28#17 | 确认 | 低 | `widget_list_view.c` 的 `set_model`、`set_delegate`、`scroll_to_index`、`set_selection`、`clear_selection` 先 `check_mutable(ui)` 后判 NULL；UBSan `ui_tree.c:24`。扫描整个 `src/ui` 只有这 5 个函数 | PR `#234`；`ui.widgets.extended.list_view_null_ui` |
| 17 | 28#26 | 确认 | 中（只在 OOM 时） | `ui_tree.c` 的 `lnv_node_destroy` 在回调中 `(void)lnv_vec_push(&ui->deferred_destroys, ...)`，失败后子树到 `lnv_ui_destroy` 才回收 | PR `#230`；`ui.core.reentry_deferred_destroy_oom`；KI-093 |
| 18 | 28#27 | 确认 | 中（只在 OOM 时） | `ui_binding.c`：先置 `dirty = true` 再入队，入队失败后这个绑定永远不再更新；`lnv_store_set` 忽略 `notify_scratch` 扩容失败，值已修改但订阅者没收到通知，仍返回 OK | PR `#234`；`ui.binding.binding_queue_oom`、`ui.binding.store_set_notify_oom`；KI-093 |
| 19 | 28#28 | 确认 | 中 | `ui_tree.c` 的 `create_node_`：init 失败时只释放状态、属性和句柄，init 里挂上的父链接、子节点、名字、处理器残留，父节点子链表里留着失效句柄。另外两点：init 里销毁自身后返回 OK，调用方拿到失效句柄（低，`neon/T5-QA-01-ui-med` 修复，返回 `LNV_ERR_STALE_HANDLE` 并将 `*out_node` 置 `{0}`）；fini 之后没有 flush，由 PR `#230` 在 `lnv_node_destroy` 回收后补的 flush 覆盖 | PR `#234`（`ui.core.widget_init_failure_undoes_init`）+ `neon/T5-QA-01-ui-med`（`ui.core.widget_init_self_destroy_returns_stale`）；KI-095 |
| 20 | 28#29 | 确认 | 低 | `ui_events.c` 的 `lnv_uiev_invoke_node_handlers_`：嵌套分发时第一个处理器销毁节点后，同一节点的其余处理器仍被调用；不是内存安全问题 | PR `#230`；`ui.events.nested_dispatch_stops_on_destroyed_node` |
| 21 | 10#15 | 未核实 | 低（暂定） | `ui_binding.c:101-110` 的 store 画刷结构没有锥形渐变角度字段，`ui_draw.c:36-44` 待对照 | `not started` |
| 22 | 10#16 | 未核实 | 低（暂定） | `ui_events.c:677,1110` 的 `time_ns + delay_ns` | `not started` |
| 23 | 10#17、28#35 | 未核实 | 低（暂定） | `ui_tree.c` 的 `lnv_ui_create` 等罕见失败路径 | `not started` |

## 核实过程中发现的新问题

| 编号 | 结论 | 级别 | 证据 | 处理方式 |
|---|---|---|---|---|
| N1 | 确认 | 低 | `ui.style.compile_theme_oom_sweep` 里，某一帧主题编译因 OOM 失败后，下一次成功的 `lnv_ui_update` 没有重新套用样式（按钮 opacity 停在 1，期望 0.5）。测试里已去掉这项断言，只检查泄漏 | `not started` |
