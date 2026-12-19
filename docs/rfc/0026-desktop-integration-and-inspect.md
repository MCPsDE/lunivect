# RFC-0026：桌面平台集成补齐与运行时检查器（`Lunivect::Inspect`）公共 API

- **状态**：Draft（待审定；本 PR 不修改任何公共头文件，不提前锁定未定案符号）
- **作者**：Neon
- **审查者**：GPT/Codex（代理首席架构师） / Claude
- **日期**：2026-12-19
- **关联任务**：`T5-RFC-02` → `T5-PLAT-01`、`T5-DEV-01`（`docs/tasks/phase5-7-taskbook.md` §2 第 9 项、§4.1、§8 `17-gaps.md` #5/#6/#7/#8/#12/#14/#16/#17）
- **上游规范**：`RFC-0002`（Platform）、`RFC-0003`（App）、`RFC-0011`（UI/Theme）、`RFC-0015`（i18n 与本地化边界）、`RFC-0017`（Win32 UIA）、`RFC-0021`（C ABI 与结构体演进）、`RFC-0023` §2.7.1（多视口、跨视口 IME 与进程内停靠拖放边界）、`docs/architecture/04-modules.md`、`docs/architecture/07-memory-and-lifetime.md`、`docs/architecture/08-threading.md`、`docs/architecture/10-platform.md`、`docs/security/01-threat-model.md`（T12、T13）、`docs/ai/01-ai-native.md`

---

## 1. 动机、范围、模块边界与 ABI 兼容性

### 1.1 目标

补齐 Lunivect 1.0 面向专业桌面应用（IDE / 逆向工具 / 编辑器 / 多面板工作台）的两块基础设施公共 API：

1. **桌面平台集成补齐（`T5-PLAT-01`）**：
   - 多窗口管理元数据（位置读写、最小/最大尺寸约束、窗口图标、置顶、父子/模态/工具窗所有权）、**多显示器混合 DPI 坐标契约**与**跨窗口 IME 协调**；
   - 多格式 MIME 剪贴板（任意 MIME 字节读写、格式查询与列表、图片便捷封装、宿主后端扩展与不可信输入上限）；
   - 对外 OS 级拖放（文件、文本与自定义 MIME 载荷，明确跨同步/异步原生拖拽循环的 **MIME 数据与回调生命周期**，并与 `RFC-0023` §2.7.1 `DockSpace` 进程内拖放严格划界）；
   - 可选系统托盘（封装已入库 SDL3 `SDL_CreateTray` 与声明式托盘菜单）；
   - 系统偏好自动跟随（高对比度、强调色、减少动画）、系统 BCP-47 Locale 与默认文字方向（LTR/RTL）查询及 `LnvApp` 联动；
   - **macOS 原生全局 `NSMenu` 是否提前至 1.0 的方案分析与定案点**（§7 / OQ-1）。
2. **运行时 UI 检查器与调试叠加层（`T5-DEV-01`，`Lunivect::Inspect`）**：
   - 可在编译期完全裁剪（`LNV_ENABLE_INSPECT`）的独立诊断模块 `Lunivect::Inspect`，支持布局盒模型/裁剪/脏区/焦点链/语义高亮叠加层、帧性能与渲染/内存 HUD、只读控件树 JSON 快照导出与自动布局/无障碍 lint，并严格遵守 `docs/security/01-threat-model.md` T12 安全边界。

### 1.2 明确非目标（留 1.x 或其他 RFC）

- **系统原生通知**（Windows Toast / macOS `UNUserNotificationCenter` / Linux `org.freedesktop.Notifications`）：强耦合应用打包身份与权限，按 `17-gaps.md` #7 留 1.x；
- **多窗口独立渲染线程**（`KI-026`）：保持 1.0 单平台/应用线程渲染不变量，留 1.x；
- **IME 重新转换（Reconversion）**：依赖各 OS 私有输入法协议，按 `17-gaps.md` #13 留 1.x；
- **移动端平台能力**（安全区、软键盘高度/输入类型提示、触觉、屏幕方向、移动无障碍）：归 `T7-RFC-01`（`RFC-0025`）；
- **完整 `.ftl`/`.po` 翻译引擎与本地化日期/数字格式化**：沿用 `RFC-0015` OQ-4 与 `17-gaps.md` #14/#15 留 1.x；
- **统一脚手架 CLI（`lunivect new/doctor/inspect`）**：留 1.x（`17-gaps.md` #17），1.0 先交付进程内 C API、叠加层与快照导出（见 OQ-4）。

### 1.3 模块边界与依赖（对齐 `tools/checks/modules.json`）

| 模块 / CMake 目标 | `modules.json` 键 | CMake 开关 | 公共头文件 | 严格依赖边 |
|---|---|---|---|---|
| `Lunivect::Platform` | `platform` | 始终启用 | `include/lunivect/platform.h` | `core`（**不新增** `image` 或其他依赖边） |
| `Lunivect::App` | `app` | 始终启用 | `include/lunivect/app.h` | `platform`, `ui`；可选 `layout` |
| `Lunivect::Inspect` | `inspect`（已在 `modules.json` 登记） | `LNV_ENABLE_INSPECT`（Debug 默认 `ON`，**Release 默认 `OFF`**） | `include/lunivect/inspect.h`（新增） | `ui`（传递 `render2d`/`text`/`animation`/`gpu`/`core`；**绝不依赖 `app` 或 `platform`**） |

- **无新增第三方运行时依赖**：窗口元数据、多格式剪贴板、托盘与 Locale 直接复用已入库 SDL3（`third_party/SDL3` 3.4.22，已开启 `SDL_TRAY`）；对外拖放与系统偏好（高对比度/强调色/减少动画）使用各桌面 OS 既有系统库（Win32 `ole32`/`dwmapi`/`user32`、macOS `AppKit`、Linux X11/Wayland/D-Bus 动态解析），不引入新第三方库。
- **稳定性分级**：本 RFC 新增的全部函数、类型、枚举值、结构体尾部字段与 `include/lunivect/inspect.h` 在 Phase 5 初始一律标注 `@stability experimental`，于 Phase R `TR-ADR-01`（`ADR-0023`）评审晋升 `stable`。

### 1.4 `RFC-0021` ABI 兼容约束（零破坏）

1. **禁止向无 `size` 的稳定结构体追加字段**：
   - 既有 `LnvPlatformCaps`（`platform.h:93`）与 `LnvDisplayInfo`（`platform.h:335`）均为 `@stability stable` 且**不含 `uint32_t size` 字段**；本 RFC **严禁修改两者布局**，改为新增带 `uint32_t size` 首字段的 `LnvPlatformCapsEx` 与 `LnvDisplayInfoEx` 及对应 `*_ex` 查询函数。
2. **仅对带 `size` 结构体尾部追加并保持 `*_SIZE_1_0` 冻结**：
   - `LnvPlatformWindowDesc`、`LnvWindowDesc`、`LnvAppDesc`、`LnvPlatformHostServices` 均以 `uint32_t size` 开头；实现必须通过 `LNV_DESC_HAS` 读取新尾字段，缺省时保持 1.0 原有行为；`LNV_PLATFORM_HOST_SERVICES_SIZE_1_0`（`platform.h:55`）**保持冻结不变**。
3. **数组元素结构体约定（`RFC-0021` §3 第 ③ 类）**：
   - `LnvPlatformIcon`、`LnvClipboardItem`、`LnvTrayMenuItem`、`LnvInspectLintIssue` 均作为数组元素传递，按 `RFC-0021` §3 第 ③ 类**不带 `size` 字段**；`experimental` 期间可修订，在 `TR-ADR-01` 转 `stable` 时冻结布局。所有带 `size` 的描述符/查询结构体均配 `LNV_INLINE *_default()` 辅助函数。
4. **`LnvEvent` 联合体尺寸不变**：
   - 既有 `LnvEvent`（`include/lunivect/core/event.h:205`）受 `LnvPointerEventData`（64 位下 56 字节、对齐 8）决定尺寸；本 RFC 新增的 `LnvDragOutEventData`（24 字节、对齐 8）与 `LnvTrayEventData`（12 字节、对齐 4）均严格小于等于 56 字节且对齐不超过 8，`sizeof(LnvEvent)` 与 `alignof(LnvEvent)` 保持完全不变（由 `test_abi_layout.c` 锁定）。

---

## 2. 多窗口元数据、多显示器混合 DPI 与跨窗口 IME（`T5-PLAT-01`）

### 2.1 扩展能力查询与窗口元数据 API（`include/lunivect/platform.h`）

```c
/* 增量窗口标志位（不改变既有 0x01u..0x20u 值） */
#define LNV_PLATFORM_WINDOW_ALWAYS_ON_TOP 0x40u /* 窗口置顶 */
#define LNV_PLATFORM_WINDOW_MODAL         0x80u /* 相对 parent 的应用模态窗；无 parent 返回 INVALID_ARGUMENT */
#define LNV_PLATFORM_WINDOW_UTILITY       0x100u /* 工具/浮动面板提示（供 DockSpace 浮动窗隐藏任务栏按钮） */

/* LnvPlatformWindowDesc 尾部增量字段（通过 LNV_DESC_HAS 读取，0/NULL 表示未设置） */
/*   LnvPlatformWindow *parent;            // 借用；所属父窗，供模态/工具窗使用 */
/*   int32_t min_width, min_height;        // 客户区最小尺寸（DIP，0 = 不限） */
/*   int32_t max_width, max_height;        // 客户区最大尺寸（DIP，0 = 不限） */

/* LnvWindowDesc（app.h）同步在尾部追加同语义字段：LnvWindow *parent; min/max_width/height。 */

typedef struct LnvPlatformCapsEx {
    uint32_t size;              /* = sizeof(LnvPlatformCapsEx) */
    bool window_position;       /* get/set_position 与 client<->desktop 坐标转换可用（Wayland 为 false） */
    bool window_icon;           /* set_icon 生效 */
    bool window_always_on_top;  /* set_always_on_top 生效 */
    bool window_parent_modal;   /* parent / modal 所有权可用 */
    bool clipboard_mime;        /* 多格式 MIME 剪贴板可用 */
    bool outgoing_dnd;          /* 对外 OS 级拖放可用 */
    bool tray;                  /* 系统托盘可用 */
    bool system_prefs;          /* 高对比度 / 强调色 / 减少动画查询可用 */
    bool system_locale;         /* 系统 Locale 查询可用 */
} LnvPlatformCapsEx;

LNV_INLINE LnvPlatformCapsEx lnv_platform_caps_ex_default(void);
LNV_API LnvResult lnv_platform_caps_ex(const LnvPlatform *platform, LnvPlatformCapsEx *out_caps);

typedef struct LnvPlatformIcon {
    uint32_t width;             /* 像素宽，1..1024 */
    uint32_t height;            /* 像素高，1..1024 */
    const uint8_t *rgba8;       /* 紧致 RGBA8 straight-alpha，长度 width * height * 4 */
} LnvPlatformIcon;

#define LNV_PLATFORM_MAX_ICON_IMAGES 8u
#define LNV_PLATFORM_MAX_ICON_DIM    1024u
#define LNV_PLATFORM_MAX_ICON_BYTES  (16u * 1024u * 1024u)

LNV_API LnvResult lnv_platform_window_get_position(const LnvPlatformWindow *window,
                                                   int32_t *out_x, int32_t *out_y);
LNV_API LnvResult lnv_platform_window_set_position(LnvPlatformWindow *window,
                                                   int32_t x, int32_t y);
LNV_API LnvResult lnv_platform_window_set_min_size(LnvPlatformWindow *window,
                                                   int32_t min_w_dip, int32_t min_h_dip);
LNV_API LnvResult lnv_platform_window_set_max_size(LnvPlatformWindow *window,
                                                   int32_t max_w_dip, int32_t max_h_dip);
LNV_API LnvResult lnv_platform_window_set_icon(LnvPlatformWindow *window,
                                               const LnvPlatformIcon *icons, uint32_t count);
LNV_API LnvResult lnv_platform_window_set_always_on_top(LnvPlatformWindow *window, bool on_top);
LNV_API bool      lnv_platform_window_is_always_on_top(const LnvPlatformWindow *window);
LNV_API LnvResult lnv_platform_window_set_parent(LnvPlatformWindow *window,
                                                 LnvPlatformWindow *parent);
LNV_API LnvResult lnv_platform_window_set_modal(LnvPlatformWindow *window, bool modal);
LNV_API uint32_t  lnv_platform_window_display_id(const LnvPlatformWindow *window);
```

**核心语义与错误规则**：
- **线程与所有权**：全部为 `@thread platform-thread`（`LnvApp` 侧透传或直接使用 `lnv_window_platform(w)`）；所有入参均为借用，图标像素缓冲在调用期间深拷贝。
- **父子/模态生命周期与防环**：
  - `parent == window` 或设置后形成祖先环 → 返回 `LNV_ERR_INVALID_ARGUMENT`；
  - `set_modal(w, true)` 时若 `w` 没有 `parent` → 返回 `LNV_ERR_PRECONDITION`；取消 `parent`（`set_parent(w, NULL)`）前自动解除模态（遵循 `SDL_SetWindowModal(false)` 后再 `SDL_SetWindowParent(NULL)` 的 SDL3 要求）；
  - 若宿主先销毁父窗而仍有子窗存活：`lnv_platform_window_destroy` 在销毁父窗前遍历清理所有子窗的 `parent` 指针与模态状态，避免悬空指针（Debug 下记录警告日志）。
- **尺寸约束校验**：`min_w_dip < 0` 或 `min_h_dip < 0` 返回 `LNV_ERR_INVALID_ARGUMENT`；`0` 表示解除该轴约束；若同时设置了非零 `min` 与 `max` 且 `min > max`，返回 `LNV_ERR_INVALID_ARGUMENT` 且不改变旧约束。
- **窗口图标上限**：`count == 0` 且 `icons == NULL` 清除自定义图标恢复默认；否则校验 `count <= 8`，每张图 `1..1024`，用 `lnv_mul_overflow_size` 计算字节数且总字节数 `<= 16 MiB`；在 SDL3 后端以首张图建 `SDL_Surface` 并用 `SDL_AddSurfaceAlternateImage` 挂接多分辨率变体（HiDPI 任务栏/标题栏自动挑选）；macOS/Wayland 不支持逐窗图标时按 SDL3 行为降级或返回 `LNV_ERR_UNSUPPORTED`（并在 `caps_ex.window_icon` 诚实报告）。
- **Wayland 位置降级**：Wayland 协议禁止客户端读写全局窗口坐标；`get_position` / `set_position` 均明确返回 `LNV_ERR_UNSUPPORTED` 且 `caps_ex.window_position == false`，`DockSpace` 浮动窗与测试必须按 `caps_ex.window_position` 优雅降级，绝不静默返回 `(0, 0)` 伪造成功。

### 2.2 多显示器混合 DPI 坐标契约

现有 `src/platform/backend_sdl3.c:1084` 在非 macOS 平台上直接将 `SDL_GetDisplayBounds` 的原点 `b.x / scale`、`b.y / scale` 除以各自显示器的 `scale`。在**混合 DPI 多屏**配置下（例如主屏 1920×1080 @ 100% 位于 `[0, 1920)`，副屏 3840×2160 @ 200% 位于 `[1920, 5760)`），把副屏原点 `1920` 除以副屏自身 `scale = 2.0` 会得出 `960`，导致两个显示器逻辑矩形在虚拟桌面上**重叠**，进而破坏跨屏浮动窗口定位与跨视口命中测试。

为在不破坏 `LnvDisplayInfo` 既有 ABI 的前提下彻底消除混合 DPI 漂移，本 RFC 明确定义**三套坐标空间**与新查询接口：

| 坐标空间 | 适用接口 | 单位与语义 |
|---|---|---|
| **1. 窗口局部 DIP** | `window_size`、`min/max_size`、指针事件 `x/y`、IME `caret`、`LnvUiViewportMetrics` | 相对**该窗口自身**客户区左上角，按**该窗口独立 `content_scale`** 换算物理像素（`px = round(dip * content_scale)`）。多窗口绝不共享单一全局缩放比。 |
| **2. 物理像素** | `window_pixel_size`、`LnvAppFrame::width/height`、交换链尺寸 | 该窗口后端缓冲的实际光栅像素。 |
| **3. 虚拟桌面坐标（Desktop Coords）** | `window_get/set_position`、`LNV_EVENT_WINDOW_MOVED`、`LnvDisplayInfoEx::desktop_bounds`、`client_to_desktop` / `desktop_to_client` | 操作系统/SDL3 统一虚拟桌面坐标空间（Windows/X11 为虚拟桌面物理像素，macOS 为 Cocoa 全局逻辑点，Wayland 为 `UNSUPPORTED`），**保持各显示器拓扑邻接不重叠**。 |

```c
typedef struct LnvDisplayInfoEx {
    uint32_t size;                    /* = sizeof(LnvDisplayInfoEx) */
    uint32_t id;
    char name[64];
    int32_t desktop_x, desktop_y;     /* 虚拟桌面原点（OS 屏幕坐标，邻接显示器不重叠） */
    int32_t desktop_w, desktop_h;     /* 虚拟桌面宽高（同坐标空间） */
    int32_t usable_x, usable_y;       /* 排除任务栏/Dock 的可用区域原点 */
    int32_t usable_w, usable_h;
    int32_t pixel_w, pixel_h;         /* 物理分辨率像素 */
    float content_scale;              /* 像素 / DIP（1.0, 1.25, 1.5, 2.0 ...） */
    float coord_scale;                /* 虚拟桌面单位 / DIP（Windows/X11 = content_scale；macOS = 1.0） */
    float refresh_rate;               /* Hz；0 = 未知 */
    bool primary;                     /* 是否主显示器 */
} LnvDisplayInfoEx;

LNV_INLINE LnvDisplayInfoEx lnv_display_info_ex_default(void);
LNV_API LnvResult lnv_platform_display_info_ex(LnvPlatform *platform, uint32_t index,
                                               LnvDisplayInfoEx *out_info);

/* 窗口局部 DIP <-> 虚拟桌面坐标的显式转换（消除跨混合 DPI 屏的手动乘除误算；Wayland 返回 UNSUPPORTED） */
LNV_API LnvResult lnv_platform_window_client_to_desktop(const LnvPlatformWindow *window,
                                                        float local_x_dip, float local_y_dip,
                                                        int32_t *out_desktop_x, int32_t *out_desktop_y);
LNV_API LnvResult lnv_platform_window_desktop_to_client(const LnvPlatformWindow *window,
                                                        int32_t desktop_x, int32_t desktop_y,
                                                        float *out_local_x_dip, float *out_local_y_dip);
```

**跨混合 DPI 屏拖拽窗口时的状态机（100% ↔ 150% ↔ 200%）**：
1. 窗口跨越显示器边界导致 OS 变更 DPI 时，Platform 按序投递 `LNV_EVENT_WINDOW_SCALE_CHANGED`（含新 `scale`）与 `LNV_EVENT_WINDOW_RESIZED`（含新 `width/height` DIP 与 `pixel_width/pixel_height`）；
2. `LnvApp` 收到后仅针对**该窗口**：
   - 更新其 `LnvUiViewportMetrics::content_scale`（无论是主视口还是 `DockSpace` 次级视口）；
   - 按新物理像素尺寸重建该窗口的 GPU 交换链（不影响其他窗口交换链）；
   - 在下次绘制该窗口时以该窗口的 `content_scale` 光栅化字形与矢量路径（`Render2D` / `Text` 字形图集按 `(face, size_px, scale_bucket)` 独立缓存，支持同时在 100% 主屏与 200% 副屏清晰渲染）；
   - 若该窗口当前开启了 IME 输入，按新 `coords_per_dip = scale / density` 重新提交 `SDL_SetTextInputArea`（见 §2.3）。
3. `DockSpace` 跨视口拖拽（`RFC-0023` §2.7.1）使用 `client_to_desktop` / `desktop_to_client` 在主窗与不同 DPI 的浮动窗之间转换指针坐标，避免跨屏时停靠引导框偏移。

### 2.3 跨窗口 IME 协调（衔接 `RFC-0023` §2.7.1）

多窗口（含 `LnvApp` 多独立 `LnvWindow` 与 `DockSpace` 单 `LnvUi` 多视口浮动窗）下的系统输入法必须满足以下 5 条不变量：

1. **进程内单活跃输入法窗口不变量**：同一时刻全进程至多只有一个 `LnvPlatformWindow` 处于 OS `text_input_enabled == true` 状态。`LnvPlatform` 内部记录 `active_text_input_window_id`；当调用 `lnv_platform_window_set_text_input(win_B, true, caret)` 且已有另一窗口 `win_A` 处于开启状态时，Platform 自动先对 `win_A` 调用 `SDL_StopTextInput(win_A)` 再开启 `win_B`，杜绝两个原生窗口同时滞留系统候选框。
2. **跨窗口焦点切换时的组合串收口**：
   - 当 OS 焦点离开窗口 A（`LNV_EVENT_WINDOW_FOCUS_LOST`）或 `LnvUi` 活动视口从 A 切到 B（`lnv_ui_set_active_viewport`）时：
     - 先让 OS 交付已入队的最终 `LNV_EVENT_TEXT_INPUT` 提交（不抢先清空事件队列）；
     - 随后若旧焦点控件仍有未提交组合串，`LnvUi` 取消/清理旧控件组合态，并通过 `LnvUiHostServices::set_text_input_viewport(user, vp_A, false, {0})` 关闭窗口 A 的系统输入法；
     - 仅当窗口 B 的新焦点控件为可编辑控件（`TextField` / `TextArea` / `SpinBox` 编辑态 / `CodeEditor`）时，再调用 `set_text_input_viewport(user, vp_B, true, caret_dip_B)` 开启窗口 B 的输入法。
3. **每窗口独立 DPI 的候选框定位**：
   - `caret` 始终以**目标窗口局部 DIP**传入；`backend_sdl3` 按目标窗口自身的 `coords_per_dip = SDL_GetWindowDisplayScale(win) / SDL_GetWindowPixelDensity(win)` 换算为 SDL 窗口坐标后调用 `SDL_SetTextInputArea(win, &rect, 0)`；
   - 若目标窗口在组合输入期间触发 `LNV_EVENT_WINDOW_SCALE_CHANGED` 或 `LNV_EVENT_WINDOW_MOVED`，`LnvPlatform` / `LnvApp` 使用该窗口最近一次缓存的 `last_caret_dip` 按新 `coords_per_dip` 重新调用 `SDL_SetTextInputArea`，防止跨屏拖动窗口后候选框停留在旧屏或错误缩放处。
4. **组合输入路由归属**：
   - `LNV_EVENT_TEXT_INPUT` 与 `LNV_EVENT_TEXT_EDITING` 均携带 `window_id`；`LnvApp` 将其路由至对应 `LnvWindow` / `LnvViewportId`；在 `DockSpace` 多视口下按 `RFC-0023` §2.7.1 第 3 条送达当前全局 `focused_node`。
   - 收到非当前激活窗口的迟到 `TEXT_EDITING`（窗口切换竞态）时，若长度为空则静默忽略，非空且不匹配当前活跃窗口则丢弃并关闭该旧窗口的输入法，避免幽灵组合串污染错误文本框。
5. **Embedded `host` 后端一致**：既有 `LnvPlatformHostServices::set_text_input(user, window_id, enabled, caret)` 已带 `window_id`，零破坏兼容多窗口宿主。

---

## 3. 多格式 MIME 剪贴板（`T5-PLAT-01`，`17-gaps.md` #5）

### 3.1 设计原则与安全上限（威胁模型 T13）

- 保留既有 `lnv_platform_clipboard_set_text` / `lnv_platform_clipboard_get_text`（`@stability stable`）语义与行为完全不变。
- 底层基于已入库 SDL3 的 `SDL_SetClipboardData` / `SDL_GetClipboardData` / `SDL_HasClipboardData` / `SDL_GetClipboardMimeTypes` / `SDL_ClearClipboardData`（`third_party/SDL3/include/SDL3/SDL_clipboard.h`）。
- **硬性不可信输入上限**：
  - `#define LNV_CLIPBOARD_MAX_MIME_TYPES 64u`（单次写入最多提供 64 种 MIME 格式）；
  - `#define LNV_CLIPBOARD_MAX_MIME_LEN 128u`（每个 MIME 字符串须为合法 ASCII `type/subtype` 令牌，不含控制字符与空白）；
  - `#define LNV_CLIPBOARD_MAX_BYTES (64u * 1024u * 1024u)`（单次读/写总载荷上限 64 MiB，超限返回 `LNV_ERR_LIMIT_EXCEEDED`）。
- **写路径采用深拷贝快照（无悬空回调风险）**：调用 `lnv_platform_clipboard_set_data` 时，Platform 深拷贝全部 MIME 名称与字节缓冲至自身持有的不可变快照，并通过内部 `SDL_ClipboardDataCallback` 与 `SDL_ClipboardCleanupCallback` 服务 OS；调用返回后宿主可立即释放入参缓冲；若后续重新写入剪贴板或调用 `lnv_platform_destroy`，旧快照由清理回调确定性释放（避免 `SDL_Quit` 或应用退出时悬空回调 UAF）。
- **读路径原子返回（防 TOCTOU）**：避免"先查长度再读数据"两步之间外部程序覆盖剪贴板的竞态；`lnv_platform_clipboard_get_data` 单次原子读取，使用 `LnvContext` 分配器分配结果缓冲（带安全上限校验），由 `lnv_platform_clipboard_free` 释放。

### 3.2 图片剪贴板与模块依赖隔离（遵守 `modules.json` 与威胁模型 T5）

`tools/checks/modules.json` 规定 `platform` 仅依赖 `core`，**不依赖 `image`**；同时威胁模型 T5 规定 PNG/JPEG 等复杂图片解码必须隔离在 `Lunivect::Image` 中（带 `fuzz_image_png`），不得在 `Platform` 内复制一套 PNG 解码器。因此采用分层职责：

1. **`Lunivect::Platform` 提供通用 MIME 读写 + 无压缩 BMP/DIB（`image/bmp`）轻量 RGBA8 便捷封装**：
   - 通用 MIME 支持任意 `image/png`、`image/bmp`、`text/html`、`text/uri-list`、`application/x-*` 原始字节；
   - `lnv_platform_clipboard_set_image_rgba8` / `lnv_platform_clipboard_get_image_rgba8` 以 `image/bmp`（32 位 BGRA DIB，固定头部、零第三方依赖、严格 `lnv_mul_overflow_size` 边界校验并配 **`fuzz_clipboard_bmp`**）实现跨 Windows/Linux/macOS（SDL3 原生支持 `image/bmp` 与系统位图互转）无压缩位图互通；
   - 若剪贴板仅含 `image/png` 而无 `image/bmp`，`get_image_rgba8` 返回 `LNV_ERR_UNSUPPORTED`（或调用方直接 `get_data("image/png")` 交给 `Lunivect::Image` 的 `lnv_image_decode` 解码）；`Lunivect::App`（或调用方同时链接 `Image` 时）可提供优先 `image/png`、回退 `image/bmp` 的组合路径，**不引入 `platform -> image` 新依赖边**（见 OQ-2）。

### 3.3 公共 C API（`include/lunivect/platform.h`，`@stability experimental`）

```c
#define LNV_CLIPBOARD_MAX_MIME_TYPES 64u
#define LNV_CLIPBOARD_MAX_MIME_LEN   128u
#define LNV_CLIPBOARD_MAX_BYTES      (64u * 1024u * 1024u)

typedef struct LnvClipboardItem {
    const char *mime_type;      /* UTF-8/ASCII, e.g. "text/plain;charset=utf-8", "image/png" */
    const uint8_t *data;        /* 载荷字节；size == 0 时可为 NULL */
    size_t size;                /* <= LNV_CLIPBOARD_MAX_BYTES */
} LnvClipboardItem;

typedef struct LnvClipboardImage {
    uint32_t width;             /* 1..16384 */
    uint32_t height;            /* 1..16384；总字节 <= LNV_CLIPBOARD_MAX_BYTES */
    uint8_t *rgba8;             /* straight-alpha RGBA8；get 返回时由 lnv_platform_clipboard_free 释放 */
} LnvClipboardImage;

LNV_API LnvResult lnv_platform_clipboard_set_data(LnvPlatform *platform,
                                                  const LnvClipboardItem *items, uint32_t count);
LNV_API LnvResult lnv_platform_clipboard_get_data(LnvPlatform *platform, const char *mime_type,
                                                  uint8_t **out_data, size_t *out_size);
LNV_API void      lnv_platform_clipboard_free(LnvPlatform *platform, void *ptr);
LNV_API bool      lnv_platform_clipboard_has_format(LnvPlatform *platform, const char *mime_type);
/* 将当前剪贴板全部 MIME 名称以 NUL 分隔追加至 `out_nul_separated`，条目数写入 `*out_count`。 */
LNV_API LnvResult lnv_platform_clipboard_list_formats(LnvPlatform *platform,
                                                      LnvStrBuf *out_nul_separated,
                                                      uint32_t *out_count);
LNV_API LnvResult lnv_platform_clipboard_clear(LnvPlatform *platform);

/* 轻量 BMP/DIB RGBA8 图片便捷封装（不依赖 Lunivect::Image；PNG 读写请配合 get_data("image/png") + Image） */
LNV_API LnvResult lnv_platform_clipboard_set_image_rgba8(LnvPlatform *platform,
                                                         uint32_t width, uint32_t height,
                                                         const uint8_t *rgba8);
LNV_API LnvResult lnv_platform_clipboard_get_image_rgba8(LnvPlatform *platform,
                                                         LnvClipboardImage *out_image);
```

- **Embedded `host` 后端扩展**：在 `LnvPlatformHostServices` 尾部（`set_text_input` 之后，`LNV_PLATFORM_HOST_SERVICES_SIZE_1_0` 保持不变）追加可选回调 `set_clipboard_data`、`get_clipboard_data`、`has_clipboard_format`、`list_clipboard_formats`、`clear_clipboard`，通过 `LNV_DESC_HAS` 读取；缺省时返回 `LNV_ERR_UNSUPPORTED`。

---

## 4. 对外 OS 级拖放与 MIME 生命周期（`T5-PLAT-01`，`17-gaps.md` #6）

### 4.1 与 `RFC-0023` §2.7.1（`DockSpace`）的严格划界

| 维度 | `RFC-0023` §2.7.1（`DockSpace` 跨视口停靠） | 本节 `T5-PLAT-01`（对外 OS 级拖放） |
|---|---|---|
| 目标范围 | 同一进程、同一 `LnvUi` 的主窗与浮动面板窗口 | 跨进程：向外部应用、桌面、文件管理器或另一原生进程拖出数据 |
| 数据形态 | 进程内面板 ID 与布局树句柄 | OS 剪贴板/拖拽格式：文件路径（`text/uri-list` / `CF_HDROP` / `NSURL`）、UTF-8 文本、任意自定义 MIME 字节 |
| 触发机制 | UI 指针捕获 + 视口坐标转交（无 OS 拖拽会话） | 原生 OS 拖拽会话（Win32 OLE `DoDragDrop` / macOS `NSDraggingSession` / X11 XDND / Wayland `wl_data_device.start_drag`） |

两者**互斥**：同一指针手势不得同时启动 `DockSpace` 进程内停靠与 OS 对外拖放。

### 4.2 平台机制差异与统一生命周期模型（核心设计）

SDL3 3.4.22 仅支持**拖入**（`SDL_EVENT_DROP_*`），不提供**拖出** API。各桌面 OS 的拖出原语存在根本模型差异：
- **Windows（OLE `DoDragDrop`）**：**同步嵌套模态循环**，函数直到用户松开或按 Esc 取消才返回；要求调用线程为 COM STA（与 `src/app/a11y_win32.cpp` 的 STA 契约一致；若调用线程为 MTA 则返回 `LNV_ERR_PRECONDITION`）；
- **macOS（`[NSView beginDraggingSessionWithItems:event:source:]`）**：**异步会话**，发起调用立即返回，目标进程可能在拖拽悬停期间甚至松手后异步读取 `NSPasteboardItem` 数据；
- **Linux Wayland（`wl_data_device.start_drag` + `wl_data_source`）**：**异步会话**，必须携带触发此次拖拽的最近指针/触控按下 `serial`；目标进程通过 `wl_data_source.send(mime, fd)` 异步拉取字节流，结束后收到 `dnd_finished` 或 `cancelled`；
- **Linux X11（XDND v5）**：事件驱动异步会话，拖拽期间通过 `SelectionRequest` 提供数据，`XdndFinished` 结束。

**为消除同步/异步模型分裂与悬空指针/UAF 风险，本 RFC 强制规定如下 MIME 载荷与会话生命周期契约**：

1. **发起即深拷贝（Eager Immutable Snapshot）**：
   - `lnv_platform_start_drag` 在进入任何 OS 拖拽 API 之前，将 `desc` 中所有文件路径（`files`）、UTF-8 文本（`text`）、自定义 `mime_items`（`LnvClipboardItem[]`）与可选拖拽预览图标（`preview_icon`，上限 256×256 RGBA8）**全部校验并深拷贝**到一个平台拥有的引用计数不可变对象 `LnvDragSession_` 中。
   - **调用方载荷生命周期**：`lnv_platform_start_drag` 返回（或进入内部模态循环）前即已完成拷贝，调用方在返回后可立即释放 `desc` 及所有入参指针，无需等待拖拽结束，**从根源杜绝异步 `send`/`provideDataForType` 读到已释放栈/堆内存**。
   - **可选延迟提供回调（Lazy Provider）？**：**1.0 默认不提供外部延迟字节提供回调**（全量走深拷贝快照 + 64 MiB 上限），避免在 Win32 OLE 模态循环或 macOS/Wayland 异步粘贴板线程上回调应用代码造成重入 UAF（见 OQ-3）。
2. **会话引用计数与异步保活**：
   - `LnvDragSession_` 由 `LnvPlatform` 持有，同时被 OS 原生拖拽源对象（Win32 `IDataObject` COM 引用 / macOS `NSDraggingSource` / Wayland `wl_data_source` listener）持有引用；
   - 仅当 OS 拖拽会话彻底终止（`DoDragDrop` 返回 / `draggingSession:endedAtPoint:operation:` / `wl_data_source.dnd_finished` 或 `cancelled` / `XdndFinished`）且相关原生对象释放引用后，才释放载荷缓冲。
3. **重入与中途销毁规则**：
   - **单活跃会话**：同一 `LnvPlatform` 同一时刻最多一个活跃对外拖拽；已有拖拽进行中再次调用 `start_drag` 返回 `LNV_ERR_BUSY`。
   - **Windows 模态循环重入守卫**：进入 `DoDragDrop` 前置位 `platform->in_drag_modal = true`（与 `in_live` 对称）；模态循环期间禁止重入 `start_drag`（`LNV_ERR_BUSY`）与 `lnv_platform_destroy`（`LNV_ERR_PRECONDITION`）；退出后清零。
   - **拖拽中途销毁源窗口（`lnv_platform_window_destroy`）**：先向活跃会话发起尽力取消（`cancel_drag`）并把会话内的 `source_window` 弱引用置空；若 OS 异步读取仍在进行，载荷快照独立存活至 OS 结束，不触碰已销毁窗口。
   - **销毁平台（`lnv_platform_destroy`）**：取消并解绑原生拖拽源回调，等待/排空当前线程上的原生释放后再销毁分配器与上下文（遵循 `07-memory-and-lifetime.md` §2 第 7 条）。
4. **统一的完成事件（跨平台一致状态机）**：
   - 无论底层是同步（Windows）还是异步（macOS/X11/Wayland），拖拽结束时 Platform 一律向事件队列投递 `LNV_EVENT_DRAG_OUT_COMPLETE`（携带 `drag_id`、最终协商动作 `action`、`accepted` 与 `result`）。
   - 触发前置条件：须在指针按键/触控按下期间调用（Wayland 无有效触发 serial 时返回 `LNV_ERR_PRECONDITION`）。

### 4.3 公共 C API 与事件（`platform.h` + `core/event.h`，`@stability experimental`）

```c
/* core/event.h 增量事件类型与载荷（24 字节，align 8，不增大 sizeof(LnvEvent)） */
#define LNV_EVENT_DRAG_OUT_COMPLETE 0x505u

typedef uint32_t LnvDragAction;
#define LNV_DRAG_ACTION_NONE 0u
#define LNV_DRAG_ACTION_COPY 0x1u
#define LNV_DRAG_ACTION_MOVE 0x2u
#define LNV_DRAG_ACTION_LINK 0x4u

typedef struct LnvDragOutEventData {
    uint64_t drag_id;
    LnvDragAction action;       /* 目标接受的动作，未接受时为 LNV_DRAG_ACTION_NONE */
    LnvResult result;           /* LNV_OK（含用户取消）或平台错误 */
    bool accepted;
} LnvDragOutEventData;

/* platform.h */
#define LNV_DRAG_MAX_FILES        4096u
#define LNV_DRAG_MAX_MIME_ITEMS   32u
#define LNV_DRAG_MAX_TOTAL_BYTES  (64u * 1024u * 1024u)
#define LNV_DRAG_MAX_PREVIEW_DIM  256u

typedef struct LnvDragDesc {
    uint32_t size;                        /* = sizeof(LnvDragDesc) */
    LnvDragAction allowed_actions;        /* 非 0，LNV_DRAG_ACTION_* 位掩码 */
    const char *text_utf8;                /* 可选 UTF-8 文本 */
    const char *const *file_paths_utf8;   /* 可选绝对文件路径数组（需合法 UTF-8，无控制字符） */
    uint32_t file_count;                  /* <= LNV_DRAG_MAX_FILES */
    const LnvClipboardItem *mime_items;   /* 可选自定义 MIME 列表 */
    uint32_t mime_count;                  /* <= LNV_DRAG_MAX_MIME_ITEMS */
    const LnvPlatformIcon *preview_icon;  /* 可选拖拽预览图（<= 256x256） */
    int32_t preview_hotspot_x_dip;
    int32_t preview_hotspot_y_dip;
} LnvDragDesc;

LNV_INLINE LnvDragDesc lnv_drag_desc_default(void);
/**
 * Start an external OS drag-and-drop session with eager-copied payloads.
 * @thread platform-thread (must be called during an active pointer/touch press)
 * @ownership Borrows `platform`, `source_window`, and `desc` (all payloads deep-copied before return).
 * @return LNV_OK, LNV_ERR_INVALID_ARGUMENT, LNV_ERR_LIMIT_EXCEEDED, LNV_ERR_PRECONDITION
 *         (no active input serial / Win32 thread is MTA), LNV_ERR_BUSY (drag already active),
 *         LNV_ERR_UNSUPPORTED, LNV_ERR_OUT_OF_MEMORY, or LNV_ERR_WRONG_THREAD.
 * @stability experimental
 */
LNV_API LnvResult lnv_platform_start_drag(LnvPlatform *platform, LnvPlatformWindow *source_window,
                                          const LnvDragDesc *desc, uint64_t *out_drag_id);
/**
 * Request best-effort cancellation of an active outgoing drag session.
 * @thread platform-thread
 * @ownership Borrows `platform`.
 * @return LNV_OK, LNV_ERR_NOT_FOUND, LNV_ERR_UNSUPPORTED, or LNV_ERR_WRONG_THREAD.
 * @stability experimental
 */
LNV_API LnvResult lnv_platform_cancel_drag(LnvPlatform *platform, uint64_t drag_id);
```

- **安全校验**：`text_utf8`、`file_count`、`mime_count` 全空返回 `LNV_ERR_INVALID_ARGUMENT`；文件路径须为有效 UTF-8、无 NUL/控制字符且单条 ≤ 4096 字节；全部载荷合计字节数（文本 + 路径 + MIME + 预览图）用 `lnv_add_overflow_size` 累加并不得超过 `LNV_DRAG_MAX_TOTAL_BYTES`（64 MiB）。

---

## 5. 可选系统托盘（`T5-PLAT-01`，`17-gaps.md` #7）

直接封装已入库 SDL3 `SDL_tray.h`（`SDL_CreateTray` / `SDL_SetTrayIcon` / `SDL_SetTrayTooltip` / `SDL_CreateTrayMenu` / `SDL_InsertTrayEntryAt` / `SDL_SetTrayEntryCallback` / `SDL_DestroyTray`）。

- **声明式菜单 + 事件队列投递（消除悬空菜单项指针与异步回调重入）**：
  - 托盘菜单通过 `LnvTrayMenuItem` 描述符树一次性声明与更新（最大嵌套深度 `LNV_TRAY_MAX_DEPTH = 8u`，总条目上限 `LNV_TRAY_MAX_ITEMS = 256u`），不向调用方暴露裸 `SDL_TrayEntry *`；
  - 用户点击托盘菜单项时，内部 SDL 回调仅将 `LNV_EVENT_TRAY_ACTIVATED`（`tray_id`、`item_id`、`checked`）推入 `LnvPlatform` 事件队列并调用 `lnv_platform_wake`，应用在常规主循环事件处理中响应，绝不在 OS 菜单回调栈内重入 UI/渲染。
- **降级规则**：在 `host` 后端、无 StatusNotifier/AppIndicator 的 Linux 无头环境或移动端，`lnv_platform_tray_create` 返回 `LNV_ERR_UNSUPPORTED`，`caps_ex.tray == false`。
- **生命周期**：调用方须在 `lnv_platform_destroy` 之前调用 `lnv_platform_tray_destroy`；若有残留托盘，`lnv_platform_destroy` 自动销毁并在 Debug 下报告泄漏（与 `LnvPlatformWindow` 规则一致）。

```c
/* core/event.h 增量事件（12 字节，align 4） */
#define LNV_EVENT_TRAY_ACTIVATED 0x603u

typedef struct LnvTrayEventData {
    uint32_t tray_id;
    uint32_t item_id;
    bool checked;               /* CHECKBOX 条目切换后的新状态 */
} LnvTrayEventData;

/* platform.h */
typedef struct LnvPlatformTray LnvPlatformTray;

typedef uint32_t LnvTrayItemKind;
#define LNV_TRAY_ITEM_BUTTON    0u
#define LNV_TRAY_ITEM_CHECKBOX  1u
#define LNV_TRAY_ITEM_SUBMENU   2u
#define LNV_TRAY_ITEM_SEPARATOR 3u

#define LNV_TRAY_MAX_DEPTH 8u
#define LNV_TRAY_MAX_ITEMS 256u

typedef struct LnvTrayMenuItem {
    uint32_t item_id;           /* 非 0（SEPARATOR 忽略） */
    LnvTrayItemKind kind;
    const char *label_utf8;     /* SEPARATOR 为 NULL */
    bool enabled;
    bool checked;               /* 仅 CHECKBOX 有效 */
    const struct LnvTrayMenuItem *submenu_items;
    uint32_t submenu_count;
} LnvTrayMenuItem;

typedef struct LnvTrayDesc {
    uint32_t size;              /* = sizeof(LnvTrayDesc) */
    const LnvPlatformIcon *icon;/* 可选（<= 256x256） */
    const char *tooltip_utf8;   /* 可选，最多 256 字节 */
} LnvTrayDesc;

LNV_INLINE LnvTrayDesc lnv_tray_desc_default(void);
/**
 * Create a system tray icon (wraps SDL3 SDL_CreateTray).
 * @thread platform-thread
 * @ownership Caller owns `*out_tray`; destroy with lnv_platform_tray_destroy before `platform`.
 * @return LNV_OK, LNV_ERR_INVALID_ARGUMENT, LNV_ERR_LIMIT_EXCEEDED, LNV_ERR_UNSUPPORTED,
 *         LNV_ERR_OUT_OF_MEMORY, LNV_ERR_IO, or LNV_ERR_WRONG_THREAD.
 * @stability experimental
 */
LNV_API LnvResult lnv_platform_tray_create(LnvPlatform *platform, const LnvTrayDesc *desc,
                                           LnvPlatformTray **out_tray);
LNV_API void      lnv_platform_tray_destroy(LnvPlatformTray *tray);
LNV_API uint32_t  lnv_platform_tray_id(const LnvPlatformTray *tray);
LNV_API LnvResult lnv_platform_tray_set_icon(LnvPlatformTray *tray, const LnvPlatformIcon *icon);
LNV_API LnvResult lnv_platform_tray_set_tooltip(LnvPlatformTray *tray, const char *tooltip_utf8);
LNV_API LnvResult lnv_platform_tray_set_menu(LnvPlatformTray *tray,
                                             const LnvTrayMenuItem *items, uint32_t count);
```

---

## 6. 系统偏好跟随、Locale 与默认文字方向（`T5-PLAT-01`，`17-gaps.md` #12 / #14 / #16）

### 6.1 Platform 查询与事件 API

```c
/* core/event.h 增量事件（无额外载荷，收到后调用对应查询 API 获取快照） */
#define LNV_EVENT_SYSTEM_PREFS_CHANGED 0x103u
#define LNV_EVENT_LOCALE_CHANGED       0x104u

/* platform.h */
typedef uint32_t LnvSystemPrefsFlags;
#define LNV_SYS_PREF_HIGH_CONTRAST_KNOWN  0x1u
#define LNV_SYS_PREF_REDUCED_MOTION_KNOWN 0x2u
#define LNV_SYS_PREF_ACCENT_COLOR_KNOWN   0x4u

typedef struct LnvSystemPrefs {
    uint32_t size;                    /* = sizeof(LnvSystemPrefs) */
    LnvSystemTheme theme;             /* LNV_THEME_UNKNOWN / LIGHT / DARK */
    LnvSystemPrefsFlags known_mask;   /* 指示哪些系统偏好项在本平台可靠获取 */
    bool high_contrast;
    bool reduced_motion;
    LnvColor8 accent_color;           /* sRGB straight-alpha，alpha=255 */
} LnvSystemPrefs;

LNV_INLINE LnvSystemPrefs lnv_system_prefs_default(void);
/** @thread platform-thread  @ownership Borrows `platform`, writes `*out_prefs`.  @stability experimental */
LNV_API LnvResult lnv_platform_system_prefs(LnvPlatform *platform, LnvSystemPrefs *out_prefs);

/* 返回按用户偏好排序的规范化 BCP-47 Locale 列表（如 "zh-CN\0en-US\0"），基于 SDL_GetPreferredLocales。 */
LNV_API LnvResult lnv_platform_preferred_locales(LnvPlatform *platform,
                                                 LnvStrBuf *out_nul_separated,
                                                 uint32_t *out_count);

/* 根据首选 BCP-47 Locale 推导系统默认书写方向（返回 LNV_TEXT_DIR_LTR 或 LNV_TEXT_DIR_RTL）。 */
LNV_API uint32_t  lnv_platform_default_text_direction(LnvPlatform *platform);
/* 纯函数辅助（可离线单测）：解析 BCP-47 标签判断默认方向（ar/he/fa/ur/ps/sd/ug/yi/dv/ckb/syr/nqo 等 -> RTL）。 */
LNV_API uint32_t  lnv_locale_text_direction(const char *bcp47);
```

*(注：`LnvTextDirection` 定义在 `include/lunivect/text.h` 中，为避免 `platform.h` 依赖 `text.h` 违反 `modules.json`，`platform.h` 定义等价常量 `LNV_LOCALE_DIR_LTR = 0u` / `LNV_LOCALE_DIR_RTL = 1u` 与 `LNV_TEXT_DIR_LTR` / `LNV_TEXT_DIR_RTL` 数值一致，并在测试中静态断言对齐。)*

**各桌面平台原生查询来源**：
- **Windows**：高对比度 `SystemParametersInfoW(SPI_GETHIGHCONTRAST)`；减少动画 `SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION)`（取反）；强调色 `RegGetValueW(HKCU\Software\Microsoft\Windows\DWM, ColorizationColor / AccentColor)`（ABGR→RGBA）或 `DwmGetColorizationColor`；变更监听复用窗口 `WM_SETTINGCHANGE` / `WM_DWMCOLORIZATIONCOLORCHANGED`。
- **macOS**：`NSWorkspace.sharedWorkspace.accessibilityDisplayShouldIncreaseContrast`、`accessibilityDisplayShouldReduceMotion`、`NSColor.controlAccentColor`（转 sRGB）；监听 `NSWorkspaceAccessibilityDisplayOptionsDidChangeNotification` 与 `NSSystemColorsDidChangeNotification`。
- **Linux**：优先通过 `org.freedesktop.portal.Settings`（D-Bus，运行时 `dlopen("libdbus-1.so.3")` 或可选绑定，缺失时静默降级 `known_mask = 0`，**不新增强链接依赖**）读取 `org.freedesktop.appearance.contrast` / `accent-color` 及 `org.gnome.desktop.interface.enable-animations`；回退检查环境变量与 GTK 设置。
- **Host / 无头测试后端**：允许在 `LnvPlatformHostServices` 尾部或测试钩子注入模拟 `LnvSystemPrefs` 与 Locale，确保全平台 CI 确定性测试高对比度/减少动画/RTL 自动联动，不受 CI runner 宿主系统设置污染。

### 6.2 `LnvApp` 自动联动策略（`include/lunivect/app.h`）

在 `LnvAppDesc` 尾部追加 `LnvAppPrefsFlags prefs_flags;`（默认 `0u`，经 `LNV_DESC_HAS` 读取，兼容旧调用方）：

```c
typedef uint32_t LnvAppPrefsFlags;
#define LNV_APP_PREFS_NO_AUTO_HIGH_CONTRAST  0x1u  /* 关闭高对比度自动切 LNV_BUILTIN_THEME_HIGH_CONTRAST */
#define LNV_APP_PREFS_NO_AUTO_REDUCED_MOTION 0x2u  /* 关闭减少动画自动同步到 LnvAnimDriver */
#define LNV_APP_PREFS_FOLLOW_SYSTEM_ACCENT   0x4u  /* 显式开启跟随系统强调色（覆盖内置主题 accent） */
#define LNV_APP_PREFS_FOLLOW_SYSTEM_RTL      0x8u  /* 显式开启按系统首选 Locale 自动设置根 UI 布局方向 */
```

- **默认开启（可显式关闭）**：
  1. **高对比度**：当 `user_theme == NULL` 且未设 `NO_AUTO_HIGH_CONTRAST` 时，若 `prefs.high_contrast == true`，`LnvApp` 自动选用 `LNV_BUILTIN_THEME_HIGH_CONTRAST`；退出高对比度后自动切回 Light/Dark；
  2. **减少动画**：未设 `NO_AUTO_REDUCED_MOTION` 时，`LnvApp` 在 UI 窗口创建及每次收到 `LNV_EVENT_SYSTEM_PREFS_CHANGED` 时，自动调用 `lnv_anim_driver_set_reduced_motion(lnv_ui_anim_driver(w->ui), prefs.reduced_motion)`。
- **默认关闭（显式开启）**：
  3. **强调色**：仅在 `user_theme == NULL`、`theme_options.accent.a == 0` 且设置 `FOLLOW_SYSTEM_ACCENT` 时采用系统强调色（避免不同开发机/CI 机器强调色差异导致默认主题与截图不可复现）；
  4. **自动 RTL**：仅在设置 `FOLLOW_SYSTEM_RTL` 时自动把根 UI 方向设为系统默认方向（避免未适配 RTL 的既有应用意外翻转；支持 RTL 的应用置位即可零样板代码生效）。

---

## 7. macOS 原生全局菜单栏（`NSMenu`）1.0 vs 1.1 方案评估（OQ-1）

`17-gaps.md` #8 与桌面 IDE 场景（对标 Qt 6 / 重型多面板工具）提出：macOS 用户习惯窗口顶部屏幕全局菜单栏（`NSMenu`：应用菜单 About/Settings/Quit、File/Edit/View/Window/Help、系统快捷键 `Cmd+Q`/`Cmd+H`/`Cmd+M` 与服务菜单），而 Lunivect 当前在三桌面统一使用窗口内自绘 `MenuBar`/`Menu`。

### 7.1 方案对比

| 维度 | 方案 A：1.0 保持统一窗口内 `MenuBar`，全局 `NSMenu` 延后至 1.1（**推荐**） | 方案 B：提前至 1.0 `T5-PLAT-01`，新增跨平台 `LnvAppMenu` → macOS `NSMenu` 桥 | 方案 C：1.0 仅在 `platform_macos.h` 暴露最小 macOS 专属回调，跨平台模型留 1.1 |
|---|---|---|---|
| **1.0 用户体验** | macOS 仍具备 SDL3 默认最小 `NSMenu`（含 `Cmd+Q` → `LNV_EVENT_QUIT_REQUESTED` 与 `Cmd+H`/`Cmd+M`），功能菜单位于窗口内 `MenuBar`；与 Windows/Linux 行为完全一致 | macOS 具备原生顶部全局菜单栏，与 Cocoa 应用一致 | 仅 macOS 应用可手写桥接，增加双轨维护 |
| **实现与维护复杂度** | 低：零 Objective-C 菜单状态同步代码，聚焦 1.0 主线（多窗口/混合 DPI/IME/对外拖放/Inspect） | 高：需新建独立菜单数据模型（或与 `UI` 的 `Menu` 双向同步，跨 `App`/`Platform`/`UI` 三层）、快捷键 `keyEquivalent` 映射、动态启用/勾选状态同步、多窗口切换菜单更新、以及 Objective-C 委托重入防护 | 中：接口形态与 1.1 统一 `LnvAppMenu` 割裂，容易形成过渡包袱 |
| **真机与测试验证现实** | 诚实可控：SDL3 默认 `Cmd+Q` 可在 macOS CI 自动化验证，无未验真的原生菜单交互缺口 | **高风险**：负责人当前**没有 Apple Silicon Mac 真机**（`phase5-7-taskbook.md` §5.3 B 归为可选）；macOS CI 为无头 runner，无法充分验证多级原生 `NSMenu` 焦点、responder chain、快捷键冲突与输入法交互 | 同 B，缺少真机交互验证 |
| **1.0 ABI 影响** | **零破坏**：1.1 新增 `LnvAppMenu` API 或 `LnvWindow` 菜单绑定纯增量追加，不影响 1.0 任何 `stable` 结构体或函数 | 需在 1.0 提前定案跨平台菜单模型 API（增加 `RFC-0026` 与 `TR-ADR-01` 冻结面） | 仅影响 macOS 扩展头，但 1.1 仍需第二套 API |

### 7.2 推荐结论（提交 OQ-1 裁定）

推荐 **方案 A**：
1. 1.0 明确以统一自绘窗口内 `MenuBar`/`Menu` 覆盖三桌面，同时在 `T5-PLAT-01` 中验证并固化 macOS 上 SDL3 默认应用菜单的 `Cmd+Q` → `LNV_EVENT_QUIT_REQUESTED` 退出路径；
2. 将原生全局 `NSMenu`（以及可选的 Windows/Linux 系统菜单模型桥接）作为纯增量特性排入 **1.1**，并在 `docs/status/feature-matrix.md` 与 1.0 Release Notes 中诚实标注；
3. 若审查者与负责人评估认为"对标 Qt 6 重型桌面 IDE 必须在 1.0 首版即提供 macOS 原生 `NSMenu`"，则改选 **方案 B**，由本 RFC 补充最小 `LnvAppMenu`（复用 §5 `LnvTrayMenuItem` 同构声明式描述符 + 快捷键字段 + `LNV_EVENT_APP_MENU_ACTIVATED` 事件，严格单向声明、仅在 macOS 映射 `NSMenu`、Win/Linux 返回 `UNSUPPORTED` 或交由应用自行渲染 `MenuBar`），并在 `TR-VAL-01` 中明确其 macOS 真机未测标注或补齐测试环境。

---

## 8. 运行时 UI 检查器与调试叠加层（`Lunivect::Inspect`，`T5-DEV-01`）

### 8.1 模块定位、编译期裁剪与安全边界（威胁模型 T12）

- **模块目标与依赖**：`Lunivect::Inspect`（`include/lunivect/inspect.h`，`src/inspect/`），在 `tools/checks/modules.json` 中已定义 `"inspect": { "target": "Lunivect::Inspect", "deps": ["ui"] }`。**不依赖 `platform` 或 `app`**，因此同时适用于 Standalone（`LnvApp`）与 Embedded 模式。
- **编译期开关与默认策略（落实 `docs/security/01-threat-model.md` T12）**：
  - 新增 CMake 选项 `LNV_ENABLE_INSPECT`：
    - 单配置构建：`CMAKE_BUILD_TYPE` 为 `Release` / `MinSizeRel` 时默认 **`OFF`**，其余（`Debug` / `RelWithDebInfo`）默认 **`ON`**；
    - 多配置生成器（MSVC / Ninja Multi-Config）：由配置级编译定义与目标条件保证 **Release 配置默认编译排除**（除非用户显式传 `-DLNV_ENABLE_INSPECT_ALLOW_RELEASE=ON` 并由 CMake 输出醒目警告）。
  - **零链接正反证守卫**：`LNV_ENABLE_INSPECT=OFF` 时不编译 `src/inspect/`，不导出任何 `lnv_inspect_*` 符号，不向 `Lunivect::UI` 或 `Lunivect::App` 增加任何检查器结构体字段或运行时分支；在 `tests/inspect/` 增加正反证链接守卫（同 `Game2D`/`Media`/`Render3D`）。
- **只读与零篡改不变量**：
  - `lnv_inspect_draw_overlay`、`lnv_inspect_pick_node`、`lnv_inspect_snapshot_tree_json`、`lnv_inspect_lint` 全部接受 **`const LnvUi *`**；
  - 开启/绘制检查器叠加层或导出快照**绝不修改**被检 `LnvUi` 的任何节点属性、脏位、布局缓存、焦点、悬停态或动画时钟；
  - 节点布局盒细节（外边距 `margin`、边框 `border`、内边距 `padding`、内容区、裁剪矩形与本帧脏区）通过 `src/ui/ui_internal.h`（或 `ui.h` 只读内部/稳定查询辅助）以纯只读方式读取，避免对被检树产生任何副作用。
- **网络与 IPC 安全红线（T12）**：
  - **绝不监听任何 TCP/UDP/HTTP/WebSocket 网络端口**；
  - 1.0 `T5-DEV-01` 默认仅交付**进程内 C API + 调试叠加层 + JSON 快照/Lint**（见 OQ-4）；未来（或若选配）引入本地 IPC 通道时，必须运行时显式开启、仅限本地命名管道（当前用户 DACL）/ Unix 域套接字（`0600`）、绑定 256 位随机令牌、单帧上限 1 MiB，且交互注入仅走合法用户输入事件路径（不绕过 `disabled`，不直接写私有状态）。

### 8.2 公共 C API（`include/lunivect/inspect.h`，`@stability experimental`）

```c
#ifndef LUNIVECT_INSPECT_H
#define LUNIVECT_INSPECT_H

#include "lunivect/ui.h"

LNV_EXTERN_C_BEGIN

typedef struct LnvInspector LnvInspector;

typedef uint32_t LnvInspectOverlayFlags;
#define LNV_INSPECT_OVERLAY_NONE       0u
#define LNV_INSPECT_OVERLAY_BOUNDS     0x01u /* 所有可见节点边界框 */
#define LNV_INSPECT_OVERLAY_BOX_MODEL  0x02u /* 选中节点的 margin/border/padding/content 分色盒模型 */
#define LNV_INSPECT_OVERLAY_CLIP       0x04u /* 裁剪区域边框 */
#define LNV_INSPECT_OVERLAY_DIRTY      0x08u /* 本帧脏布局/重绘区高亮（带短时衰减） */
#define LNV_INSPECT_OVERLAY_FOCUS      0x10u /* 当前焦点节点与焦点祖先链高亮 */
#define LNV_INSPECT_OVERLAY_SEMANTICS  0x20u /* 语义角色与可访问名称角标 */
#define LNV_INSPECT_OVERLAY_PERF_HUD   0x40u /* 实时 FPS / 帧时间 P50/P95 / 节点数 / Render2D 批次 / 内存 HUD */

typedef struct LnvInspectDesc {
    uint32_t size;                     /* = sizeof(LnvInspectDesc) */
    LnvInspectOverlayFlags flags;      /* 初始叠加层开关 */
    uint32_t perf_history_frames;      /* HUD 环形缓冲帧数；0 = 120，最大 1024 */
} LnvInspectDesc;

LNV_INLINE LnvInspectDesc lnv_inspect_desc_default(void)
{
    LnvInspectDesc d;
    d.size = (uint32_t)sizeof(LnvInspectDesc);
    d.flags = LNV_INSPECT_OVERLAY_NONE;
    d.perf_history_frames = 120u;
    return d;
}

typedef struct LnvInspectFrameSample {
    uint32_t size;                     /* = sizeof(LnvInspectFrameSample) */
    double frame_time_ms;              /* 本帧总耗时（ms） */
    double ui_update_ms;               /* 可选 UI update 耗时（ms，未知填 -1.0） */
    LnvRender2DStats render2d;         /* 来自 lnv_render2d_stats */
    bool has_alloc_stats;
    LnvAllocStats alloc;               /* 可选来自 LnvTrackingAllocator */
} LnvInspectFrameSample;

typedef uint32_t LnvInspectSnapshotFlags;
#define LNV_INSPECT_SNAP_BOUNDS     0x01u /* 包含 window_bounds / local_bounds / box_model */
#define LNV_INSPECT_SNAP_PROPERTIES 0x02u /* 包含显式/已计算样式与控件属性 */
#define LNV_INSPECT_SNAP_SEMANTICS  0x04u /* 包含 role / accessible_name / states */
#define LNV_INSPECT_SNAP_HIDDEN     0x08u /* 包含 visibility != visible 的节点 */

#define LNV_INSPECT_MAX_SNAPSHOT_DEPTH 256u
#define LNV_INSPECT_MAX_SNAPSHOT_NODES 200000u
#define LNV_INSPECT_MAX_SNAPSHOT_BYTES (32u * 1024u * 1024u)

typedef struct LnvInspectSnapshotOpts {
    uint32_t size;                     /* = sizeof(LnvInspectSnapshotOpts) */
    LnvInspectSnapshotFlags flags;     /* 0 = BOUNDS | SEMANTICS */
    uint32_t max_depth;                /* 0 = 256，钳制到 LNV_INSPECT_MAX_SNAPSHOT_DEPTH */
    uint32_t max_nodes;                /* 0 = 200000，钳制到 LNV_INSPECT_MAX_SNAPSHOT_NODES */
    size_t max_bytes;                  /* 0 = 32 MiB，钳制到 LNV_INSPECT_MAX_SNAPSHOT_BYTES */
    bool pretty;                       /* true 缩进格式化，false 紧凑单行 */
} LnvInspectSnapshotOpts;

typedef uint32_t LnvInspectLintKind;
#define LNV_INSPECT_LINT_CLIPPED_OVERFLOW   1u /* 子内容超出父容器裁剪区 */
#define LNV_INSPECT_LINT_ZERO_SIZE_VISIBLE  2u /* 可见节点宽或高为 0 */
#define LNV_INSPECT_LINT_MISSING_A11Y_NAME  3u /* 可交互语义节点缺少非空可访问名称 */
#define LNV_INSPECT_LINT_SMALL_TOUCH_TARGET 4u /* 可交互节点尺寸小于 24x24 DIP（桌面）/ 44x44 DIP */

typedef struct LnvInspectLintIssue {
    LnvNode node;
    LnvInspectLintKind kind;
    LnvRect bounds_dip;
    char message[128];
} LnvInspectLintIssue;

LNV_INLINE LnvInspectFrameSample lnv_inspect_frame_sample_default(void);
LNV_INLINE LnvInspectSnapshotOpts lnv_inspect_snapshot_opts_default(void);

/**
 * Create a runtime UI inspector instance.
 * @thread owner-thread of `ctx`
 * @ownership Caller owns `*out_inspector`; destroy with lnv_inspect_destroy before `ctx`.
 * @return LNV_OK, LNV_ERR_INVALID_ARGUMENT, LNV_ERR_OUT_OF_MEMORY, or LNV_ERR_WRONG_THREAD.
 * @stability experimental
 */
LNV_API LnvResult lnv_inspect_create(LnvContext *ctx, const LnvInspectDesc *desc,
                                     LnvInspector **out_inspector);
LNV_API void      lnv_inspect_destroy(LnvInspector *inspector);

LNV_API LnvResult lnv_inspect_set_flags(LnvInspector *inspector, LnvInspectOverlayFlags flags);
LNV_API LnvInspectOverlayFlags lnv_inspect_flags(const LnvInspector *inspector);

LNV_API LnvResult lnv_inspect_set_selected_node(LnvInspector *inspector, LnvNode node);
LNV_API LnvNode   lnv_inspect_selected_node(const LnvInspector *inspector);

/** 只读命中拾取（不改变 `ui` 的悬停/焦点态）；命中写入 `*out_node`（未命中写 `{0}`）。 */
LNV_API LnvResult lnv_inspect_pick_node(const LnvInspector *inspector, const LnvUi *ui,
                                        LnvViewportId viewport, LnvVec2 point_dip,
                                        LnvNode *out_node);

/** 向 HUD 环形缓冲记录一帧性能样本（与 LnvApp / Embedded 宿主解耦）。 */
LNV_API LnvResult lnv_inspect_record_frame_stats(LnvInspector *inspector,
                                                 const LnvInspectFrameSample *sample);

/** 在 `lnv_ui_draw_viewport` 之后调用，向 `canvas` 绘制叠加层；绝不修改 `ui`。 */
LNV_API LnvResult lnv_inspect_draw_overlay(LnvInspector *inspector, const LnvUi *ui,
                                           LnvViewportId viewport, LnvCanvas *canvas);

/** 导出确定性 JSON 控件树快照至 `out_json`（支撑 docs/ai/01-ai-native.md 自动验收）。 */
LNV_API LnvResult lnv_inspect_snapshot_tree_json(const LnvInspector *inspector, const LnvUi *ui,
                                                 LnvViewportId viewport,
                                                 const LnvInspectSnapshotOpts *opts,
                                                 LnvStrBuf *out_json);

/** 执行只读布局与无障碍 lint，最多写入 `max_issues` 条，总数写入 `*out_total`。 */
LNV_API LnvResult lnv_inspect_lint(const LnvInspector *inspector, const LnvUi *ui,
                                   LnvViewportId viewport,
                                   LnvInspectLintIssue *out_issues, uint32_t max_issues,
                                   uint32_t *out_total);

LNV_EXTERN_C_END

#endif /* LUNIVECT_INSPECT_H */
```

- **Gallery 集成**：`apps/gallery/` 在 `LNV_ENABLE_INSPECT=ON` 时绑定快捷键（如 `Ctrl+Shift+I` / `F12`）一键切换叠加层与鼠标拾取盒模型显示，并在 `LNV_ENABLE_INSPECT=OFF` 下零条件编译错误、零链接 `Lunivect::Inspect`。

---

## 9. 开放问题（Open Questions，待架构审定）

| 编号 | 议题 | 方案 A（推荐） | 方案 B |
|---|---|---|---|
| **OQ-1** | **macOS 原生全局 `NSMenu` 是否提前至 1.0？**（§7） | **保持 1.0 统一窗口内 `MenuBar`，全局 `NSMenu` 延后至 1.1**；1.0 保证 SDL3 默认 `Cmd+Q` 退出与文档诚实标注；无 Apple 真机下避免引入未真机验真的原生菜单状态机，且 1.1 纯增量零 ABI 破坏。 | 提前至 1.0 `T5-PLAT-01`，在本 RFC 补充声明式 `LnvAppMenu`（与 `LnvTrayMenuItem` 同构）并映射 macOS `NSMenu`，接受无 macOS 真机时在 Release Notes 标注未在硬件实测。 |
| **OQ-2** | **剪贴板图片便捷封装与 `platform -> image` 模块边**（§3.2） | **`Platform` 仅保留无压缩 BMP/DIB（`image/bmp`）RGBA8 便捷函数（配 `fuzz_clipboard_bmp`），不新增 `platform -> image` 依赖边**；PNG 读写由调用方用 `get_data("image/png")` + `Lunivect::Image` 完成。 | 新增可选依赖边 `platform --(optional)--> image`（须另立 ADR），在 `LNV_ENABLE_IMAGE=ON` 时由 `Platform` 透明支持 `image/png` 编解码。 |
| **OQ-3** | **多格式剪贴板与对外拖放的 1.0 载荷提供模式**（§3.1、§4.2） | **1.0 统一采用发起时深拷贝快照（上限 64 MiB）**，无外部延迟提供回调，彻底规避异步粘贴板/OLE 模态循环下的回调重入与 UAF；1.x 按需增量增加延迟 provider 接口。 | 1.0 即同时提供延迟回调型 `set_provider` / `drag_provider`，要求调用方遵守 OS 异步生命周期与禁止重入约定。 |
| **OQ-4** | **`T5-DEV-01`（1.0 `Lunivect::Inspect`）是否包含本地 IPC 服务？**（§8.1） | **1.0 `T5-DEV-01` 仅交付进程内 C API、调试叠加层、JSON 快照与 Lint**；本地 IPC 通道（命名管道/Unix 套接字 + 随机令牌）随 1.x `lunivect inspect` CLI 一并交付，减少 1.0 攻击面。 | 在 1.0 `T5-DEV-01` 即内置仅本地 + 随机令牌的 IPC 服务端（Release 默认编译排除），供外部测试脚本直接连接。 |

---

## 10. 测试、Fuzz 与 ABI 验证计划

1. **多窗口元数据、混合 DPI 与跨窗 IME（`tests/platform/`、`tests/app/`）**：
   - `host` 与 `sdl3` 后端均覆盖 `min/max_size`、`always_on_top`、`parent/modal`（含防环与先销毁父窗防 UAF）、图标尺寸/溢出边界、Wayland `get/set_position` 诚实返回 `LNV_ERR_UNSUPPORTED`；
   - 混合 DPI 单元测试：构造 100% + 150% + 200% 多显示器虚拟桌面布局，验证 `LnvDisplayInfoEx` 拓扑不重叠、`client_to_desktop` ↔ `desktop_to_client` 往返精确、`SCALE_CHANGED` 驱动独立视口重排与 IME `caret` 缩放重提交；
   - 跨窗口 IME 状态机测试（基于 `host` 后端可全平台 CI 跑通）：窗口 A 组合中切焦点至窗口 B，验证先关 A 再开 B、不泄漏组合串、迟到旧窗 `TEXT_EDITING` 安全丢弃。
2. **多格式 MIME 剪贴板与对外拖放（`tests/platform/`、`tests/fuzz/`）**：
   - 剪贴板多 MIME 往返、超限（> 64 MiB / > 64 格式 / 非法 MIME 令牌）拒绝、`host` 后端回调转发；
   - 新增 **`fuzz_clipboard_bmp`**（纳入 `ci.yml` 60 s 冒烟与 `run_campaign.py`）覆盖 BMP/DIB 头解析边界与整数溢出；
   - 对外拖放状态机测试（`host` 模拟异步会话 + 桌面平台参数/边界/重入/中途销毁源窗测试）：验证调用方立即释放入参缓冲后在 ASan/UBSan 下零 UAF、`BUSY` 防重入与统一 `LNV_EVENT_DRAG_OUT_COMPLETE` 交付。
3. **系统托盘与系统偏好/Locale（`tests/platform/`、`tests/app/`）**：
   - 声明式托盘菜单深度/条目上限与非法项拒绝、模拟点击入队 `LNV_EVENT_TRAY_ACTIVATED`、无托盘环境诚实返回 `UNSUPPORTED`；
   - `lnv_locale_text_direction` 全量 BCP-47 语料测试（LTR/RTL/畸形标签）、`LnvApp` 模拟高对比度/减少动画/强调色/RTL 开关与变更事件联动测试。
4. **运行时检查器 `Lunivect::Inspect`（`tests/inspect/`、`tests/golden/`）**：
   - 只读不变量测试：执行 `pick_node`、`draw_overlay`、`snapshot_tree_json`、`lint` 前后，对被检 `LnvUi` 全部节点布局矩形、脏位与焦点做逐项断言零变化；
   - JSON 快照结构合法性（由 `core_json_internal` 回读校验）与超限截断/返回 `LNV_ERR_LIMIT_EXCEEDED`；
   - 三后端（D3D11 / D3D12 / Vulkan / Metal）叠加层 Golden（Metal 参考图取自 macOS CI 真实制品）；
   - `LNV_ENABLE_INSPECT=OFF` 编译/链接零符号正反证守卫（CI 验证）。
5. **ABI 门禁**：
   - `T5-PLAT-01` 与 `T5-DEV-01` 实现合入时须通过 `test_abi_layout.c`（锁定 `sizeof(LnvEvent)`、`LNV_PLATFORM_HOST_SERVICES_SIZE_1_0` 与既有 `LnvPlatformCaps`/`LnvDisplayInfo` 布局零变动）与 `tools/checks/check_abi.py`；
   - 本 RFC 文档 PR 阶段通过 `python tools/checks/check_repo.py`。
