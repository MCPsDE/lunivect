# 交接：T5-QA-01 Layout 语义层与绑定编译 OOM 修复（28#15、28#25）（2026-12-15）

- 分支：`neon/T5-QA-01-layout-sema-oom`（基于 `origin/main`）
- 状态：implemented (tested locally on Windows MSVC ASan; CI pending)
- 关联：`docs/security/2026-12-14-gemini-triage-layout.md`、`KNOWN_ISSUES.md`（`KI-150`、`KI-151`）

## 变更摘要

完成 `neon.txt` 中剩余全部 2 项 Layout 语义/绑定 OOM 缺陷（`28#15`、`28#25`）：

1. **`KI-150`（`28#15`，高）**：
   - `src/layout/sema/lnvl_sema_internal.h` 新增 `sema_ctx_push_val_(SemaCtx_ *S, ...)`，在值池扩容失败时置 `S->oom = true`；替换 `src/layout/sema/lnvl_sema_values.c` 全部 27 处调用（保留底层 `sema_push_val_` 给 `lnvl_binary.c` 使用）；
   - `src/layout/sema/lnvl_sema.c:2582` 增加 `if (!S.oom) sema_run_lint_(&S);`，防止 OOM 产生的半初始化 `doc` 在 `sema_node_find_prop_sidx_` 触发空指针崩溃。
2. **`KI-151`（`28#25`，中）**：
   - `src/layout/sema/lnvl_sema.c`：`loaded_uses` 扩容/复制、嵌套 `dataContext` 拼接与驻留、`:1925` 附加属性键 `lnvl_unescape_string` OOM 均显式置 `S->oom = true` 并中止；
   - `src/layout/sema/lnvl_sema_values.c`：`:1683`、`:1887`、`:1958` 三处方括号键 `lnvl_unescape_string` OOM 均置 `S->oom = true` 返回 `false`；
   - `src/layout/sema/lnvl_bind.c:800`：字符串字面量反转义返回 `LNV_ERR_OUT_OF_MEMORY` 时保留 `LNV_ERR_OUT_OF_MEMORY` 而非改写为 `LNV_ERR_PARSE`。

## 本地验证（Windows x64，`win-msvc-asan`）

- 回归测试 `layout.sema.qa_value_pool_and_unescape_oom_sweep` 修复前立即在 `lnvl_sema.c:2348`（`sema_node_find_prop_sidx_`）触发 ASan 空指针崩溃；
- 修复后 `lnv_layout_sema_tests` 全量 **`12 tests, 0 failed`**，OOM 全遍历下所有失败返回 `LNV_ERR_OUT_OF_MEMORY` 且跟踪分配器 `live_bytes == 0`（未在 Linux/macOS 上本地测试，交由 CI 验证）。
