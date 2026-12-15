# 交接：T5-QA-01 Text/Docs 核实报告 §3 遗留项收尾（2026-12-15）

- 分支：`neon/T5-QA-01-text-docs-wrapup`（基于 `origin/main`）
- 状态：implemented (tested locally on Windows MSVC ASan; CI pending)
- 关联：`docs/security/2026-12-14-gemini-triage-text-docs.md`

## 变更摘要

收尾 `docs/security/2026-12-14-gemini-triage-text-docs.md` §3 全部 3 项小改动（并顺带覆盖 `28#36` Layout `lnv_layout_diag_get`）：

1. **`include/lunivect/ui.h:1066-1071` 与 `docs/api/reference/ui.md`**：
   - 更新 `LNV_WIDGETS_LAYOUT`（7）、`LNV_WIDGETS_BASIC`（14）、`LNV_WIDGETS_EXTENDED`（8，补全 `MenuItem`、`MenuSeparator`、`VideoView`）及 `lnv_ui_register_builtin_widgets` 注释，与 `src/ui/ui_layout.c:1683-1724` 一致；
   - 仅改注释，未改任何签名或常量值；运行 `tools/docs/api_reference.py` 更新 `docs/api/reference/ui.md` 并通过 `tools/checks/check_abi.py --check`。
2. **`src/layout/runtime/layout_doc.c`**：
   - `lnv_layout_load_uri` 在参数非法（含 `desc->fs == NULL`）、不安全 `res://` URI、以及 `lnv_fs_read_all` 失败（含 `LNV_ERR_NOT_FOUND`）路径统一调用 `lnv_context_fail` 写入 `lnv_context_last_error`；
   - `lnv_layout_diag_get` 入口在 `out_diag != NULL` 时先清零 `*out_diag`（`28#36`）；
   - 新增失败先行测试 `layout.runtime.qa_load_uri_sets_last_error_and_diag_get_zeros`。
3. **`tools/docs/extract_guide_examples.py` 与 `docs/guides/06-embedding.md`**：
   - 将 `PREAMBLE` 的 `my_host_set_cursor` / `my_host_set_text_input` 改为 `LnvUiHostServices` 签名，补充 `my_host_open_url` / `my_host_request_frame`；
   - `docs/guides/06-embedding.md` §6.2 完整展示全部 6 个 `LnvUiHostServices` 回调赋值。

## 本地验证（Windows x64，`win-msvc-asan`）

- `tools/checks/check_abi.py --check`：PASS。
- `lnv_guide_examples_c`（C17）与 `lnv_guide_examples_cpp`（C++17）：编译通过，零警告。
- `layout.runtime.qa_load_uri_sets_last_error_and_diag_get_zeros`：修复前 6/6 断言失败；修复后 `lnv_layout_runtime_tests` 全量通过（未在 Linux/macOS 上本地测试，交由 CI 验证）。
