# Lunivect 临时审查交接 · 2026-12-20

截至 12:44（UTC+9），GitHub 与本地 main 同为 `714af5282b450a7c3c49f919854bdf8b704e39ec`，最后合入 #317。负责人已通知 Claude 恢复接手。GPT/Codex 完成本轮复审后停止，未派发下一轮。

## 先处理的 PR

| PR | 审查时的 head | 结论和下一步 |
| --- | --- | --- |
| [#318 浮动布局恢复](https://github.com/cux-rn/lunivect/pull/318#issuecomment-7879918841) | `5c0df5b0a` | blocked（18 项检查成功，仍需修改）。已修整批预留、候选根复核、超宽尺寸与事件序号。提交失败分支在旧树替换后仍会跳过单项，必须保证全批成功或完整回滚。不同 DPI 下不能用刚创建窗口所在屏的比例还原另一块屏的坐标。见 KI-403。 |
| [#319 多格式剪贴板](https://github.com/cux-rn/lunivect/pull/319#issuecomment-7879923856) | `acc4e7728` | blocked（18 项检查成功，仍需修改）。优先防止退出清空他人剪贴板，处理 Cocoa 单项文本回退、Host 回调重入销毁、Windows 自定义 MIME 的真实互通。仅用隔离环境或合成数据。见 KI-404。 |
| [#312 外部 Locale 分支](https://github.com/cux-rn/lunivect/pull/312) | `de47f134b` | in progress。外部 fork、Draft、与 main 冲突，检查列表为空。最初只有任务登记，当前已有 locale.c、头文件、测试与 fuzz。未审、未批准 CI、未打标。请避免 Neon 重复实现该切片。 |

#318、#319 均无合并标签。上述两条最新 PR 审查评论尚未通过 CLI 转给 Neon。请先让他读评论再修，不要重发上一轮任务。审查依据是源码、仓库契约及 GitHub CI；本轮审查者没有在本机复现 #318 的跨屏场景，也未操作真实系统剪贴板。失败路径和互通风险需要回归测试核实。

## 14 个已合入的 PR

| 范围 | PR 与 main 合并提交 | 可依赖的内容 |
| --- | --- | --- |
| 架构 | #303 `9677b3d10`、#304 `65a98d01c`、#308 `74530fc80` | RFC-0023 Rev4、RFC-0027、RFC-0026 已 Accepted。#308 标题仍有 Draft，正文和 DECISIONS.md 已定案。 |
| DockSpace | #305 `9344c9f7f`、#307 `6d015925a`、#309 `3ce5be35e`、#311 `6795d0ff6`、#315 `584f6eed9` | 内部 JSON、布局树与生命周期、停靠布局 JSON 及 fuzz、单 UI 多视口、App 原生浮窗和独立交换链、公开浮动/回停入口与关窗回停。#309 含工作流修改，由审查者在全绿后锁定 head 手动合并。 |
| 默认主题与专业控件 | #306 `dff75bb0d`、#310 `c1dee64f9`、#313 `454a987aa`、#317 `714af5282` | KI-400 矢量图标、Dark/Light/高对比度和交互态、Gallery Pro Widgets 与真实排序、RTL、100/125/150/200% Golden 与键盘交互。#317 首次 macOS conformance 超时，同一提交仅重跑失败作业后通过，原因未查明，见 KI-402。 |
| 桌面平台 | #314 `770bb8b80`、#316 `577ff74a1` | 多窗口元数据、约束和混合 DPI 坐标换算、跨窗 IME 会话过滤、Host 重入和焦点恢复。 |

## 仍需推进

- 负责人已定 **macOS 原生全局 NSMenu 纳入 1.0**，RFC-0026 OQ-1=B。架构审定 OQ-2/3/4=A（Platform 不新增 Image 依赖、载荷有界深拷贝、Inspect 1.0 仅进程内）。菜单接口设计已合入，原生实现和真机验收尚未完成。
- T5-UI-07 仍为 in progress。#318 未合入，当前 main 不保证重建浮动窗。后续补真实指针撕裂、跨窗停靠引导与拖回、次级 HWND UIA。主窗和次级视口仍共用单个 LnvUi。不把程序调用浮动和关闭回停等同于完成鼠标拖拽。
- T5-PLAT-01 仍为 in progress。接着处理 #319、图片 BMP 便捷接口与 fuzz、系统拖放、托盘、偏好、Locale 集成和 NSMenu。T5-DEV-01 Inspect 与 T7-GPU-01 GLES3 后端在任务表仍为 not started。
- TR-VAL-01 单列多屏混合缩放实机拖拽、中日韩真实 IME、辅助技术和 macOS 菜单体验。CI 和模拟输入不能替代这些证据。
- 建议后续另开汇总 PR。根 HANDOFF.md 最新汇总为 12 月 16 日，PROJECT_STATUS.md 为 12 月 15 日。TASKS.md 第 224、229、230 行未完全反映 #315、#316、#317，核实后同步任务书、功能矩阵与独立交接。按 AGENTS.md 在汇总 PR 运行 python tools/known_issues.py render，勿手改快照。
