# 交接：2026-12-20 `README.md` 同步更新（Phase 5 / Phase 6 真实进度）

- 分支：`neon/docs-readme-phase5-6`（纯文档 PR，基于 `origin/main` `4cdad79b9`）
- 状态：`done (CI)`（待审查）
- 变更内容：
  - 将 `README.md` 状态从过时的 Phase 4S 更新为 Phase 5（`in progress`）与 Phase 6 核心（`done (CI)`）；
  - 控件数量（39 个实体内置控件 / `metadata/widgets/` 共 41 个类含抽象 `Node`、`Control`）与完整分类列表严格从 `metadata/widgets/*.json` 推导；API 参考模块数同步为 `16 modules`（对齐 `docs/api/reference/README.md`）；
  - 写明已有能力（100 万行 `TableView` + 后台排序、10 万节点 `TreeView`、`PropertyGrid`、`DockSpace`、D3D12、`Render3D`/`Scene3D`/`Ext::ModelImport` 等）并如实列明未完成项（`RFC-0028` 工作台控件、macOS 原生 `NSMenu`、OpenGL ES 3.0、Android/iOS 移动端适配、Windows ARM64、Phase R 发布项等），不写任何未实测的性能数字或对比结论。
- 验证：UTF-8 无 BOM / LF、WSL `python3 tools/checks/check_repo.py` 通过。
