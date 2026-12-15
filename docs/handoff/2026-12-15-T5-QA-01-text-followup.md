# Handoff: 2026-12-15 — `T5-QA-01` Text #243 非阻塞跟进与 `KI-117`（Linux 锁外读字体文件）

- **分支**：`neon/T5-QA-01-text-followup`（基于 `#243` `neon/T5-QA-01-text-perf`）
- **范围**：`src/text/layout.c`、`src/text/platform_linux.c`、`src/text/text_internal.h`、`tests/text/test_text.c`、`docs/security/2026-12-14-gemini-triage-text-docs.md`、`KNOWN_ISSUES.md`
- **状态**：
  - `#243` 局部计数器跟进：`implemented (tested locally on Windows MSVC win-msvc-asan; untested on Linux/macOS/Android)`
  - `KI-117`（`platform_linux.c`）：`implemented (untested on Linux locally; 待 Linux CI ASan/TSan 验证)`

## 1. 改动摘要

1. **`#243` 非阻塞项 1（局部计数器）**：在 `src/text/layout.c` 的 `LyBuilder_` 增加 `perf_scan_steps` 局部计数，10 处循环/二分步数全部改为局部变量自增，在 `ly_builder_free` 一次性调用 `lnv_text_perf_add_layout_scan_steps_`，消除多线程排版时的全局原子缓存行争用。
2. **`#243` 非阻塞项 2（`KI-116` 补充说明）**：在 `KNOWN_ISSUES.md` 与 `docs/security/2026-12-14-gemini-triage-text-docs.md` 注明 `src/text/caret.c:782-797` 按词移动仍对整段求一次词边界，16 MiB 单段后续可缩小到当前行与相邻行。
3. **`KI-117`（`27#6`）**：`src/text/platform_linux.c` 将 `fc_load_matched` 拆分为锁内 `fc_prepare_match_locked_`（`FcFontMatch`、查缓存、拷贝路径与索引）与锁外 `fc_finish_load_unlocked_`（解锁后读取字体文件，再短锁二次查缓存去重，竞争失败方解锁后释放多余 blob）。新增测试钩子 `lnv_text_plat_set_file_loader_for_test_` 与 Linux 并发握手测试 `text.plat_linux_io_outside_lock`（验证慢速 IO 期间不阻塞并发 `match_family`、同路径竞争去重且零泄漏）。

## 2. 本机验证（Windows 11 x86_64，MSVC `win-msvc-asan`）

- `lnv_text_tests`：全部通过（含 `text.layout_linear_complexity`、`text.caret_linear_boundaries_and_alloc`、`text.layout_concurrent_tsan`）。
- `platform_linux.c` 与 `text.plat_linux_io_outside_lock` 仅在 Linux 构建，待 PR CI（`linux-clang-asan` / `linux-clang-tsan` / `linux-gcc-release`）验证。
