# Gemini 审查核实记录：Text 模块、教程与示例（2026-12-14，`T5-QA-01`）

> 范围：`src/text`、`include/lunivect/text.h`、`docs/guides/`、`examples/`、`SKILL.md`、`llms*.txt`（报告 `09`、`27`、`28`、`29` 中落在这些文件里的条目）。
> 规则：
> - Gemini 的原始报告不入库，这里只记核实结论；
> - 结论只用 `确认` / `误报` / `已知 KI` / `重复`；级别以核实后为准；
> - 证据行号以核实时的 `main`（`55c3e069`）为准；
> - 代码问题先写出修复前失败的测试，再修复；中危及以上的代码问题登记 `KI-110` 至 `KI-117`。
>
> 环境：Linux x86_64，clang，`linux-clang-asan` 预设（ASan + UBSan，`halt_on_error=1`）；GPU 测试用 lavapipe。未在 Windows、macOS、Android 上测试。

## 结论汇总

| 组 | 条目 | 确认 | 误报 | 已知 KI | 重复 |
|---|---|---|---|---|---|
| Text（`09`、`27`、`28`） | 11 | 11 | 0 | 0 | 0（`28#13`、`28#24` 与 `09#2`、`09#5` 合并核实） |
| 教程与示例（`29`） | 16 | 16 | 0 | 0 | 0 |

- Text：8 条已在 PR `#229` 修复，2 条中危（`09#7` `KI-115`、`09#8` `KI-116`）与 `09#3` 的 COLRv1 仿射求逆有限性保护已由 Neon 在 `neon/T5-QA-01-text-perf` 修复；剩余 1 条 Linux 专用中危 `27#6`（`KI-117`）仍为 `not started`。
- 教程与示例：16 条全部修正（文档与示例 PR，即本文件所在的 PR）。

## 1. Text 模块（代码 PR `#229`）

| 编号 | 来源报告 | 结论 | 核实后级别 | 证据（`文件:行号`） | 处理方式 |
|---|---|---|---|---|---|
| `09#1` | 09 | 确认 | 中（需要应用传入极大的配置值，不是不可信输入） | `src/text/text_engine.c:687`：`while (bcap < max_entries * 2u && bcap < (1u << 24))`，`fallback_cache_entries` 没有上限；大于 2^31 时 `*2` 回绕，大于 2^23 时桶数被封顶后少于节点数，开放寻址表填满后 `src/text/font_match.c` 的查找与插入持 `engine->lock` 无限探测 | 修复：超过 `LNV_TEXT_MAX_FALLBACK_CACHE_ENTRIES`（1048576，`src/text/text_internal.h`）返回 `LNV_ERR_INVALID_ARGUMENT`，桶数始终不少于节点数的 2 倍；`text.h` 只改注释写明上限。测试 `text.fallback_cache_entries_bounds`（修复前返回 `LNV_OK`，随后跟踪分配器报释放尺寸不符）。`KI-110` |
| `09#2` / `28#13` | 09、28 | 确认 | 中（只在 OOM 时发生，但按错误尺寸释放会破坏依赖尺寸的宿主分配器） | `src/text/text_engine.c:694-702`：先写 `e->fb_nodes`、`e->fb_buckets`，两次分配都成功后才写 `fb_node_cap`/`fb_bucket_cap`；只成功一个时销毁按尺寸 0 释放 | 修复：分配到局部变量，部分成功时由初始化函数自己释放，成功后指针与容量一起写入。测试 `text.engine_create_oom_sweep`（`LnvTrackingAllocator.fail_after` 遍历引擎创建的每一次分配；修复前 panic "free size/alignment does not match"）。`KI-111` |
| `09#3` | 09 | 确认 | 中（不可信字体输入触发 UB；实际表现是静默返回空位图，没有越界写） | `src/text/color_glyph.c:1808-1811`：没有 ClipBox 时，`(int32_t)floorf(bb.min_x)` 等直接转换 paint 图变换后的包围盒，嵌套 `PaintTransform`/`PaintScale` 让坐标溢出为 Inf/NaN；ClipBox 路径 `:1778-1794`（转换在 `:1791-1794`）同样未检查；`:143-156` `cg_affine_invert` 未拦截非有限 `det`/`inv_det` 或窄化到 `float` 后溢出的结果 | 修复（PR `#229` + `neon/T5-QA-01-text-perf`）：包围盒预扫描中任何非有限或超出 ±2^24 px 的点返回 `LNV_ERR_LIMIT_EXCEEDED`，ClipBox 边界转换前做同样检查；`cg_affine_invert` 拒绝非有限 `det`/`inv_det` 及输出分量。测试 `text.color_colrv1_unbounded_bbox`、`text.color_colrv1_affine_invert_nonfinite`；fuzz 种子 `tests/fuzz/corpus/font/colrv1_unbounded_bbox_no_clip.ttf`。`KI-112` |
| `09#4` | 09 | 确认 | 中 | `src/text/text_engine.c:709-742`：清除集合的回退缓存节点时只置 `occupied = false`（`:717`），节点不在 LRU 链表上也不回到空闲位置；`src/text/font_match.c:563` 只在 `fb_node_used < fb_node_cap` 时取新节点，否则淘汰 LRU 尾部，清除过的节点永远不再使用 | 修复：清除的节点从 LRU 链表摘下（其余节点保持顺序）并挂入空闲链表 `fb_free_head`，`fb_cache_put` 优先复用。测试 `text.fallback_cache_purge_reuses_slots`（容量 16，清除后修复前只剩 1 项可用）。`KI-113` |
| `09#5` / `28#24` | 09、28 | 确认 | 低（只在分配失败后泄漏） | `src/text/layout.c:1938-1941` 分配 4 个字形数组，`total_glyphs` 到 `:1951` 才写；任一分配失败时销毁函数按 `total_glyphs == 0` 跳过释放 | 修复：分配前先写 `total_glyphs`。测试 `text.layout_create_oom_sweep`（修复前 LSan 报 5 块泄漏，`live_bytes` 1560）。未登记 KI（低危） |
| `09#6` | 09 | 确认 | 中（调用方传入的样式值触发 UB） | `src/text/text_engine.c:570-572`：`if (w < 1.0f)`、`if (w > 1000.0f)` 对 NaN 都不成立，`(uint16_t)(w + 0.5f)` 对 NaN 是 UB；`src/text/layout.c:889-892` 只检查 `variations` 非空，不检查值；`src/text/font_match.c:78`：`(uint32_t)(d * 10.0f + 0.5f)` 对极大的有限 `font.stretch`（`layout.c:881` 只拒绝 NaN/Inf 和负数）溢出 | 修复：`lnv_text_layout_create` 对 NaN/Inf 变体值返回 `LNV_ERR_INVALID_ARGUMENT`；字重钳制写成 `!(w >= 1.0f)`；宽度距离先饱和到 100000 再转换。测试 `text.layout_font_query_float_ranges`（修复前 UBSan `text_engine.c:572` "nan is outside the range of representable values of type 'unsigned short'"）。`KI-114` |
| `09#7` | 09 | 确认 | 中 | `src/text/layout.c:1658-1666`：每一行都从段落最后一个 cluster 向前扫描去掉行尾空格；`:1718-1725`：每个 SheenBidi 行内 run 都遍历段落全部 item run；`:796-801`：每个 `.notdef` 字形在 run 内线性查找。计时（ASan Debug，每个单词一行，临时探针，未提交）：4000/8000/16000/32000 字节 0.068/0.213/0.827/3.772 s，每翻倍约 4 倍 | 修复（Neon，`neon/T5-QA-01-text-perf`）：5 处查找改为二分定位（`byte_starts`、`clusters`、`items`）。确定性计数回归测试 `text.layout_linear_complexity`（修复前 3 项失败，修复后通过）。`KI-115`（fixed） |
| `09#8` | 09 | 确认 | 中 | `src/text/caret.c:184`：`ct_build_line_boxes` 对行内每个 cluster 调用 `lnv_text_next_grapheme`；`src/text/boundaries.c:49,67`：每次调用都 `malloc(len)` 并对整段文本 `set_graphemebreaks_utf8`，且用系统 `malloc` 而不是上下文分配器。计时（ASan Debug，单行文本，一次 `lnv_text_layout_hit_test`）：4000/8000/16000/32000 字节 3.158/13.991/62.896/243.870 s | 修复（Neon，`neon/T5-QA-01-text-perf`）：`ct_build_line_boxes` 每行仅算一次字素边界并二分定位该行 run；`ct_snap_offset` 按所属行单遍扫描；`lnv_text_layout_move` 按词移动仅算一次词边界（注：`caret.c:782-797` 目前仍对整段求词边界，后续可缩小到当前行及相邻行）；`caret.c` 全路径改走 `layout->alloc`（经 `lnv_text_boundary_step_alloc_`）。确定性计数 + 跟踪分配器回归测试 `text.caret_linear_boundaries_and_alloc`（修复前 5 项失败，修复后通过）。`KI-116`（fixed） |
| `27#6` | 27 | 确认 | 中 | `src/text/platform_linux.c:221-259`（`lnv_text_plat_match_family_`）与 `:276-307`（`lnv_text_plat_fallback_cluster_`）持 `plat->lock` 调用 `fc_load_matched`（`:253`、`:301`），后者在 `:128` 用 `lnv_text_blob_from_file_` 读入整个字体文件；违反 `docs/architecture/08-threading.md` §4 第 2 条 | 修复（Neon，`neon/T5-QA-01-text-followup`，`implemented (untested on Linux locally)`）：拆分为锁内 `fc_prepare_match_locked_` 与锁外 `fc_finish_load_unlocked_`（解锁读文件，再短锁二次查缓存去重、解锁释放多余 blob）；新增测试钩子与并发握手回归测试 `text.plat_linux_io_outside_lock`（待 Linux CI ASan/TSan 验证）。`KI-117` |
| `09#9` | 09 | 确认（现象与报告不同） | 低 | `src/text/raster.c:490`：`load_size = size > 1024.0f ? 1024.0f : size;` 没有下限。实测不返回 `LNV_ERR_INVALID_DATA`：FreeType 把小于 1 px 的字号钳到 1 px，轮廓按 1 px 返回，缩放比例 `size / load_size` 却按原字号算，结果偏大（0.25 px 时 `min_y` 为 -0.703，应为 -0.175） | 修复：按 1 px 加载再缩放。测试 `text.glyph_outline_sub_pixel_size` |
| `09#10` | 09 | 确认 | 低 | `src/text/text_engine.c:1019-1022`：`lnv_font_collection_create` 在非属主线程返回 `LNV_ERR_PRECONDITION`；其余接口与 `docs/api/01-c-api-conventions.md` 用 `LNV_ERR_WRONG_THREAD`；`include/lunivect/text.h` 的 `@return` 没有列出 | 修复：返回 `LNV_ERR_WRONG_THREAD`，`text.h` 只改 `@return` 注释，`docs/api/reference/text.md` 重新生成。测试 `text.collection_create_wrong_thread`（修复前返回 -8） |

## 2. 教程与示例（文档与示例 PR）

| 编号 | 来源报告 | 结论 | 核实后级别 | 证据（`文件:行号`） | 处理方式 |
|---|---|---|---|---|---|
| `29#1` | 29 | 确认 | 中（核心教程的示例不能用，但工具会立即报错） | `docs/guides/04-layout-workflow.md:10-28`：`return Window { width = 100%, ... }`、`handler("on_inc")`、`bind(...)` 调用式，均不是 `specs/layout.ebnf` 的 v1 文法；`layoutc check` 报 `LNVL1005 unexpected character (0x25)` 与 `LNVL2001 expected '{' to begin root layout node`。同节要点里的 `Component { props = ... }`、`Repeat { as = ..., index = ... }` 也不存在（`src/layout/sema/lnvl_sema.c:1751-1778` 的 `Repeat` 只接受 `items`、`key`） | 重写为 `layoutc fmt` 格式化后的 v1 文档，`layoutc check` 与 `layoutc fmt --check` 都通过；要点改为真实的 `Repeat`/`Component`/`Theme`/`bind` 写法 |
| `29#2` | 29 | 确认 | 中 | `docs/guides/06-embedding.md:53-55`：先 `lnv_gpu_vulkan_set_command_buffer` 再 `lnv_gpu_begin_frame`，而 `include/lunivect/gpu_vulkan.h:55-63`、`gpu_metal.h:46-55` 要求在 `begin_frame` 之后调用，否则 `LNV_ERR_PRECONDITION`；没有提到 `lnv_gpu_frame_completed`，`include/lunivect/gpu.h:256-262` 规定不报告时 `begin_frame` 返回 `LNV_ERR_BUSY` | 6.3 节按头文件重写：`begin_frame` → 绑定命令缓冲 → 录制 → `end_frame`（失败也要关闭帧）→ 宿主提交 → Vulkan/Metal 报告 `lnv_gpu_frame_completed`，D3D11 不需要 |
| `29#3` | 29 | 确认 | 中 | `docs/guides/04-layout-workflow.md:63`：`lnv_layout_load_uri(ctx, "res://hello.lnvl", &ld, ...)` 而 `ld.fs` 仍是默认的 NULL；`include/lunivect/layout.h:147` 要求 `desc->fs` 非空。实测原写法返回 `LNV_ERR_INVALID_ARGUMENT` | 片段改为用 `LnvDirFileSystem` 把 `res://` 映射到 `ui/`，逐个检查结果、打印错误与诊断、按顺序释放。片段在本地实际运行通过（加载、实例化、绑定的标题为 "Lunivect Demo"，`lnv_context_live_objects` 为 0） |
| `29#4` | 29 | 确认 | 中（照做时剪贴板、光标、IME 静默不可用） | `docs/guides/06-embedding.md:22-46`：用 `LnvPlatformHostServices` 桥接 UI；UI 实际读取的是 `LnvUiHostServices`（`include/lunivect/ui.h:89-98`，经 `LnvUiDesc.host`，`ui.h:750`）；`LnvPlatformHostServices` 只给 Platform 的 host 后端（`include/lunivect/platform.h:33-50`）；`examples/embed-ui/main.c:104-113` 用的也是 `LnvUiHostServices` | 6.2 节改为 `LnvUiHostServices` + `LnvUiDesc.host`（片段通过 C17 与 C++17 编译检查），说明 `LnvPlatformHostServices` 的用途；`docs/guides/README.md:15` 同步 |
| `29#5` | 29 | 确认 | 低 | `docs/guides/03-ui-and-themes.md:3,18-21`、`docs/guides/README.md:12`：写 20 种控件，并把 `Window`、`Panel`、`SplitView`、`TabView` 归入布局组；`src/ui/ui_layout.c:1674-1722` 注册 29 种：布局 7、基础 14、扩展 8（含 `VideoView`） | 改为 29 种并按实现分组 |
| `29#6` | 29 | 确认 | 中 | `docs/guides/06-embedding.md:59-61`：恢复步骤缺少头文件要求的前置条件：没有打开的帧（`gpu.h:236-243`）、导入纹理先销毁（`gpu_d3d11.h:47-57`、`gpu_metal.h:57-66`）、恢复后重新导入；Vulkan 没有恢复函数 | 6.4 节按头文件列出 5 步，说明 Vulkan 只能销毁后重新导入 |
| `29#7` | 29 | 确认 | 低 | `docs/guides/01-getting-started.md:73`：`d3d11.c`、`vulkan.c` 等；`tools/amalgamate/amalgamate.py:76-90,312-320` 生成的是 `lunivect_gpu_<name>.c`、`lunivect_platform_sdl3.c`、`lunivect_text_win.cpp`、`lunivect_app_a11y_win32.cpp` | 改为实际文件名，并提到同级的 `lunivect_gpu_<name>.h` |
| `29#8` | 29 | 确认 | 低 | `docs/guides/README.md:14`：`SHARED`/`EXCLUSIVE` 模式；`include/lunivect/audio.h:69-72` 只有 `BITPERFECT`、`STANDARD`、`LOW_LATENCY`、`CREATIVE` | 改为实际的 4 个模式 |
| `29#9` | 29 | 确认 | 低（示例程序；失败后进程随即退出，LSan 未报告泄漏） | `examples/layout-demo/main.c:96-141,148,157,160-179`：失败直接 `return`，跳过销毁；`lnv_store_set`、`lnv_node_focus`、`lnv_node_set_string`、`lnv_ui_dispatch`、帧调用的结果被忽略；加载失败只打印诊断条数，不打印 `lnv_context_last_error` 和诊断内容 | 按 `docs/api/01-c-api-conventions.md` 改为 `r` + `goto fail` + 单一清理路径，打印步骤、`lnv_result_name`、`lnv_context_last_error` 和每条诊断；`example.layout_demo` 通过，坏的 `--res-dir` 打印出 `LNVL5003` 诊断且无泄漏 |
| `29#10` | 29 | 确认 | 低（示例程序） | `examples/hello-ui/main.c:131-197`：`&&` 串联 9 个 `lnv_node_create`，任何一个失败都跳过建树且 `r` 仍为 `LNV_OK`，程序显示空窗口；`make_chrome_button`（`:38-60`）和全部属性、追加、绑定调用的结果被丢弃；结尾失败不打印 | 建树拆成返回首个错误的辅助函数，`main` 改为 `goto fail` 写法并打印失败步骤。在 Xvfb 下 `hello-ui --frames 10` 退出码 0（该测试在 CI 里属于 conformance，只在非 sanitizer 构建中运行；ASan 构建里报告的泄漏全部来自 SDL/X11/dbus） |
| `29#11` | 29 | 确认 | 低 | `docs/guides/05-audio-and-clocks.md:23`：属主线程写 PCM，而同文件片段注释与 `include/lunivect/audio.h:457-477`（`@thread feeder-thread`）、`docs/rfc/0012-audio-api.md:79` 说的是每条流唯一的供流线程；`:39-48` 使用只有编译检查才定义的 `TRY` 宏 | 5.2 节按 RFC-0012 写明三种线程角色；片段改为显式检查并给出关闭顺序 |
| `29#12` | 29 | 确认 | 低 | `examples/embed-d3d11/main.c:236-258`、`examples/embed-vulkan/main.c:342-366`：`lnv_gpu_begin_frame` 之后任一步失败直接 `return false`，帧一直打开，之后的 `begin_frame` 都返回 `LNV_ERR_PRECONDITION` | 失败时先打印步骤与错误，再调用 `lnv_gpu_end_frame`（`src/gpu/common/device.c:927-970` 总会关闭帧）。`example.embed_vulkan` 通过；D3D11 示例只能在 Windows 构建，这里把它的 `lnv_draw` 单独用 clang 与 gcc（`-Wall -Wextra -Werror`）编译检查，整个文件交给 Windows CI |
| `29#13` | 29 | 确认 | 低 | `examples/embed-ui/main.c:92-196`：除 GPU 设备外的失败都不打印，属性、事件、`lnv_ui_push_event` 结果被丢弃 | 记录每一步的名字，检查全部结果，失败时打印步骤、`lnv_result_name` 与 `lnv_context_last_error`；`example.embed_ui` 通过 |
| `29#14` | 29 | 确认 | 低 | `docs/guides/06-embedding.md:12,14`：说这些头文件不带系统私有头；`include/lunivect/gpu_vulkan.h:16` 包含 `<vulkan/vulkan_core.h>` | 6.1 节逐个说明三个头文件的依赖 |
| `29#15` | 29 | 确认 | 低 | `docs/guides/01-getting-started.md:39-59`：安装到 `dist/` 后直接 `find_package(Lunivect)`，没说怎样让 CMake 找到非系统前缀；`tools/checks/check_install_smoke.py:75` 自己用的是 `-DCMAKE_PREFIX_PATH` | 补充 `CMAKE_PREFIX_PATH` 示例和 `Lunivect_DIR` 备选 |
| `29#16` | 29 | 确认 | 低 | `SKILL.md:138`：绑定函数白名单缺 `time`，另外列了不存在的 `abs`；`src/layout/sema/lnvl_bind.c:712-727` 的 `K_BUILTINS` 共 14 个；`layoutc check` 对 `abs` 报 `LNVL4002 unknown binding function 'abs'` | `SKILL.md` 是生成文件：改生成源 `tools/metagen/skill_rules.md:138`，用 `tools/metagen/metagen.py --out .` 重新生成（`llms.txt`、`llms-full.txt` 不含这段，无变化）。没有改生成器代码 |

## 3. 交给架构师的事项（已收尾）

1. `include/lunivect/ui.h:1066-1071` 的 `LNV_WIDGETS_*` 与 `lnv_ui_register_builtin_widgets` 注释已按 `src/ui/ui_layout.c:1683-1724` 实际注册表更新（布局 7、基础 14、扩展 8），并已重新生成 `docs/api/reference/ui.md`（`neon/T5-QA-01-text-docs-wrapup`）。
2. `src/layout/runtime/layout_doc.c` 的 `lnv_layout_load_uri` 已在参数非法（含 `desc->fs == NULL`）、不安全 `res://` URI 及文件读取失败（含 `LNV_ERR_NOT_FOUND`）路径调用 `lnv_context_fail` 填充 `lnv_context_last_error`；同步补齐 `lnv_layout_diag_get` 失败路径清零 `*out_diag`（`28#36`）；新增回归测试 `layout.runtime.qa_load_uri_sets_last_error_and_diag_get_zeros`（`neon/T5-QA-01-text-docs-wrapup`）。
3. `tools/docs/extract_guide_examples.py` 的 `PREAMBLE` 已将 `my_host_set_cursor`、`my_host_set_text_input` 更新为 `LnvUiHostServices` 签名并补充 `my_host_open_url`、`my_host_request_frame`；`docs/guides/06-embedding.md` §6.2 已补全全部 6 个 `LnvUiHostServices` 回调赋值并通过 `lnv_guide_examples_c`（C17）与 `lnv_guide_examples_cpp`（C++17）编译检查（`neon/T5-QA-01-text-docs-wrapup`）。
4. 公共头文件没有改签名或结构体；`include/lunivect/text.h`（PR `#229`）与 `include/lunivect/ui.h`（本 PR）仅改注释。
5. `KI-115`、`KI-116`、`KI-117` 已全部在 PR `#247`、`#251` 中修复并合入 `main`。
