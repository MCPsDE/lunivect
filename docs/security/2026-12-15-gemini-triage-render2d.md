# Gemini 代码审查核实记录：`src/render2d` 与 `include/lunivect/render2d*.h`（T5-QA-01）

- 日期：2026-12-15
- 范围：`src/render2d/**`、`include/lunivect/render2d*.h`（覆盖 `08-render2d.md` #1–#5 及 `28-audit-error-paths.md` #10、#21、#22、#33）。
- 结论只用四种：确认 / 误报 / 已知 KI / 重复；级别以核实后为准。
- 每条确认项均在修复前通过 `render2d.d3d11.qa_audit_regressions` 验证复现（其中 `08#4` 在未修复代码上立即触发 tracking allocator 释放尺寸不符 panic），修复后在 Windows x64 `win-msvc-asan` 下全量通过；未在 Linux/macOS 上本地测试，交由 CI 验证。

## 核实结果

| 编号 | 来源报告 | 结论 | 核实后级别 | 证据（`文件:行号`） | 处理方式 |
|---|---|---|---|---|---|
| R-01 | `08#1` | 确认 | 高 | `src/render2d/render2d.c:1560-1562`：丢弃空路径裁剪 pass 后 `r->items[]` 保留该非活跃 pass 的路径项，但快速路径仅检查 `active_pass_count <= 1u`，导致 `path_dst == NULL` 时 `memcpy` 崩溃或越界写 | 修复：收紧条件为 `active_pass_count <= 1u && r->passes[0].item_count == r->item_count`。测试 `render2d.<backend>.qa_audit_regressions`（2a）；`KI-144` |
| R-02 | `28#10` | 确认 | 高 | `src/render2d/atlas.c:114-135`：`r2d_page_try_alloc` 在 `free_count == free_cap` 且 `s1` 扩容 OOM 时未回退 `s0`，`(void)r2d_page_push_free(r, p, chosen)` 在持续 OOM 下丢空间、瞬态 OOM 下令 `s0` 与 `chosen` 重叠 | 修复：保存 `saved_free_count`，失败时无分配回退 `p->free_count` 并把 `chosen` 与原末项原地恢复。测试 `render2d.<backend>.qa_audit_regressions`（2e）；`KI-145` |
| R-03 | `08#2` | 确认 | 中 | `src/render2d/atlas.c:1258-1261`：`r->canvas_open` 为真时销毁专用纹理图像立即调用 `lnv_gpu_texture_destroy`，导致 `lnv_render2d_end` 绑定失效句柄失败 | 修复：新增 `pending_dedicated_destroys`，`canvas_open` 时延迟入队，于 `lnv_render2d_end` 提交/中止后及 `lnv_render2d_destroy` 统一释放。测试 `render2d.<backend>.qa_audit_regressions`（2b）；`KI-146` |
| R-04 | `08#3`、`28#22` | 确认 | 中 | `src/render2d/render2d.c:1301-1305`：在 `lnv_r2d_atlas_on_recovery_` 之前提前写入 `r->device_gen = gen`，恢复 OOM 后下一次 `begin` 永久跳过恢复 | 修复：将 `r->device_gen = gen;` 移至 `lnv_r2d_atlas_on_recovery_` 返回 `LNV_OK` 之后。测试 `render2d.<backend>.qa_audit_regressions`（2d）；`KI-147` |
| R-05 | `08#4`、`28#21` | 确认 | 中 | `src/render2d/render2d.c:1045-1052`：`r->grad_hash_cap = hcap;` 晚于 `grad_hash_slots`/`ramp_pixels` 判空清理，部分 OOM 时按尺寸 `0` 释放触发 tracking allocator panic | 修复：在分配前立即设置 `r->grad_hash_cap = hcap;`。测试 `render2d.<backend>.qa_audit_regressions`（1）；`KI-148` |
| R-06 | `08#5` | 确认 | 中 | `src/render2d/canvas.c:398-401,492-495,1561` 与 `src/render2d/glyph.c:516,735,785`：超大有限浮点直接强转 `int64_t`/`uint32_t`，UBSan `float-cast-overflow` 且 x86-64 与 ARM64 行为相反 | 修复：裁剪盒先在浮点域钳制到 `[0, pass_w/h]`；线宽 `>= 2^24` 跳过 `uint32_t` 强转；字形 `r2d_glyph_size_q4_` 与 `q4d` 加范围守卫。测试 `render2d.<backend>.qa_audit_regressions`（2c）；`KI-149` |
| R-07 | `28#33` | 确认 | 低 | `src/render2d/atlas.c:1271-1281`：销毁在途图集图像时 `r2d_enqueue_free` OOM 被忽略，页 `live_allocs` 永不归零 | 修复：满时先 `lnv_r2d_atlas_reclaim_retired_`；若仍 OOM 则在页上记录 `orphaned_allocs`/`orphaned_frame`，帧完成后自动整页重置。测试 `render2d.<backend>.qa_audit_regressions`（2f）；低危未登记 KI |
