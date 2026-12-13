# 交接：2026-12-13 — T4S-SEC-01 跟进（osu! 路径清洗复用 Core `lnv_path_normalize`）

- **来源**：PR `#187` 审查建议（在 `#189` 合入 `CONIN$`/`CONOUT$` 后落地）
- **分支**：`neon/T4S-SEC-01-osu-reuse-core`（基于 `main` `d25101b`）
- **状态**：`in progress`（本机 Windows `win-clang-debug` 与 `win-msvc-asan` 全绿，待全平台 CI 确认）
- **未修改工作流文件**：未改动 `.github/workflows/*`

## 变更摘要

- `apps/player-demo/osu_importer.c`：移除 52 行重复的 `osu_segment_is_safe_` 实现；`lnv_osu_sanitize_rel_path` 在去首尾空白/引号、将 `\` 转为 `/` 并严格拒绝空段、`.` 与 `..` 后，直接委托 Core 公共稳定函数 `lnv_path_normalize` 完成 UTF-8、控制字符（`<0x20`/`0x7F`）、非法符号、尾随 `.`/空格、段数上限及全部 Windows 保留设备名（`CON`/`PRN`/`AUX`/`NUL`/`CONIN$`/`CONOUT$`/`COM0`–`9`/`LPT0`–`9`/`COM¹`–`³`/`LPT¹`–`³`）的统一校验，零新增公共 API、不再维护两份规则。

## 本机验证

- `win-clang-debug`（`-Werror`）：`lnv_player_demo_tests`（`opus_bg_storyboard_osu` & `osu_audit_regressions`）2/2 PASS，`lnv_fuzz_osu_parser_replay` 4/4 输入 PASS。
- `win-msvc-asan`（`/W4 /WX` + ASan）：`lnv_player_demo_tests`（`opus_bg_storyboard_osu` & `osu_audit_regressions`）2/2 PASS，`lnv_fuzz_osu_parser_replay` 4/4 输入 PASS。
