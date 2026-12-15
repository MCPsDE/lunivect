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

## 2. 其余条目状态（`not started`，留待后续 PR）

- **高危（运行时重入与生命周期，4 项）**：`11#4`（`tr()` 多字符串绑定共享 `vm.out_str` UAF/覆写）、`11#7`（`set_model` 部分失败遗留 `TWO_WAY` 订阅 UAF）、`11#8`（回调重入 `destroy`/`apply_patch`/`set_model` UAF）、`11#9`（嵌套组件模板根覆写 `param_vals`/`param_strs` 泄漏与作用域错乱）— `not started`。
- **中危（20 项）**：`11#14`–`11#33` — `not started`。
- **低危（9 项）**：`11#34`–`11#42` — `not started`。
