# Gemini 审查核实记录：Layout 与 LSP（2026-12-15，`T5-QA-01`）

> 范围：`src/layout/`、`tools/lnvl-ls/`、`include/lunivect/layout.h`（对应报告 `11-layout.md`，排除已登记的 `KI-053`、`KI-054`、`KI-055`、`KI-067`）。
> 规则：
> - 原始审查报告不入库，本文件仅记录核实结论与代码证据；
> - 结论只用 `确认` / `误报` / `已知 KI` / `重复`；
> - 每项确认缺陷先写出修复前失败的回归测试再修复；
> - 本机核实环境：Windows 11 x86_64，MSVC `win-msvc-debug`（`/RTC1` `/W4 /WX`），Linux ASan/UBSan/TSan/GCC Release、macOS、Android 待 PR CI 验证。

---

## 1. 首批高危修复（PR 1，分支 `neon/T5-QA-01-layout-1`）

本批覆盖 `11-layout.md` 中语法、语义、绑定编译、二进制解码、主题池构建与 LSP 全部 9 项高危问题：

| 编号 | 来源报告 | 结论 | 核实后级别 | 证据（`文件:行号`） | 处理方式（测试 / KI） |
|---|---|---|---|---|---|
| L-01 | `11#1` | 确认 | 高 | `src/layout/sema/lnvl_sema_values.c:632,675-698`（`sema_parse_brush_`）：同一渐变画刷表重复出现 `"stops"` 时未拒绝也未重置 `stop_n`，写入 `tmp_stops[64]` 越界写栈（修复前 `40+40` 停靠点在 Windows Debug `/RTC1` 直接栈溢出崩溃） | 遇 `has_stops == true` 立即返回 `false` 拒绝重复 `"stops"`，循环内补 `stop_n >= LNVL_SEMA_MAX_GRAD_STOPS` 保护。测试 `layout.sema.qa_duplicate_brush_stops_no_overflow`。`KI-077` |
| L-02 | `11#2` | 确认 | 高 | `src/layout/syntax/lnvl_parser.c:631-700`（`lnvl_p_intrinsic_` ↔ `lnvl_p_value_`）：互递归未调 `lnvl_p_check_limits_()` 也不计 `P->depth` / `P->node_count`（修复前 400 层 `bind(bind(...))` 无诊断返回 `has_errors == false`） | `lnvl_p_intrinsic_` 入口检查深度与节点上限并维护 `P->depth`/`P->node_count`，超限跳过平衡 `(...)`/`{...}` 生成 `ERROR`；`lnvl_p_finish_` 将 `LNVL_CST_INTRINSIC` 计入 `subtree_brace_height` 与 `subtree_reuse_nodes`。测试 `layout.syntax.qa_intrinsic_recursion_depth_limit`（含增量等价断言）。`KI-078` |
| L-03 | `11#3` | 确认 | 高 | `src/layout/binary/lnvl_binary.c:1503` 放行 `COMP.template_root_node == UINT32_MAX`，`src/layout/runtime/layout_runtime.c:1776` 实例化组件引用时直接传给 `inst_build_node_` 索引 `nodes[0xFFFFFFFF]` 越界读 | `lnvl_binary_decode` 要求 `template_root_node < doc->node_count`；`inst_build_comp_ref_node_` 同步前置边界校验返回 `LNV_ERR_INVALID_DATA`。测试 `layout.sema.qa_binary_comp_invalid_template_root`（修复前解码返回 `LNV_OK`）。`KI-079` |
| L-04 | `11#5` | 确认 | 高 | `src/layout/runtime/layout_doc.c:750-798`（`lnv_layout_build_theme_from_block_`）：累加 `total_setters`/`total_stops`/`total_tracks` 与乘法无上限及溢出保护，紧凑 `.lnvlb` 可令 1,200 条 setter 共享 256 轨 `VALP_TRACKS` 触发 307,200 轨分配（32 位可回绕越界写，64 位可放大至数 GiB） | 对 token/rule/setter/stop/track 施加硬上限（`65536` / `262144`）并统一使用溢出安全加减与 `lnv_mul_overflow_size`，超限返回 `LNV_ERR_LIMIT_EXCEEDED`。测试 `layout.runtime.qa_theme_pool_amplification_limit`（修复前返回 `LNV_OK`）。`KI-120` |
| L-05 | `11#6` | 确认 | 高 | `src/layout/sema/lnvl_sema.c:1137-1156`（`sema_analyze_component_def_`）：先更新 `comp_cap = nc` 后扩容 `comp_visiting`，部分 OOM 后 `comp_cap > comp_visit_cap` 且调用方（`:905`、`:2546`）继续循环在下一组件触发空指针解引用或堆越界写 | 拆分 `comp_count == comp_cap` 与 `comp_count >= comp_visit_cap` 两次独立容量校验，并在两处 `Library` 循环加 `&& !S->oom`。测试 `layout.sema.qa_component_visiting_oom_sweep`（OOM 全遍历，零泄漏）。`KI-121` |
| L-06 | `11#10` | 确认 | 高 | `src/layout/syntax/lnvl_parser.c:1608` 允许 `LNVL_PARSE_FAST` 增量复用省略了 trivia 的绿树，导致 `text_len` 偏小误判复用、编辑后误报 `LNVL2001` 及 `lnvl_fill_red_fast_` 跨分配指针比较 UB / 红节点偏移归零 | `can_share_stores = (old_cst->flags == flags) && ((flags & LNVL_PARSE_FAST) == 0u)`。测试 `layout.syntax.qa_incremental_fast_mode_parity`（修复前 4 项断言失败）。`KI-122` |
| L-07 | `11#11` | 确认 | 高 | `src/layout/sema/lnvl_bind.c:1021-1031`（`bc_parse_unary_`）：一元 `-` 后遇 `BT_INT` 无条件 `bc_next_` 后再调 `lnvl_parse_number_i64`，失败时不回退，吞掉 token（修复前 `"-9223372036854775809 - 1"` 被错编为 `+1`、`"-0x 5"` 返回 `LNV_OK`） | 先 `bc_peek_`，仅在 `lnvl_parse_number_i64` 成功时消费 token；失败留给 `bc_parse_primary_` 走 `double` 回退或报错。测试 `layout.sema.qa_bind_unary_minus_overflow_int`（验证 `INT64_MIN`、`f64` 回退、`"-0x 5"` 拒绝）。`KI-123` |
| L-08 | `11#12` | 确认 | 高 | `tools/lnvl-ls/lnvl_lsp_features.c:1211`（`build_relative_uri_`）：对非 NUL 结尾源码切片调用 `strstr(rel, "..")`；后文含 `"Loading..."` 时合法 `uses` 定义跳转返回 `null`，含 `\u0000/../../` 时绕过校验 | 改为 `[0, rel_len)` 有界扫描，拒绝前导 `/`、NUL/控制字符、`\`、`?`/`#`、百分号编码穿越及 `..` 段，并剥离 `base_uri` 查询与片段。测试 `layout.lsp.qa_definition_relative_uri_bounds`（修复前 3 项断言失败）。`KI-124` |
| L-09 | `11#13` | 确认 | 高 | `tools/lnvl-ls/lnvl_lsp_features.c:381-424`（`semtok_emit_span_`）：默认 UTF-16 模式下每个 token 调用两次 `lnvl_line_index_offset_to_pos` 从行首重扫，800 字段单行文件解码字节数呈 O(N²) | `tools/lnvl-ls/lnvl_lsp_pos.c` 新增单调游标 `lnvl_line_index_advance_pos` 并接入 `SemTokCtx_`。确定性字节计数测试 `layout.lsp.qa_semtok_utf16_linear_single_line`（800 字段单行解码 ≤ 2×文档长度，修复前失败）。`KI-125` |

---

## 2. 第二批高危修复（PR 2，分支 `neon/T5-QA-01-layout-2`）

本批覆盖 `11-layout.md` 中剩余全部 4 项高危运行时缺陷（至此 `11-layout.md` 全部 13 项高危已核实并修复）：

| 编号 | 来源报告 | 结论 | 核实后级别 | 证据（`文件:行号`） | 处理方式（测试 / KI） |
|---|---|---|---|---|---|
| L-10 | `11#4` | 确认 | 高 | `src/layout/runtime/layout_runtime.c:383-437`（`eval_slot_prop_or_tr_`）：`tr()` 多个字符串绑定参数共用单一 `inst->vm.out_str`，后续参数求值覆写或扩容重分配后先前的 `arg_vals[i].u.str.ptr` 悬空（修复前 `win-msvc-asan` 在 `tr_concat_two_cb_` 报 `heap-use-after-free`） | 在 `LnvLayoutInstance` 新增复用缓冲 `tr_args_scratch`，将每个字符串绑定参数以 NUL 结尾追加到 `tr_args_scratch` 并记录偏移，循环结束不再扩容后统一回填指针（稳态零额外分配）。测试 `layout.runtime.qa_tr_multiple_string_bindings`。`KI-126` |
| L-11 | `11#7` | 确认 | 高 | `src/layout/runtime/layout_runtime.c:2073-2132`（`inst_unsub_model_rec_`）：`lnv_layout_instance_set_model` 仅取消 `dep_tokens`，未提前取消 `TWO_WAY` 绑定的 `ui_bind_sub`；`inst_rebind_model_rec_` 在前置槽失败时，后续 `TWO_WAY` 绑定仍指向旧 `LnvModel`，释放旧模型后触发 UAF（修复前 `win-msvc-asan` 在 `lnv_uibind_on_prop_set_` 报 `heap-use-after-free`） | 在 `inst_unsub_model_rec_` 中同步取消全部 `LNV_LAYOUT_BIND_KIND_TWOWAY` 的 `ui_bind_sub` 再切换 `inst->model`。测试 `layout.runtime.qa_set_model_partial_failure_unsubs_twoway`。`KI-127` |
| L-12 | `11#8` | 确认 | 高 | `src/layout/runtime/layout_runtime.c`（`proxy_model_get_` / `dep_model_changed_cb_` / `lnv_layout_apply_patch` / `lnv_layout_instance_set_model` / `lnv_layout_instance_destroy`）：缺少重入深度保护，`resolve_tr`/`on_eval_error`/`LnvModel` 回调中调用 `lnv_layout_instance_destroy`、`lnv_layout_apply_patch` 或 `lnv_layout_instance_set_model` 立刻释放或破坏外层正在使用的 `inst`（修复前 `win-msvc-asan` 在 `reentry_tr_cb_` 报 `heap-use-after-free`） | 新增 `busy_depth` 与 `destroy_pending`（`inst_leave_busy_`）：回调或变更期间重入 `apply_patch`/`set_model` 返回 `LNV_ERR_PRECONDITION`，重入 `destroy` 延迟到最外层归零后再销毁且避免返回指向已销毁 `tr_scratch` 的悬空指针；事件转发器 `layout_event_forwarder_` 先拷贝局部目标再派发，保留事件内合法热重载/切模型/销毁能力。测试 `layout.runtime.qa_callback_reentry_destroy_patch_set_model`。`KI-128` |
| L-13 | `11#9` | 确认 | 高 | `src/layout/runtime/layout_runtime.c:73-75,1789-1791`（`inst_build_comp_ref_node_`）：当外层组件的模板根本身是另一个带参数组件时，直接覆写 `in->param_vals`/`in->param_strs`/`in->param_count`，同时泄漏内层参数数组并破坏 `inst_find_params_`（修复前 `inner_txt` 读出外层参数并泄漏 3 块分配） | 将单份参数字段改为拥有链表 `LnvLayoutParamFrame_ *param_frames`（最内层在链表头，外层挂到链表尾，节点销毁时逐帧释放，帧结构体在 `inst_build_node_` 前分配保证 OOM 安全）。测试 `layout.runtime.qa_nested_component_root_params_scope_and_no_leak`（含跟踪分配器零泄漏校验）。`KI-129` |

---

## 3. 第三批：`28-audit-error-paths.md`（`neon.txt`）语义层 OOM 吞错修复（分支 `neon/T5-QA-01-layout-sema-oom`）

| 编号 | 来源报告 | 结论 | 核实后级别 | 证据（`文件:行号`） | 处理方式（测试 / KI） |
|---|---|---|---|---|---|
| L-14 | `28#15` | 确认 | 高 | `src/layout/sema/lnvl_sema.c:313-327`（`sema_push_val_`）与 `lnvl_sema_values.c:932-1509`（27 处调用）未将值池 OOM 写入 `S->oom`；且 `lnvl_sema.c:2582` 在 `S.oom` 为真时仍调用 `sema_run_lint_`，ASan 在 `lnvl_sema.c:2348`（`sema_node_find_prop_sidx_`）直接报空指针访问违规 | 新增 `sema_ctx_push_val_` 置位 `S->oom = true` 并替换全部 27 处调用；`lnvl_sema_analyze` 在 `!S.oom` 时才运行 `sema_run_lint_`。OOM 全遍历回归测试 `layout.sema.qa_value_pool_and_unescape_oom_sweep`。`KI-150` |
| L-15 | `28#25` | 确认 | 中 | `src/layout/sema/lnvl_sema.c:936-950`（`loaded_uses`）、`:1681-1699`（嵌套 `dataContext`）、`:1925`、`lnvl_sema_values.c:1683,1887,1958` 吞掉分配/`lnvl_unescape_string` OOM；`lnvl_bind.c:800` 将字符串反转义 OOM 转成 `LNV_ERR_PARSE` | 全部 6 处 OOM 显式置 `S->oom = true` 并中止；`lnvl_bind.c:800` 原样返回 `LNV_ERR_OUT_OF_MEMORY`。OOM 全遍历回归测试 `layout.sema.qa_value_pool_and_unescape_oom_sweep`。`KI-151` |

---

## 4. 其余条目状态（`not started`，留待后续 PR）

- **中危（20 项）**：`11#14`–`11#33` — `not started`。
- **低危（9 项）**：`11#34`–`11#42` — `not started`。
