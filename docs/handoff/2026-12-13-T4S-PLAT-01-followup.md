# 交接：2026-12-13 — T4S-PLAT-01 跟进（`fs.h` 跨平台符号链接规则与 POSIX 根内链接锁定测试）

- **来源**：PR `#189` 审查跟进项（不阻塞 `#189`、下一 PR 必补）
- **分支**：`neon/T4S-PLAT-01-symlink-doc-followup`（叠在 `#189` `neon/T4S-PLAT-01-hardening` 上）
- **状态**：`implemented (untested on Linux/macOS)`（本机 Windows 编译与测试全绿；新增 POSIX 专项单测由 Linux/macOS CI 验证）
- **未修改工作流文件**：未改动 `.github/workflows/*`

## 变更摘要

1. **`include/lunivect/core/fs.h`**：在 `LnvDirFileSystem` 与 `lnv_dir_file_system_init` 的注释中明确记录跨平台符号链接/重解析点策略差异（仅改注释，不改任何签名或结构布局）：
   - **POSIX（Linux / macOS / Android）**：拒绝根目录之下的一切符号链接（包括目标位于根目录内的链接，一律返回 `LNV_ERR_NOT_FOUND`）；`root` 自身允许经过符号链接（如 macOS `/tmp -> /private/tmp`）；
   - **Windows**：打开后经 `GetFinalPathNameByHandleW` 核对最终路径，允许根目录内且最终路径留在根目录内并匹配请求相对路径的链接/联接点与非重定向重解析点（如 OneDrive 占位文件），拒绝大小写不符、8.3 短名或改写最终路径/逃出根目录的链接；
   - 明确提示可移植资源目录不应在 `root` 内放置符号链接。
2. **`KNOWN_ISSUES.md`**：补全 `KI-008` 的跨平台符号链接差异说明与测试覆盖引用。
3. **`tests/unit/test_fs_context.c`**：新增独立测试 `fs.dir_symlink_intra_root_rejected`，在 POSIX 上固定同目录文件链接、指向根内子目录文件的链接、从子目录指向上级根内文件的链接、以及根内子目录链接一律返回 `LNV_ERR_NOT_FOUND`。
4. **文档同步**：运行 `python tools/docs/api_reference.py` 检查生成的 `docs/api/reference/core.md` 是否受影响（若变更则一并提交）。
