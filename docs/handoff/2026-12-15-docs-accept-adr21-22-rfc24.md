# 2026-12-15 文档定案收尾：`ADR-0021`、`ADR-0022`、`RFC-0024` 转 `Accepted` 与 `DECISIONS.md` 登记

- 关联 PR：`#263`（`ADR-0022`）、`#265`（`RFC-0024`）、`#266`（`ADR-0021`）
- 分支：`neon/docs-accept-adr21-22-rfc24`
- 状态：`review`（纯文档定案收尾，不修改 `KNOWN_ISSUES.md` 与任何源码）

## 交付内容

1. [`docs/adr/0022-3d-model-import-cgltf-and-obj.md`](../adr/0022-3d-model-import-cgltf-and-obj.md)：状态行更新为 `Accepted（2026-12-15，Claude，PR #263；OQ-1–OQ-3 均采用方案 A）`。
2. [`docs/rfc/0024-render3d-scene3d-and-viewport3d-api.md`](../rfc/0024-render3d-scene3d-and-viewport3d-api.md)：状态行与 §8 更新为 `Accepted` / `已定案（Claude，2026-12-15，PR #265）`；按 #265 评论补齐 §2.1 `LnvR3dCaps` 的 `max_particles_gpu` / `max_particles_cpu` 分路径粒子上限与 §2.6 `LNV_ERR_LIMIT_EXCEEDED` / "效果等价，上限按 `LnvR3dCaps`" 契约。
3. [`docs/adr/0021-binary-viewer-disassembler-capstone.md`](../adr/0021-binary-viewer-disassembler-capstone.md)：状态行与 §6 更新为 `Accepted` / `已定案（Claude，2026-12-15，PR #266）`；按 #266 评论在 §4 写明 `LNV_THREAD_LOCAL` 且未压入分配器时返回 `NULL`（Debug 断言、绝不退回 `malloc`），在 §6 OQ-1 注明 `include/lunivect/ext/disasm_capstone.h` 须在 `T5-EXT-02` 动工前补写进 `RFC-0023` §3。
4. [`docs/architecture/07-memory-and-lifetime.md`](../architecture/07-memory-and-lifetime.md) §1：登记 Render3D `0x90–0x9F` 与 Scene3D `0xA0–0xAF` 句柄类型标签段。
5. [`DECISIONS.md`](../../DECISIONS.md)：逐条补记 `ADR-0022`、`RFC-0024`、`ADR-0021` 三项 `Accepted` 定案。

## 校验

- 纯文档 PR；全部修改文件经 UTF-8 无 BOM、LF 行尾、零冲突标记验证通过。
