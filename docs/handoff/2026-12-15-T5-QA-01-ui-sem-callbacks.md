# 2026-12-15 — T5-QA-01（#257 跟进：`ui_semantics.c` 控件回调重入守卫）

- **分支**：`neon/T5-QA-01-ui-sem-callbacks`
- **范围**：`src/ui/ui_semantics.c`、`tests/ui/test_ui_semantics_ex.c`、`docs/handoff/2026-12-15-T5-QA-01-ui-sem-callbacks.md`
- **背景**：PR #257 审查意见（非阻塞跟进项）：`src/ui/ui_semantics.c` 中 `semantic_info` / `semantic_action` 等控件回调在调用前需按 `src/ui/ui_internal.h:428-437` 升高 `callback_depth`，回调后不得继续使用回调前取得的 `n` / `cls` / `explicit_name`。

## 改动摘要

1. **`src/ui/ui_semantics.c`**：
   - `lnv_ui_semantics`：调用 `cls->resolved_cb.semantics` 后按句柄重新查找 `n`（若节点已在回调中销毁则清空 `out`、冲刷延迟销毁并返回 `LNV_ERR_STALE_HANDLE`）；从存活节点重新读取 `explicit_name` 后冲刷延迟销毁。
   - `lnv_ui_semantic_info`：
     - `sub_id == 0`：调用 `lnv_ui_semantics` 后按句柄重新查找 `n`/`cls`；调用 `cls->resolved_cb.semantic_info` 前后维护 `callback_depth`；回调后重新查找 `n`（销毁则返回 `LNV_ERR_STALE_HANDLE`）并重新读取 `explicit_name`，退出前冲刷延迟销毁。
     - `sub_id != 0`：调用 `cls->resolved_cb.semantic_info` 前后维护 `callback_depth`；回调后重新查找 `n`（销毁则返回 `LNV_ERR_STALE_HANDLE`）再读取 `n->states`/`n->layout_cache`，退出前冲刷延迟销毁。
   - `lnv_ui_semantic_action_ex`：调用 `lnv_ui_semantic_info` 后重新查找 `n`/`cls`；调用 `cls->resolved_cb.semantic_action`（实节点与虚拟子节点两条路径）前后维护 `callback_depth`；实节点返回 `LNV_ERR_UNSUPPORTED` 落入默认路径时重新查找 `n`（销毁则冲刷并返回 `LNV_ERR_STALE_HANDLE`）；`INCREMENT`/`DECREMENT` 在 `lnv_node_set` 后复查节点存活再派发 `VALUE_CHANGED`。
   - 其余语义回调与遍历（`lnv_uisem_is_transparent_`、`lnv_uisem_nearest_nontransparent_`、`lnv_uisem_collect_children_rec_`、`lnv_uisem_collect_real_ex_rec_`、`lnv_uisem_collect_virtual_ex_`、`lnv_ui_semantic_children`、`lnv_ui_semantic_children_ex`、`lnv_ui_semantic_focused`、`lnv_ui_semantic_hit_test`）：全路径维护 `callback_depth`、改为按 `LnvNode` 句柄传递/复查并冲刷延迟销毁，杜绝回调扩容 `ui->nodes` 或自毁导致的悬空指针。
2. **`tests/ui/test_ui_semantics_ex.c`**：
   - 新增 `ui.semantics.ex.reentry_semantic_info_and_action_destroy`：在 ASan + `LnvTrackingAllocator`（`live_bytes == 0`）下覆盖 5 个重入场景：
     1. `semantic_info(sub_id == 0)` 内自毁节点（含 `accessibleName`）；
     2. `semantic_info(sub_id == 0)` 内新增 300 节点触发 `ui->nodes` 扩容并替换 `accessibleName`；
     3. `semantic_info(sub_id == 1)` 虚拟子节点查询内自毁属主节点；
     4. `semantic_action(sub_id == 0)` 自毁节点并返回 `LNV_ERR_UNSUPPORTED`（落入默认路径）；
     5. `semantic_action(sub_id == 1)` 虚拟子节点动作内自毁属主节点。

## 验证记录（AGENTS.md §6）

- **状态**：`implemented (untested on Linux/macOS locally; verified on Windows MSVC ASan)`
- Windows MSVC ASan (`build/win-msvc-asan`)：
  - `ctest --test-dir build/win-msvc-asan -R "^(ui\.|a11y\.)" --output-on-failure`：16/16 PASS（含 `ui.semantics.ex` 与 `a11y.win32`）。
  - `python tools/checks/check_repo.py`：0 非 `.agy/` 违规。
