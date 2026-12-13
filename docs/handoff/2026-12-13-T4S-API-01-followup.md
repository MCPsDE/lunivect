# 2026-12-13 · T4S-API-01 跟进（收紧 `LNV_*_SIZE_1_0` 覆盖守卫与修正 `1.0-stable-scope.md` 计数）

- **状态**：`implemented (tested on Windows win-clang-debug; CI pending)`
- **分支**：`neon/T4S-API-01-followup-size-and-counts`（叠于 PR #184 `neon/T4S-API-01-rfc0021-structs`，#184 合并后自动改回 `main`）
- **依据**：PR `#184` 与 PR `#185` 审查跟进项

## 改动摘要

1. **收紧 `LNV_*_SIZE_1_0` 宏覆盖守卫（PR `#184` 跟进）**：
   - 将 6 个公共头文件（`core/alloc.h`、`core/fs.h`、`core/job.h`、`core/log.h`、`platform.h`、`text.h`）中的 `#if !defined(LNV_*_SIZE_1_0)` 改为 `#if !defined(LNV_TEST_ALLOW_SIZE_1_0_OVERRIDE_) || !defined(LNV_*_SIZE_1_0)`，确保应用侧无法静默覆写冻结 1.0 常量（未定义测试专用宏时始终无条件定义）；
   - `tests/unit/test_rfc0021_compat.c` 在覆写 `LNV_ALLOCATOR_SIZE_1_0` 前显式定义 `LNV_TEST_ALLOW_SIZE_1_0_OVERRIDE_`。
2. **修正 1.0 稳定范围计数（PR `#185` 跟进）**：
   - 核实原 `699 + 197 = 896` 多计的 4 项为 `include/lunivect/config.h:90,92,95,98` 的 4 行 `#define LNV_API` 宏定义（并非导出函数）；
   - 修正 `specs/1.0-stable-scope.md` 中 `config.h` 行（`4 → 0`）与总计（`695 + 197 = 892`，并注明 PR `#182` 新增 2 项后为 `697 + 197 = 894`），并在 `specs/1.0-stable-scope.md` 与 `docs/rfc/0021-host-interface-evolution-and-abi.md` §4 明确声明一切符号计数以 `schemas/api.schema.json` 为唯一事实来源。

## 本机验证结果

- `win-clang-debug`（`-Werror`）：`lnv_unit_tests context.`（8/8，含 `test_rfc0021_compat.c`）、`lnv_amal_unit_tests context.`（8/8）与 `lnv_header_cpp` 全部通过；
- `tools/docs/api_reference.py` 与 `tools/checks/check_repo.py`：0 跟踪文件违规。
- Linux / macOS / Android 待 CI 验证。
