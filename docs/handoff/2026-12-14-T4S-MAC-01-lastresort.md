# 交接记录：T4S-MAC-01 非阻塞跟进 — macOS Core Text 过滤 LastResort 字体

- **日期**：2026-12-14
- **开发者**：Neon
- **任务**：`T4S-MAC-01` 跟进（PR `#203` 审查非阻塞意见第 2 条）
- **状态**：`implemented (untested on macOS; 待 macOS CI 验证)`

## 本次改动

1. **`src/text/platform_macos.c`**：
   - 新增 `ct_is_last_resort_font_(CTFontRef)`，读取 `CTFontCopyPostScriptName` 并忽略可选前导 `.` 后不区分大小写匹配 `LastResort`；
   - 在 `lnv_text_plat_fallback_cluster_` 的单色级联遍历与 `CTFontCreateForString*` 回退结果处过滤 `LastResort`，返回 `false` 使未覆盖码位与 Windows/Linux 一致回退至引擎统一 `.notdef`。
2. **`tests/text/test_text.c`**：
   - 在 `text.system_fonts` 中新增未分配码位 `U+0378` 回归校验：断言 `lnv_text_plat_fallback_cluster_` 返回 `false`，且系统字体排版 `metrics.missing_glyphs == 1`。

## 本地验证

- `win-clang-debug`：`text.system_fonts` PASS；macOS 实测待 `macos-clang-debug` CI 验证。
