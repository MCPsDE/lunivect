# 交接：2026-12-13 — `T4-LSP-01` 跟进（语义缓存差分 Fuzz 目标 `layout_sema_inc`）

> 对应 PR #171 审查非阻塞跟进（为增量语义诊断缓存补差分 fuzz 目标）。
> 注：**改了工作流文件**（`.github/workflows/ci.yml` 增加 `layout_sema_inc` 到 `Fuzz smoke` 列表，满足 `KI-059` 与 `check_repo.py` fuzz 目标守卫，CI 全绿后需由审查者手动合并）。

## 交付内容

- 新增差分 fuzz 目标 [`tests/fuzz/fuzz_layout_sema_inc.c`](../../tests/fuzz/fuzz_layout_sema_inc.c)：
  - 从 7 份典型 `.lnvl` 模板（多分支 UI 树、重复 ID + Lint 警告、Repeat + Grid + 附加属性、Library + Component + StyleSheet、Theme、8 兄弟节点缓存复用/淘汰用例、语法错误恢复用例）或原始 fuzz 字节出发；
  - 每次输入驱动最多 24 步随机编辑（插入精选片段、删除 1–32 B、替换 1–16 B、切换 `opts.disable_lint`），多次跨越 8-store 保留上限触发淘汰；
  - 每一步对比 `lnvl_sema_analyze_incremental` 与全量 `lnvl_parse` + `lnvl_sema_analyze` 的诊断列表：逐条校验数量、错误/警告计数、严重级别、字节偏移与长度、重算行列号、错误码、文件名、消息、提示与 QuickFix 元数据完全一致；
  - 结束时用 `LnvTrackingAllocator` 校验 `live_bytes == 0`。
- 新增 8 份确定性种子语料 `tests/fuzz/corpus/layout_sema_inc/seed_00..07_*.bin`。
- 接入 `tests/CMakeLists.txt`（`LNV_FUZZ_TARGETS`）与 `.github/workflows/ci.yml`（`Fuzz smoke`）。

## 本机验证

- `win-clang-debug` (`-DLNV_WARNINGS_AS_ERRORS=ON`)：`fuzz.layout_sema_inc.replay` 通过；2,000 组随机多步输入（seed=20261213）差分压测 0 崩溃、0 诊断差异、0 泄漏。
- `win-msvc-asan` (`-DLNV_WARNINGS_AS_ERRORS=ON`)：`fuzz.layout_sema_inc.replay` 通过；3,000 组随机多步输入（seed=20261214）差分压测 0 崩溃、0 诊断差异、0 泄漏。
- Linux / macOS 与 libFuzzer 60 s 烟雾测试：待 CI。
