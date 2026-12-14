# Gemini 审查结果逐条核实记录（2026-12-14，`T5-QA-01`）

> 规则（`T5-QA-01`）：
> - 本文件记录对 Gemini 审查报告（`06`–`17`）的逐条人工/实测核实结论，原始输出不入库；
> - 结论仅使用：`确认` / `误报` / `已知 KI` / `重复`；
> - 每条给出具体 `文件:行号` 证据；误报须写明理由；确认的中危及以上问题须配复现测试、修复并登记 `KI-*`；
> - 严重程度以核实后为准。注：批次 0（`16-ci.md`）记录随 PR `#220` 合入。

---

## 批次 A：门禁与发布脚本（来源：`15-tools.md`，登记 `KI-075`）

| 编号 | 核实结论 | 核实级别 | 证据（`文件:行号`） | 处理与回归测试 |
|---|---|---|---|---|
| `15-tools` #1 | 确认 | 高 | `tools/sdk/package_sdk.py:418-473`（`verify_archive`）、`:147-159`（`validate_symlink_within`）：未逐段校验成员路径，允许 `..`/`\`/盘符、重复条目静默覆盖，POSIX 上 `os.path.normpath` 不折叠 `\` 导致逃逸绕过 | 已修复：新增 `_validate_archive_rel_path` 与跨平台 `_validate_symlink_target_posix`（`posixpath.normpath` + 盘符/反斜杠/链式符号链接/环检测），拒绝重复及大小写冲突条目；单测 `test_verify_archive_rejects_traversal_duplicates_and_windows_symlinks`。 |
| `15-tools` #2 | 确认 | 高 | `tools/fuzz/run_campaign.py:533-556`（`g07_verdict`）、`:503-530`（`merge_reports`）、`:658,715`（`main`）：仅查 `len(rows)` 未查集合等于 `set(TARGETS)`、缺失 `exit_code` 默认 0、盲信 `saturated`、`merge_reports` 混并异构 OS/Sanitizer、未验证二进制 Sanitizer 符号 | 已修复：`g07_verdict` 严格核对 `TARGETS` 无重复无缺失、强制 `exit_code == 0` 且按固定 G-07 常量重算饱和（含 `execs > 0`、`final_cov > 0`、`tail_cov_gain_pct <= 1.0`）；`merge_reports` 拒绝异构 `os`/`sanitizers`；新增 `verify_binary_sanitizers()`；单测 `test_merge_reports_and_g07_verdict`。 |
| `15-tools` #3 | 确认 | 高 | `tools/release/check_release.py:526,567,586-588`：默认不失败（退出码 0），且 `--skip-repo-check --strict` 仍输出 `ready_for_owner_signoff: true` 并退出 0 | 已修复：默认在 `failed > 0` 或 `not ready_for_owner_signoff` 时退出 1（新增 `--no-fail` 供纯报告预览）；`skip_repo_check=True` 强制 `ready_for_owner_signoff = False`；单测 `test_gate_fail_closed_regressions_15_tools`。 |
| `15-tools` #4 | 确认 | 高 | `tools/release/check_release.py:226-236`（`evaluate_g07_json`）：宽泛 `except Exception:` 吞掉 `KeyError` 后退回信任自报 `"g07_verdict": "PASS"` | 已修复：按路径直接加载 `tools/fuzz/run_campaign.py`，缺失或结构异常一律返回 `INCOMPLETE` 与原因，绝不回退信任自报字段；单测 `test_gate_fail_closed_regressions_15_tools`。 |
| `15-tools` #5 | 确认 | 高 | `tools/checks/check_media_zero_link.py:75-137,174-217`：无参返回 0、`parse_pe_imports` 损坏/非 PE 静默返回 `[]`、OFF 模式缺少 `.map` 与 PE 正向哨兵 | 已修复：无 `--map`/`--binary` 退出 2；`parse_pe_imports` 对无效 PE/导入表抛 `ValueError`；新增 Core map 符号哨兵与 Windows 运行库 DLL 哨兵；单测 `test_check_media_zero_link_fail_closed_sentinels`。 |
| `15-tools` #6 | 确认 | 高 | `tools/sdk/package_sdk.py:107-120`（`infer_installed_modules`）：仅含共享库前缀无静态模块库时静默回退 `["core"]`，导致 SBOM 漏报非 Core 依赖 | 已修复：无静态库时解析 `lib*/cmake/Lunivect/*.cmake` 目标列表；仍无法推断则抛 `SdkPackageError` 要求显式传 `--modules`；单测 `test_shared_only_prefix_infers_from_cmake_or_raises_and_version_strict`。 |
| `15-tools` #7 | 确认 | 高 | `tools/checks/check_abi.py:329-347`、`tools/checks/check_repo.py:124-127,213-216,254-258,320-324`：缺失 `specs/abi-1.0.json`、`modules.json`、`generated.json`、`ci.yml` 或 `include/` 时静默跳过整项门禁 | 已修复：默认 fail-closed 报错（测试最小目录场景显式使用 `allow_missing_configs=True` / `--allow-missing-configs`），且 `abi-1.0.json` 缺失时仍执行规则 4（experimental 回指）；单测 `test_missing_configs_and_abi_baseline_fail_closed_by_default`。 |
| `15-tools` #8 | 确认 | 中 | `tools/bench/map_size_breakdown.py:360,386,446-454,488`：整列判定与 MiB 数字硬编码、硬编码“无本地未提交改动”与日期 `"2026-12-14"`、无 `--exe` 时 `dual_exe == 0` 除零崩溃 | 已修复：改为动态区间判定、诚实标注 `unknown`/`-modified`、默认日期取当日、`dual_exe == 0` 防除零；单测 `test_markdown_verdicts_are_dynamic_and_zero_exe_safe`。 |
| `15-tools` #9 | 确认 | 中 | `tools/release/check_release.py:165-187,483-498`：`KNOWN_ISSUES.md` 缺失/0 行时判通过，首列不剥反引号/粗体，宽泛子串如 `"依赖后端"`/`"平台限制"` 自动豁免未解决缺陷 | 已修复：缺失或 0 条记录判失败；首列剥离 Markdown 标记；收紧 `_WAIVED_OR_DEFERRED_MARKERS` 移除易误豁免的宽泛词；单测 `test_gate_fail_closed_regressions_15_tools`。 |
| `15-tools` #10 | 确认 | 中 | `tools/release/check_release.py:196-216,418-424`：缺失/unknown 提交号被放行并称“来自干净提交 `unknown`”，且不核对 git `HEAD` | 已修复：空或 `unknown` 直接判 `G-06` 失败；在 git 仓库内比对 `HEAD` 前缀（需显式 `--allow-stale-reports` 豁免）；单测 `test_gate_fail_closed_regressions_15_tools`。 |
| `15-tools` #11 | 确认 | 中 | `tools/checks/check_install_smoke.py:94-159`：字面匹配写死 `3.4.22` 与 4 空格缩进，格式微调即静默跳过两项负向守卫测试 | 已修复：正则动态提取 SDL3 版本与空白，结合 `CMakeCache.txt` 在预期应有守卫但缺失时抛 `RuntimeError`；单测 `test_check_install_smoke_negative_guards_fail_when_missing`。 |
| `15-tools` #12 | 确认 | 中 | `tools/bench/check_regression.py:32-38,59-68,128-218`：`extract_numeric` 接受 `bool`/NaN/Inf、未知 `op` 静默按 `>=`、基线为 0 时跳过相对回归、缺 `jsonschema`/schema 静默跳过 | 已修复：排除 `bool` 与非有限浮点、严格校验 `op in ("<=", ">=")`、基线 0 升至正数判回归、缺 schema 时打印告警并支持 `strict_schema=True` 报错；单测 `test_regression_gate_15_tools_hardening`。 |
| `15-tools` #13 | 确认 | 中 | `tools/bench/bench.py:784-806,1595,1745`：`suite_mem_idle` 不检查 `proc.returncode`、`--suites` 拼写错误静默忽略、`generator.arguments` 泄露绝对路径 | 已修复：非零退出抛 `BenchError`；校验 `chosen - VALID_SUITES` 报错退出 2；对路径参数值脱敏为 `<redacted>/<name>`；单测 `test_bench_rejects_unknown_suites`。 |
| `15-tools` #14 | 确认 | 中 | `tools/fuzz/run_campaign.py:132-142,261-279,733-734`：`-merge=1` 失败仍退出 0，无统计输出日志静默填全 0 | 已修复：`main` 失败判定纳入 `merge_exit_code != 0` 与 `log_parse_error`；`parse_fuzz_log` 输出 `parsed_stats` 布尔标记；单测 `test_merge_reports_and_g07_verdict`。 |
| `15-tools` #15 | 确认 | 中 | `tools/checks/check_repo.py:430,460,496-504`、`tools/checks/not_implemented.py:58,65`：源码含 NUL 跳过、同行合法+非法 TODO 漏报、`sizeof(struct T)` 漏报、`not_implemented.py` 漏 `.m`/`.cpp` 及同行比较+返回 | 已修复：明确文本后缀遇 NUL 报错；TODO 逐个匹配校验；`RFC0021_SIZE_CMP_*` 支持可选 `struct `；`not_implemented.py` 覆盖全部 `CODE_SUFFIXES` 并先剔除比较片段再查 `CODE`；单测 `test_nul_byte_mixed_todo_struct_sizeof_and_not_implemented_obj_c`。 |
| `15-tools` #16 | 确认 | 低 | `tools/sdk/package_sdk.py:70-73,137-143`：`read_project_version` 失败静默返回 `"0.0.0"`、`is_executable_entry` 在 POSIX 依赖宿主 `+x` 位导致跨 OS 不一致 | 已修复：`project\s*\(` 失配抛 `SdkPackageError`；移除 `os.name != "nt"` 宿主模式位分支；单测 `test_shared_only_prefix_infers_from_cmake_or_raises_and_version_strict`。 |
| `15-tools` #17 | 确认 | 低 | `tools/release/gen_changelog.py:93,236-246`：`--rev` 可注入 `-` 选项、`"1.0" in t_low` 误将 `0.1.0` 归类至 Phase 4S | 已修复：拒绝 `-` 开头 `rev` 并先 `rev-parse --verify` 加 `--`；改为词边界正则 `r"(?<![0-9.])1\.0\b"`；单测 `test_changelog_rev_flag_injection_and_0_1_0_classification`。 |
| `15-tools` #18 | 确认 | 低 | `tools/checks/check_repo.py:110-119,251,267`：`walk` 未排序导致报错顺序非确定、`FUZZ_CI_LOOP` 会被 `ci.yml` 前方无关 `for t in` 劫持 | 已修复：`walk` 改 `sorted(root.rglob("*"))`；`check_fuzz_ci` 定位至 `Run fuzzers` 步骤后搜索；单测 `test_fuzz_ci_ignores_earlier_unrelated_for_t_loop`。 |
