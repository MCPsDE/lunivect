# Security 02 · 不可信输入解析器自审清单与 Fuzz 盘点（T4S-SEC-01）

> 日期：2026-12-13 · 任务：`T4S-SEC-01`（第 1 部分：系统性自审 + osu! 路径加固 + 第三方 Sanitizer 豁免复核）
> 依据：`docs/security/01-threat-model.md`、`docs/tasks/phase4s-taskbook.md`（§5.3）、`AGENTS.md`（§2、§4）
> 说明：本文供内部 1.0 稳定化与第三方安全审计团队（`T4S-SEC-02`）作为审计输入。所有条目均对照仓库当前源码逐项实核；尚未执行的 27 目标长时间 fuzz 活动将在 `T4S-SEC-01` 第 2 部分补齐实测数据，此处不填估算或占位数据。

---

## 1. 全局代码卫生核查（实核源码）

对全仓 22 个不可信输入解析器实现文件扫描（`src/core/{fs,pak,text}.c`、`src/image/image.c`、`src/render2d/path.c`、`src/text/{font_match,layout,raster}.c`、`src/ui/widgets/widget_text_field.c`、`src/media/{media_dec_drlibs,media_dec_xiph,media_metadata,media_video_demux,media_subtitle}.c`、`src/layout/{syntax/lnvl_lexer,syntax/lnvl_parser,sema/lnvl_sema,sema/lnvl_sema_values,sema/lnvl_bind,binary/lnvl_binary}.c`、`tools/lnvl-ls/lnvl_json.c`、`apps/rhythm/rhythm_core.c`、`apps/player-demo/osu_importer.c`）：

- **不安全 C 标准库字符串/格式化函数**：`strcpy`、`strcat`、`sprintf`、`vsprintf`、`gets`、`scanf`、`sscanf`、`atoi`、`atol`、`atof` 全部为 **0 处**。
- **Locale 相关浮点解析**：PR `#182`（OQ-7）已在 `Lunivect::Core` 新增 `lnv_parse_f64` / `lnv_format_f64`（C-locale 无关），统一替换全部 6 处 `strtod` 与 1 处 `snprintf("%.14g")`。
- **分配尺寸溢出检查**：核心容器、图片、字形、`.lnvpak`、`.lnvlb` 与 Media 解封装均通过 `lnv_mul_overflow_size` / `lnv_add_overflow_size` 或 `lnv_alloc_array` 计算缓冲尺寸，所有分配检查 `NULL` 并向上返回 `LNV_ERR_OUT_OF_MEMORY`。
- **路径穿越与 Windows 保留设备名**：
  - `src/core/fs.c`（`lnv_path_normalize`）：拒绝绝对路径、驱动器号、`..`、控制字符（`< 0x20` 与 `0x7F`）、非法符号、尾随 `.`/空格，以及 `CON`/`PRN`/`AUX`/`NUL`/`COM0`–`9`/`LPT0`–`9`/`COM¹`–`³`/`LPT¹`–`³`；
  - `apps/player-demo/osu_importer.c`（`lnv_osu_sanitize_rel_path`）：本任务（`T4S-SEC-01`）已与 `src/core/fs.c` 对齐，并补充拒绝 `CONIN$`、`CONOUT$`、`COM0`、`LPT0`、`COM¹`–`³`、`LPT¹`–`³` 及 `0x7F`；
  - **待跟进项（归 `T4S-PLAT-01`）**：① `KI-008` POSIX `LnvDirFileSystem` 符号链接逃逸防护（`openat2(RESOLVE_BENEATH)` / `O_NOFOLLOW`）；② `src/core/fs.c` 的 `lnv_fs_is_device_name_` 同步补入 `CONIN$` / `CONOUT$`。

---

## 2. 不可信输入解析器逐项审计表

| 模块 / 解析器 | 源码文件 | 威胁 ID | 硬上限与边界守卫 | 对应 Fuzz 目标 | 语料种子数（实核） | 审计结论与待办 |
|---|---|---|---|---|---:|---|
| Core UTF-8 解码与校验 | `src/core/text.c` | T1, T13 | 单遍无分配，拒绝过长编码、代理区 `U+D800..U+DFFF` 与 `> U+10FFFF` | `utf8` | 5 | 通过 |
| Core 路径规范化与 `LnvDirFileSystem` | `src/core/fs.c` | T3, T8 | `LNV_PATH_MAX_BYTES`（4096），段级校验，Windows 精确名称核对 | `path` | 6 | Windows 完整；POSIX 符号链接防护归 `T4S-PLAT-01`（`KI-008`）；`CONIN$`/`CONOUT$` 同步补入 `fs.c` |
| Core `.lnvpak` 资源包解析 | `src/core/pak.c` | T8 | `LNV_PAK_MAX_ENTRIES`（100k）、`MAX_MEMORY_BYTES`（256 MiB）、`MAX_FILE_BYTES`（4 GiB）、流式 CRC32C、严格 `path_pool_offset` 与 ASCII 大小写冲突拒绝 | `lnvpak` | 3 | 通过 |
| Image PNG / JPEG 解码（Wuffs） | `src/image/image.c` | T5 | 内存安全 Wuffs 解码器 + 像素尺寸与字节数溢出上限 | `image_png`, `image_jpeg` | 6 / 7 | 通过 |
| Render2D 2D 路径三角化 | `src/render2d/path.c` | T5, T17 | 顶点数/曲线细分上限、非有限坐标拒绝、索引缓冲溢出检查 | `r2d_path` | 6 | 通过 |
| Text 字体解析与彩色字形 | `src/text/font_match.c`, `src/text/raster.c`, `src/text/color_font.c` | T6 | 文件大小上限、COLRv1 绘制树深度/剪裁/停靠点数/位图尺寸上限（`LNV_TEXT_MAX_COLOR_*`） | `font` | 9 | 通过；`lnv_freetype` 保留 `TD-016` 单项 UBSan 豁免（见 §3） |
| Text 排版与断行（HarfBuzz / SheenBidi / libunibreak） | `src/text/layout.c`, `src/text/boundaries.c` | T6, T13 | `LNV_TEXT_MAX_LAYOUT_BYTES`（16 MiB）、run/style 边界校验 | `text_layout` | 4 | 通过；`lnv_sheenbidi` 保留 `TD-015` 宏（见 §3） |
| UI `TextField` 编辑与粘贴 | `src/ui/widgets/widget_text_field.c` | T13 | 非法 UTF-8 清理为 U+FFFD、码点边界截断、撤销栈回滚 | `text_field` | 3 | 通过 |
| Media 音频解码（WAV / FLAC / MP3） | `src/media/media_dec_drlibs.c` | T7 | 帧数/采样率/声道数上限、OOM/短读清理 | `media_wav`, `media_flac`, `media_mp3` | 1 / 1 / 1 | 通过；第 2 部分扩展语料多样性 |
| Media 音频解码（Ogg Opus / Vorbis） | `src/media/media_dec_xiph.c` | T7 | 采样率/声道数/页大小上限、`pre_skip` 裁剪边界 | `media_ogg_opus`, `media_ogg_vorbis` | 1 / 1 | 通过；`lnv_ogg` 保留 `KI-052` 单项 UBSan 豁免（见 §3） |
| Media 元数据（ID3v2 / FLAC / Ogg / MP4） | `src/media/media_metadata.c` | T7 | 标签大小、封面上限（16 MiB）、atom 递归深度上限 | `media_meta_id3`, `media_meta_flac`, `media_meta_ogg`, `media_meta_mp4` | 1 / 1 / 1 / 1 | 通过；`strtod` 已在 PR `#182` 改为 `lnv_parse_f64` |
| Media 视频解封装（IVF / MP4 `av01`） | `src/media/media_video_demux.c` | T7 | 像素上限（8192×4320）、帧大小上限、采样表短读直拒、dav1d 线程数 ≤ 4 | `media_video_container` | 6 | 通过 |
| Media 字幕（SRT / WebVTT） | `src/media/media_subtitle.c` | T7 | 条目数/单条字节/样式 span 上限、UTF-8 清洗 | `media_subtitle` | 2 | 通过 |
| Layout 词法/语法/格式化 | `src/layout/syntax/lnvl_lexer.c`, `lnvl_parser.c`, `lnvl_format.c` | T1 | 递归深度 ≤ 256、文件 ≤ 8 MiB、格式化幂等性验证（`KI-054`/`KI-055` 已修） | `layout_syntax` | 12 | 通过 |
| Layout 语义缓存与增量分析 | `src/layout/sema/lnvl_sema.c`, `lnvl_sema_values.c` | T1 | 差分 fuzz 比对增量 vs 全量诊断逐条一致（PR `#181`） | `layout_sema_inc` | 8 | 通过 |
| Layout 绑定表达式与字节码 VM | `src/layout/sema/lnvl_bind.c` | T2 | 路径 ≤ 16 段 / 256 字节、有界步数/栈深/字符串上限 | `layout_bind` | 10 | 通过 |
| Layout 二进制 `.lnvlb` | `src/layout/binary/lnvl_binary.c` | T4 | 魔数/版本/CRC32C、根节点 `parent_idx`、节点子节点总数、组件 DAG 环检测、`HAS_DEBUG` 一致性 | `layout_binary` | 9 | 通过 |
| LSP JSON-RPC（`lnvl-ls`） | `tools/lnvl-ls/lnvl_json.c`, `lnvl_ls_server.c` | T1, T11 | `Content-Length` 上限、JSON 嵌套深度上限、`int64_t` 精确 id、UTF-8/UTF-16 越界钳位 | `lnvl_lsp` | 4 | 通过 |
| Apps Rhythm 谱面/校准 | `apps/rhythm/rhythm_core.c` | T1, T17 | 谱面 ≤ 1 小时 beat 钳位、严格无符号整数解析、事件上限 | `rhythm_chart` | 5 | 通过 |
| Apps Player Demo osu! 导入器 | `apps/player-demo/osu_importer.c` | T3, T13 | 只读解析、事件/文件大小上限、本 PR 加固全部 Windows 设备名变体与 `0x7F` | `osu_parser` | 4（+1 新增） | 本 PR 完成加固 |

---

## 3. 第三方依赖 Sanitizer 豁免复核（2026-12-13）

逐一对照 `third_party/CMakeLists.txt`、`third_party/MANIFEST.json` 与入库源码实核：

| 登记号 | 依赖与锁定版本 | 豁免配置 | 2026-12-13 实核结论 |
|---|---|---|---|
| `TD-015` | `SheenBidi 3.0.0`（`cfe430e7`） | `SB_CONFIG_DISABLE_SCRATCH_MEMORY` | **维持保留**：3.0.0 仍为上游最新大版本，关闭全局无锁暂存栈以消除 TSan 数据竞争，仅影响内部分配策略、不影响双向分析正确性 |
| `TD-016` | `FreeType 2.15.0`（`VER-2-15-0`） | `-fno-sanitize=pointer-overflow`（仅 `lnv_freetype`） | **维持保留**：实核 `third_party/freetype/src/base/ftgloadr.c:156-160` 仍直接执行 `loader->base.extra_points + base->n_points`（未加 `FT_OFFSET` 守卫）；ASan 与其余 UBSan 检查全部开启；已同步修正 `TECH_DEBT.md` 中的版本号记录 |
| `KI-052` | `libogg 1.3.6`（`be05b13e`） | `-fno-sanitize=pointer-overflow`（仅 `lnv_ogg`） | **维持保留**：1.3.6 仍为上游最新稳定版，`framing.c` 在首次缓冲填充前存在 `NULL + 0` 指针算术；ASan 与其余 UBSan 检查全部开启 |

仓库自有全部 `src/`、`tools/`、`apps/` 与 `tests/` 源码保持 **0 处 Sanitizer 豁免**。

---

## 4. 27 目标长时间 Fuzz 活动状态（G-07）

- **当前 CI 覆盖**：全部 **27 个** libFuzzer 目标（`tests/CMakeLists.txt` `LNV_FUZZ_TARGETS`，含 PR `#181` 新增的 `layout_sema_inc`，由 `check_repo.py` 规则 10 强制与 `.github/workflows/ci.yml` 保持 1:1 同步）已在每个 PR 的 `Fuzz smoke (libFuzzer, 60 s per target)` 作业中以 ASan+UBSan 运行。
- **长时间 Fuzz（每目标 ≥ 1 小时或等效执行次数）**：`not started`（将在 `T4S-SEC-01` 第 2 部分在 Linux/本机 Clang libFuzzer 环境执行并把真实执行次数、覆盖率、新增语料与崩溃清零结果归档至本节与 `reports/`）。
