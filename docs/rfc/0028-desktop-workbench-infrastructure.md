# RFC-0028 · 桌面工作台基础设施（命令源、菜单栏/工具栏/状态栏、键位、命令面板、撤销栈、设置存储与文档标签）

- **状态**：Draft（待架构审定；仅文档，未写实现代码）
- **任务**：`T5-RFC-03`（Phase 5，1.0 必做项）
- **起草**：Neon（2026-12-20）
- **审定**：待 Claude 审定
- **输入**：`RFC-0011`（UI 核心与命令）、`RFC-0017`（语义树与无障碍）、`RFC-0021`（ABI 演进）、`RFC-0023`（专业控件与 `DockSpace`）、`RFC-0026`（§7 macOS 全局 `NSMenu` 含 2026-12-20 四角色勘误）、`docs/architecture/04-modules.md`、`07-memory-and-lifetime.md`、`08-threading.md`、`docs/api/01-c-api-conventions.md`

---

## 0. 背景、目标与明确不做

### 0.1 背景

Lunivect 1.0 面向对标 IDA 与 Qt 6 的重型多面板桌面工作台与专业工具（Binary Viewer、Model Viewer、IDE 等）。当前仓库已落地 `DockSpace`、`TableView`、`TreeView`、`PropertyGrid`、`TextArea`、`RichText`、`SpinBox` 及 macOS 全局 `NSMenu` 底层契约（`RFC-0026` §7），但缺失重型桌面工作台必不可少的 8 项横切基础设施：

1. 命令作为唯一事实来源（图标、勾选态/单选分组、分类、枚举与状态变化通知）；
2. 跨平台统一声明式菜单模型（Windows/Linux 窗口内 `MenuBar` 与 macOS `LnvApp` 自动转 `lnv_platform_set_app_menu`）；
3. `ToolBar` 与 `StatusBar`；
4. 可用户覆盖、支持两段连按与冲突检测的键位系统（含 JSON 存取与 fuzz）；
5. 模糊匹配且支持异步自定义数据源的 `CommandPalette`；
6. 文档级 `LnvUndoStack`（含与输入控件自带撤销的清晰边界）；
7. 三层版本化原子写入设置存储 `LnvSettings`（含坏文件保留与回退）；
8. `TabView` / `DockSpace` 文档标签增强（未保存标记、固定与 MRU `Ctrl+Tab` 切换）。

此外，`RFC-0026` §7 明确写着 Windows / Linux“继续渲染窗口内 `MenuBar`”，但该控件此前尚未定义。本 RFC 一次性补齐上述 8 项设施的完整 C17/C++17 公共 API、线程与所有权契约、错误码、硬上限、安全/fuzz 边界、测试计划与按 PR 拆分的实现路线。

### 0.2 模块依赖与零新增边承诺

对照 `tools/checks/modules.json`：

- `Lunivect::Core`（`deps: []`）：复用已在 PR `#305` 提升入 Core 的内部 JSON 解析/序列化器 `src/core/core_json_internal.{h,c}`；不引入任何新的第三方依赖。
- `Lunivect::UI`（`deps: ["render2d", "text", "animation"]`，隐含 `core`）：不依赖 `platform` 或 `app`。
- `Lunivect::App`（`deps: ["platform", "ui"]`）：天然同时拥有 `LnvPlatform` 与 `LnvUi`，负责 macOS 全局 `NSMenu` 自动桥接与窗口内 `MenuBar` 协调。
- **零新增模块依赖边**（无需为此新增 ADR）。全部新增公共符号初始标注 `@stability experimental`，与 `RFC-0023` / `RFC-0026` 一致，由 Phase R `TR-ADR-01` 统一决定转正范围；对已有 `stable` 结构体（`LnvCommandDesc`）的扩展严格遵守 `RFC-0021` §4.2 尾部 `size` 追加规则，零 ABI 破坏。

### 0.3 明确不做（留 1.1，另写 RFC）

- **插件动态加载**（共享库发现、ABI 隔离、沙箱与生命周期管理）；
- **嵌入式脚本语言**（Lua / Python / JS 脚本主机与命令/界面脚本绑定）；
- 远程/云端配置同步与多进程设置热监听（1.0 仅提供本地进程内原子读写与显式重载）。

---

## 1. 命令作为唯一来源（Command as Single Source of Truth）

### 1.1 设计原则

菜单项、工具栏按钮、命令面板条目、快捷键调度器与 macOS `NSMenu` 桥接层**均只引用命令名（或 `LnvCommand` 句柄）**，绝不各自拷贝一份显示文字、图标或启用/勾选状态。应用只需在命令层修改一次状态（`enabled`、`checked`、`label`、`icon_name` 或键位覆盖），所有已绑定的工作台控件与原生菜单通过统一监听器同步刷新。

### 1.2 `LnvCommandDesc` 尾部向后兼容扩展（`include/lunivect/ui.h`）

在 `include/lunivect/ui.h:344` 既有的 `LnvCommandDesc`（首字段 `uint32_t size`）末尾追加 5 个可选字段，实现侧经 `LNV_DESC_HAS(desc, LnvCommandDesc, <field>)` 读取；旧 ABI 调用方传入原结构体大小时自动取默认值（`NULL` / `false`），`specs/abi-1.0.json` 中已有字段偏移完全不变：

```c
#define LNV_UI_MAX_COMMANDS          4096u
#define LNV_UI_MAX_COMMAND_LISTENERS 64u
#define LNV_UI_MAX_COMMAND_STR_BYTES 256u

typedef struct LnvCommandDesc {
    uint32_t size;
    const char *name;                 /* "file.save"; unique within its scope (1..256B UTF-8, no control chars) */
    const char *label;                /* display text; may contain '&' mnemonic (0..256B UTF-8) */
    LnvShortcut shortcut;             /* default primary shortcut; key 0 = none */
    LnvNode scope;                    /* {0} = whole UI; otherwise active while focus is inside scope */
    LnvCommandFn execute;
    void *user;
    /* ---- RFC-0028 §1 tail extensions (read via LNV_DESC_HAS; @stability experimental) ---- */
    const char *icon_name;            /* default NULL; built-in/theme icon name (<= 128B UTF-8, copied) */
    bool checkable;                   /* default false; toggle/radio command */
    bool checked;                     /* default false; initial checked state (ignored when !checkable) */
    const char *radio_group;          /* default NULL; non-NULL mutually-exclusive group in same scope (<= 128B) */
    const char *category;             /* default NULL; display category e.g. "File"/"View" (<= 128B, copied) */
} LnvCommandDesc;
```

- **校验规则**：
  - `radio_group != NULL && radio_group[0] != '\0'` 但 `checkable == false` → 返回 `LNV_ERR_INVALID_ARGUMENT`；
  - `name`、`label`、`icon_name`、`radio_group`、`category` 任一包含非法 UTF-8、控制字符（`< 0x20`）或超出字节上限（`name`/`label` `<= 256B`，`icon_name`/`radio_group`/`category` `<= 128B`）→ 返回 `LNV_ERR_INVALID_ARGUMENT` / `LNV_ERR_LIMIT_EXCEEDED`；
  - 命令总数超过 `LNV_UI_MAX_COMMANDS` → 返回 `LNV_ERR_LIMIT_EXCEEDED`；
  - 同一 `(scope, radio_group)` 内新创建的命令若 `checked == true`，自动将同组其余命令置 `checked = false` 并发出 `LNV_COMMAND_CHANGE_CHECKED` 通知。
- `lnv_command_desc_default()` 同步初始化新尾字段为 `NULL` / `false`。

### 1.3 状态变更、查询、枚举与监听 API（`include/lunivect/ui.h` 或 `ui_workbench.h`，`@stability experimental`）

```c
typedef uint32_t LnvCommandChangeFlags;
#define LNV_COMMAND_CHANGE_CREATED   0x01u
#define LNV_COMMAND_CHANGE_DESTROYED 0x02u
#define LNV_COMMAND_CHANGE_ENABLED   0x04u
#define LNV_COMMAND_CHANGE_CHECKED   0x08u
#define LNV_COMMAND_CHANGE_LABEL     0x10u
#define LNV_COMMAND_CHANGE_ICON      0x20u
#define LNV_COMMAND_CHANGE_SHORTCUT  0x40u /* emitted when keymap overrides change effective chord */

typedef uint64_t LnvCommandListenerId;

typedef struct LnvCommandInfo {
    uint32_t size;                    /* = sizeof(LnvCommandInfo) */
    LnvCommand handle;
    const char *name;                 /* borrowed until next command mutation or destroy on owner-thread */
    const char *label;                /* borrowed; "" if unset */
    const char *icon_name;            /* borrowed; NULL if unset */
    const char *radio_group;          /* borrowed; NULL if unset */
    const char *category;             /* borrowed; NULL if unset */
    LnvNode scope;
    LnvShortcut default_shortcut;
    bool enabled;
    bool checkable;
    bool checked;
} LnvCommandInfo;

LNV_INLINE LnvCommandInfo lnv_command_info_default(void);

typedef void (*LnvCommandListenerFn)(LnvUi *ui, LnvCommand command,
                                     LnvCommandChangeFlags changed, void *user);

/**
 * Set checked state of a checkable command. For radio-grouped commands, setting `checked == true`
 * atomically unchecks siblings in the same `(scope, radio_group)` and notifies listeners.
 * @thread owner-thread
 * @ownership Borrows `ui`.
 * @return LNV_OK, LNV_ERR_INVALID_ARGUMENT, LNV_ERR_STALE_HANDLE, LNV_ERR_PRECONDITION (!checkable or
 *         called during layout/draw), or LNV_ERR_WRONG_THREAD.
 * @stability experimental
 */
LNV_API LnvResult lnv_ui_command_set_checked(LnvUi *ui, LnvCommand command, bool checked);

/**
 * Query whether `command` is valid, checkable, and currently checked.
 * @thread owner-thread
 * @ownership Pure query.
 * @return true if valid, checkable, and checked; false otherwise.
 * @stability experimental
 */
LNV_API bool lnv_ui_command_is_checked(const LnvUi *ui, LnvCommand command);

/**
 * Update display label of `command` (UTF-8 <= 256B, deep-copied) and emit LNV_COMMAND_CHANGE_LABEL.
 * @thread owner-thread
 * @ownership Borrows `ui` and `label_utf8`.
 * @return LNV_OK, LNV_ERR_INVALID_ARGUMENT, LNV_ERR_LIMIT_EXCEEDED, LNV_ERR_STALE_HANDLE,
 *         LNV_ERR_PRECONDITION (layout/draw), LNV_ERR_OUT_OF_MEMORY, or LNV_ERR_WRONG_THREAD.
 * @stability experimental
 */
LNV_API LnvResult lnv_ui_command_set_label(LnvUi *ui, LnvCommand command, const char *label_utf8);

/**
 * Update icon name of `command` (`NULL` clears; UTF-8 <= 128B, deep-copied) and emit LNV_COMMAND_CHANGE_ICON.
 * @thread owner-thread
 * @ownership Borrows `ui` and `icon_name`.
 * @return LNV_OK, LNV_ERR_INVALID_ARGUMENT, LNV_ERR_LIMIT_EXCEEDED, LNV_ERR_STALE_HANDLE,
 *         LNV_ERR_PRECONDITION (layout/draw), LNV_ERR_OUT_OF_MEMORY, or LNV_ERR_WRONG_THREAD.
 * @stability experimental
 */
LNV_API LnvResult lnv_ui_command_set_icon(LnvUi *ui, LnvCommand command, const char *icon_name);

/**
 * Snapshot metadata and current state of `command` into `*out_info` (within `out_info->size`).
 * @thread owner-thread
 * @ownership Borrows `ui`; string pointers in `*out_info` are borrowed until next command mutation/destroy.
 * @return LNV_OK, LNV_ERR_INVALID_ARGUMENT, LNV_ERR_STALE_HANDLE, or LNV_ERR_WRONG_THREAD.
 * @stability experimental
 */
LNV_API LnvResult lnv_ui_command_get_info(const LnvUi *ui, LnvCommand command, LnvCommandInfo *out_info);

/**
 * Return the total number of live registered commands in `ui`.
 * @thread owner-thread
 * @ownership Pure query.
 * @return Live command count (0 on NULL or wrong thread).
 * @stability experimental
 */
LNV_API uint32_t lnv_ui_command_count(const LnvUi *ui);

/**
 * Enumerate live command handles in stable registration order.
 * Passing `out_commands == NULL && cap == 0` queries `*out_total` only.
 * @thread owner-thread
 * @ownership Borrows `ui`; writes up to `cap` handles into `out_commands` and total live count into `*out_total`.
 * @return LNV_OK, LNV_ERR_INVALID_ARGUMENT, or LNV_ERR_WRONG_THREAD.
 * @stability experimental
 */
LNV_API LnvResult lnv_ui_command_enumerate(const LnvUi *ui, LnvCommand *out_commands,
                                           uint32_t cap, uint32_t *out_total);

/**
 * Subscribe to command registry lifecycle and state changes (single source of truth fan-out).
 * @thread owner-thread
 * @ownership Borrows `ui`; caller keeps `user` valid until removed or `ui` destroyed.
 *            Writes non-zero `*out_id` (0 on error).
 * @return LNV_OK, LNV_ERR_INVALID_ARGUMENT, LNV_ERR_LIMIT_EXCEEDED (>64 listeners),
 *         LNV_ERR_PRECONDITION (layout/draw), LNV_ERR_OUT_OF_MEMORY, or LNV_ERR_WRONG_THREAD.
 * @stability experimental
 */
LNV_API LnvResult lnv_ui_command_add_listener(LnvUi *ui, LnvCommandListenerFn fn, void *user,
                                              LnvCommandListenerId *out_id);

/**
 * Unsubscribe a command listener. Unknown/zero ID is a no-op; safe to call reentrantly from inside a listener.
 * @thread owner-thread
 * @ownership Borrows `ui`.
 * @stability experimental
 */
LNV_API void lnv_ui_command_remove_listener(LnvUi *ui, LnvCommandListenerId id);
```

- **重入与现有函数联动**：
  - 既有 `lnv_ui_command_set_enabled` 同样触发 `LNV_COMMAND_CHANGE_ENABLED`；`lnv_ui_command_create` 触发 `CREATED`；`lnv_ui_command_destroy` 触发 `DESTROYED`（监听器内 `handle` 仍可由 `get_info` 只读查询一次或传回句柄标识，随后回收）；
  - 所有监听器在升高 `ui->callback_depth` 后调用（遵循 `src/ui/ui_internal.h` 既有延迟销毁与重入规则）；监听器内增删监听或销毁命令安全无 UAF。

---

## 2. 统一声明式菜单模型、`MenuBar` 与 macOS `NSMenu` 自动桥接

### 2.1 设计目标

应用只描述**一棵菜单树（`LnvMenuModel`）**，叶节点绑定命令名：

- **Windows / Linux**：渲染为窗口内 `MenuBar` 控件（支持 `Alt` 助记键、方向键、F10、鼠标划过切换与完整屏幕阅读器角色）；
- **macOS**：`LnvApp` 自动将其翻译为 `RFC-0026` §7 的 `LnvAppMenuItem` 树（含 2026-12-20 勘误新增的 `SERVICES`、`WINDOW_MENU`、`HELP_MENU`、`TOGGLE_FULLSCREEN` 角色），调用 `lnv_platform_set_app_menu`，并监听 `LnvUi` 命令状态变化做增量 `lnv_platform_app_menu_set_item_state` 更新。

### 2.2 `LnvMenuModel` 公共 API（`include/lunivect/ui_workbench.h`，`@stability experimental`）

为保持 `Lunivect::UI` 零依赖 `Lunivect::Platform`，`mac_role` 字段使用 `uint32_t`（数值严格对齐 `RFC-0026` §7.3 `LnvAppMenuRole` `0u..19u`，在 `tests/app/` 以静态断言锁死等价）：

```c
typedef struct LnvMenuModel LnvMenuModel;

typedef uint32_t LnvMenuModelItemKind;
#define LNV_MENU_MODEL_COMMAND   0u /* binds `command_name` (or OS-handled mac_role) */
#define LNV_MENU_MODEL_SUBMENU   1u /* nested submenu with `children[0..child_count-1]` */
#define LNV_MENU_MODEL_SEPARATOR 2u

typedef uint32_t LnvMenuPlatformMask;
#define LNV_MENU_PLAT_ALL     0u   /* visible on all desktop platforms */
#define LNV_MENU_PLAT_WINDOWS 0x1u
#define LNV_MENU_PLAT_LINUX   0x2u
#define LNV_MENU_PLAT_MACOS   0x4u

#define LNV_MENU_MODEL_MAX_TOP_MENUS   32u
#define LNV_MENU_MODEL_MAX_DEPTH       8u
#define LNV_MENU_MODEL_MAX_ITEMS       512u
#define LNV_MENU_MODEL_MAX_LABEL_BYTES 256u

typedef struct LnvMenuModelItem {
    LnvMenuModelItemKind kind;
    const char *command_name;         /* COMMAND: target command name (NULL only if OS-handled mac_role) */
    const char *label_utf8;           /* SUBMENU: required; COMMAND: optional override (NULL = command label) */
    uint32_t mac_role;                /* 0 = NONE; matches RFC-0026 §7 LnvAppMenuRole 0..19 */
    LnvMenuPlatformMask platform_mask;/* 0 = all platforms */
    const struct LnvMenuModelItem *children;
    uint32_t child_count;
} LnvMenuModelItem;

/**
 * Create an immutable-snapshot declarative menu model by validating and deep-copying `top_menus`.
 * Top-level items must all be `LNV_MENU_MODEL_SUBMENU`. Validates depth (<=8), total items (<=512),
 * UTF-8/label limits (<=256B), and mac_role constraints (SERVICES/WINDOW_MENU/HELP_MENU on SUBMENU
 * only, <=1 each; TOGGLE_FULLSCREEN on COMMAND only).
 * @thread owner-thread (of `ctx`)
 * @ownership Caller owns `*out_model` (NULL on error); destroy with lnv_menu_model_destroy.
 *            All input strings and arrays are deep-copied before return.
 * @return LNV_OK, LNV_ERR_INVALID_ARGUMENT, LNV_ERR_LIMIT_EXCEEDED, LNV_ERR_OUT_OF_MEMORY, or LNV_ERR_WRONG_THREAD.
 * @stability experimental
 */
LNV_API LnvResult lnv_menu_model_create(LnvContext *ctx, const LnvMenuModelItem *top_menus,
                                        uint32_t count, LnvMenuModel **out_model);

/**
 * Atomically replace all items in `model` and increment its internal revision counter.
 * On any validation or OOM error, previous items remain intact.
 * @thread owner-thread
 * @ownership Borrows `model` and `top_menus` (deep-copied before return).
 * @return LNV_OK, LNV_ERR_INVALID_ARGUMENT, LNV_ERR_LIMIT_EXCEEDED, LNV_ERR_OUT_OF_MEMORY, or LNV_ERR_WRONG_THREAD.
 * @stability experimental
 */
LNV_API LnvResult lnv_menu_model_set_items(LnvMenuModel *model, const LnvMenuModelItem *top_menus,
                                           uint32_t count);

/**
 * Destroy `model` (NULL-safe). Must outlive any `MenuBar` or `LnvApp` binding, or unbind automatically
 * via internal weak/observer teardown before freeing.
 * @thread owner-thread
 * @ownership Consumes `model`.
 * @stability experimental
 */
LNV_API void lnv_menu_model_destroy(LnvMenuModel *model);
```

- **动态命令解析规则**：`LNV_MENU_MODEL_COMMAND` 每次打开菜单、焦点切换或命令表变更时按 `lnv_ui_find_command(ui, command_name, focused_or_root)` 解析：
  - 匹配到命令：显示文本取 `label_utf8 != NULL ? label_utf8 : cmd.label`（自动解析 `&` 助记键；`&&` 转义为字面 `&`），图标取 `cmd.icon_name`，快捷键文本取键位系统（§4）当前生效快捷键（含两段连按显示如 `Ctrl+K, Ctrl+C`），启用态取 `cmd.enabled`，勾选态取 `cmd.checkable`/`cmd.checked`（含单选圆点样式）；
  - 未注册或不在当前焦点作用域内：条目仍可见但自动呈现为禁用态（`enabled == false`），点击无操作，绝不崩溃；
  - 仅用于 macOS OS 直连角色（如 `HIDE`/`SERVICES`）且 `command_name == NULL` 的条目，在 Windows/Linux `MenuBar` 中自动过滤（同时自动折叠相邻/首尾多余分隔符）。

### 2.3 窗口内 `MenuBar` 控件（`LNV_WIDGET_MENU_BAR`、`LNV_ROLE_MENU_BAR = 38u`）

- **元数据（`metadata/widgets/MenuBar.json`，归入 `LNV_WIDGETS_PRO`）**：
  - 属性：`autoHideOnNativeAppMenu`（`Bool`，默认 `true`——由 `LnvApp` 在 `caps_ex.app_menu == true` 的 macOS 上自动置折叠隐藏，见 OQ-2）；`showMnemonics`（`Enum`: `auto`［按 `Alt` 时显示下划线，Windows 标准］/ `always` / `never`，默认 `auto`）。
  - 控件函数：
    ```c
    /**
     * Bind or clear (`model == NULL`) the declarative menu model rendered by `menu_bar`.
     * @thread owner-thread
     * @ownership Borrows `ui` and `model` (`model` must outlive binding or be cleared before destroy).
     * @return LNV_OK, LNV_ERR_INVALID_ARGUMENT, LNV_ERR_STALE_HANDLE, LNV_ERR_PRECONDITION (layout/draw),
     *         LNV_ERR_OUT_OF_MEMORY, or LNV_ERR_WRONG_THREAD.
     * @stability experimental
     */
    LNV_API LnvResult lnv_menu_bar_set_model(LnvUi *ui, LnvNode menu_bar, const LnvMenuModel *model);
    ```
- **键盘与交互契约**：
  - `Alt`（单独按下并抬起，无其他键或指针点击介入）或 `F10`：激活菜单栏并高亮首项顶层菜单，记录先前的 `previous_focus`；再次 `Alt`/`F10` 或 `Esc` 退出菜单栏并将焦点归还 `previous_focus`；
  - `Alt+<助记字母>`（ASCII 大小写不敏感，且 **IME 组合期间严格禁用**）：直接展开对应顶层下拉菜单并高亮首条可用项；子菜单展开期间直接按子项助记字母触发/展开该项；
  - `Left`/`Right` 在顶层菜单间循环切换（RTL 布局自动镜像 `Left`/`Right` 方向）；下拉菜单展开时 `Up`/`Down` 跳过分隔符循环移动，`Right`（RTL 为 `Left`）展开嵌套子菜单，`Left`（RTL 为 `Right`）关闭当前子菜单或切到上一顶层菜单；`Enter`/`Space` 执行绑定命令并关闭全部弹层、归还焦点；
  - 菜单展开态下，鼠标悬停至另一顶层菜单项时自动无缝切换下拉菜单；
  - 复用既有 `Menu` 弹层与焦点保护机制（`callback_depth` 升高，命令回调中销毁节点或更换模型安全）。
- **无障碍语义映射（`include/lunivect/ui.h`）**：
  - 新增 `#define LNV_ROLE_MENU_BAR 38u`（Windows UIA 映射 `UIA_MenuBarControlTypeId`）；
  - 顶层菜单项以虚拟子项暴露为 `LNV_ROLE_MENU_ITEM`（`20u`），带 `LNV_SEM_STATE_EXPANDED` 与 `LNV_SEM_ACTION_EXPAND`/`COLLAPSE`；下拉弹层复用 `LNV_ROLE_MENU`（`19u`）、`LNV_ROLE_MENU_ITEM`（`20u`，含 `CHECKED`/`DISABLED` 与快捷键 `value_text`）及 `LNV_ROLE_SEPARATOR`（`21u`）。

### 2.4 `LnvApp` 自动桥接（`include/lunivect/app.h`，`@stability experimental`）

```c
/**
 * Attach an application-wide declarative menu model to `app`.
 * - On macOS (`caps_ex.app_menu == true`): automatically translates `model` + active window's `LnvUi`
 *   commands & primary keymap bindings into `lnv_platform_set_app_menu`, incrementally pushes command
 *   enabled/checked updates via `lnv_platform_app_menu_set_item_state`, and dispatches
 *   `LNV_EVENT_APP_MENU_ACTIVATED` once to the matching command (respecting RFC-0026 §7.1 target_window_id
 *   and focus/document version guards).
 * - On Windows / Linux: binds `model` to each UI window's MenuBar (auto-created top bar or explicit
 *   MenuBar node, see OQ-2).
 * Passing `model == NULL` unbinds and restores default macOS menu / clears MenuBar.
 * @thread app-thread
 * @ownership Borrows `app` and `model` (`model` must outlive binding or be cleared before destroy).
 * @return LNV_OK, LNV_ERR_INVALID_ARGUMENT, LNV_ERR_PRECONDITION (inside callback),
 *         LNV_ERR_OUT_OF_MEMORY, LNV_ERR_WRONG_THREAD, or platform error.
 * @stability experimental
 */
LNV_API LnvResult lnv_app_set_menu_model(LnvApp *app, const LnvMenuModel *model);
```

- **两段连按与 macOS `NSMenu` 快捷键衔接**：macOS `NSMenuItem` 原生仅支持单段快捷键；若命令当前生效绑定为两段连按（如 `Cmd+K Cmd+C`），桥接层在 `LnvAppMenuItem::shortcut` 传 `{ LNV_KEY_UNKNOWN, 0u }`（不交给 AppKit 截获第一段），由 `LnvUi` 的两段连按状态机（§4）统一处理，保证行为在三平台完全一致且零冲突。

---

## 3. `ToolBar` 与 `StatusBar`

### 3.1 `ToolBar`（`LNV_WIDGET_TOOL_BAR`、`LNV_ROLE_TOOL_BAR = 39u`）

- **硬上限**：`LNV_TOOLBAR_MAX_ITEMS = 128u`。
- **元数据（`metadata/widgets/ToolBar.json`，归入 `LNV_WIDGETS_PRO`）**：
  - 属性：`orientation`（`horizontal` / `vertical`，默认 `horizontal`）、`displayMode`（`iconOnly` / `textOnly` / `iconTextBeside` / `iconTextBelow`，默认 `iconOnly`）、`iconSize`（`Float`，默认 `16.0`，范围 `[12.0, 48.0]`）、`overflowEnabled`（`Bool`，默认 `true`）。
- **C API（`include/lunivect/ui_workbench.h`，`@stability experimental`）**：
  ```c
  #define LNV_TOOLBAR_MAX_ITEMS 128u

  typedef uint32_t LnvToolBarItemKind;
  #define LNV_TOOLBAR_ITEM_COMMAND   0u /* binds command_name; inherits label/icon/enabled/checked/shortcut */
  #define LNV_TOOLBAR_ITEM_SEPARATOR 1u
  #define LNV_TOOLBAR_ITEM_SPACER    2u /* flexible spacer pushing following items to far end */
  #define LNV_TOOLBAR_ITEM_CUSTOM    3u /* detached LnvNode child (e.g. search TextField / ComboBox) */

  typedef uint32_t LnvToolBarDisplayMode;
  #define LNV_TOOLBAR_DISPLAY_ICON_ONLY        0u
  #define LNV_TOOLBAR_DISPLAY_TEXT_ONLY        1u
  #define LNV_TOOLBAR_DISPLAY_ICON_TEXT_BESIDE 2u
  #define LNV_TOOLBAR_DISPLAY_ICON_TEXT_BELOW  3u

  typedef struct LnvToolBarItemDesc {
      LnvToolBarItemKind kind;
      const char *command_name;     /* COMMAND only (1..256B UTF-8) */
      const char *tooltip_utf8;     /* optional override; NULL uses command label + effective shortcut */
      LnvNode custom_node;          /* CUSTOM only; detached node owned by ToolBar on LNV_OK */
      bool hide_in_overflow;        /* CUSTOM only: true = hide when overflowing; false = move into popup */
  } LnvToolBarItemDesc;

  /**
   * Atomically replace all items of `tool_bar`. On error, previous items remain intact and any
   * `custom_node` entries remain caller-owned.
   * @thread owner-thread
   * @ownership Borrows `ui` and `items`; takes ownership of `custom_node` children ONLY on LNV_OK.
   * @return LNV_OK, LNV_ERR_INVALID_ARGUMENT, LNV_ERR_LIMIT_EXCEEDED, LNV_ERR_STALE_HANDLE,
   *         LNV_ERR_PRECONDITION (layout/draw), LNV_ERR_OUT_OF_MEMORY, or LNV_ERR_WRONG_THREAD.
   * @stability experimental
   */
  LNV_API LnvResult lnv_tool_bar_set_items(LnvUi *ui, LnvNode tool_bar,
                                           const LnvToolBarItemDesc *items, uint32_t count);
  ```
- **溢出菜单与键盘/无障碍**：
  - 布局宽度（纵向为高度）不足以容纳全部条目时，尾部自动显示溢出按钮（`>>`，使用内置矢量 chevron 图标），点击或按 `Enter`/`Space` 展开标准 `Menu` 弹层呈现被溢出的命令项（完整保留勾选态、启用态、图标与快捷键提示）；
  - 采用 roving tabindex：`Tab` 进入/离开工具栏，`Left`/`Right`（纵向 `Up`/`Down`）、`Home`/`End` 在条目与溢出按钮间移动；
  - 无障碍角色：`LNV_ROLE_TOOL_BAR = 39u`（Windows UIA `UIA_ToolBarControlTypeId`），内部条目暴露 `LNV_ROLE_BUTTON` / `LNV_ROLE_CHECKBOX` / `LNV_ROLE_SEPARATOR`。

### 3.2 `StatusBar`（`LNV_WIDGET_STATUS_BAR`、`LNV_ROLE_STATUS_BAR = 40u`）

- **硬上限**：`LNV_STATUS_BAR_MAX_SECTIONS = 32u`，`LNV_STATUS_BAR_MAX_TEXT_BYTES = 512u`，`LNV_STATUS_BAR_MAX_ID_BYTES = 64u`。
- **元数据（`metadata/widgets/StatusBar.json`，归入 `LNV_WIDGETS_PRO`）**：
  - 属性：`height`（默认 `24.0` DIP）、`liveRegion`（`off` / `polite`，默认 `polite` 供无障碍播报瞬态消息）。
- **C API（`include/lunivect/ui_workbench.h`，`@stability experimental`）**：
  ```c
  #define LNV_STATUS_BAR_MAX_SECTIONS   32u
  #define LNV_STATUS_BAR_MAX_TEXT_BYTES 512u
  #define LNV_STATUS_BAR_MAX_ID_BYTES   64u

  typedef uint32_t LnvStatusSectionKind;
  #define LNV_STATUS_SECTION_TEXT     0u /* plain text label (e.g. cursor Ln/Col, chord hint) */
  #define LNV_STATUS_SECTION_COMMAND  1u /* clickable command trigger (e.g. UTF-8 / LF / branch) */
  #define LNV_STATUS_SECTION_PROGRESS 2u /* compact progress bar (determinate 0..1 or indeterminate) + label */
  #define LNV_STATUS_SECTION_CUSTOM   3u /* detached custom LnvNode */

  typedef uint32_t LnvStatusSectionAlign;
  #define LNV_STATUS_ALIGN_START 0u      /* left in LTR, right in RTL */
  #define LNV_STATUS_ALIGN_END   1u      /* right in LTR, left in RTL */

  typedef struct LnvStatusSectionDesc {
      const char *section_id;        /* unique stable key (1..64B UTF-8) */
      LnvStatusSectionKind kind;
      LnvStatusSectionAlign align;
      const char *text_utf8;         /* initial text (<= 512B; optional) */
      const char *command_name;      /* COMMAND only */
      const char *tooltip_utf8;      /* optional <= 256B */
      LnvNode custom_node;           /* CUSTOM only */
      float min_width_dip;           /* >= 0; 0 = fit content */
      float max_width_dip;           /* 0 = unbounded */
      float flex;                    /* >= 0; stretch weight */
      int32_t priority;              /* higher priority kept longer when bar shrinks */
      bool visible;                  /* default true */
  } LnvStatusSectionDesc;

  /**
   * Atomically configure all sections of `status_bar`. Rejects duplicate `section_id`, non-finite
   * widths/flex, or limits exceeded without mutating existing sections.
   * @thread owner-thread
   * @ownership Borrows `ui` and `sections`; takes ownership of `custom_node` ONLY on LNV_OK.
   * @return LNV_OK, LNV_ERR_INVALID_ARGUMENT, LNV_ERR_LIMIT_EXCEEDED, LNV_ERR_STALE_HANDLE,
   *         LNV_ERR_PRECONDITION (layout/draw), LNV_ERR_OUT_OF_MEMORY, or LNV_ERR_WRONG_THREAD.
   * @stability experimental
   */
  LNV_API LnvResult lnv_status_bar_set_sections(LnvUi *ui, LnvNode status_bar,
                                                const LnvStatusSectionDesc *sections, uint32_t count);

  /**
   * Update text of an existing TEXT / COMMAND / PROGRESS section without rebuilding the bar.
   * @thread owner-thread
   * @ownership Borrows `ui`, `section_id`, and `text_utf8` (deep-copied).
   * @return LNV_OK, LNV_ERR_INVALID_ARGUMENT, LNV_ERR_NOT_FOUND, LNV_ERR_LIMIT_EXCEEDED,
   *         LNV_ERR_STALE_HANDLE, LNV_ERR_PRECONDITION (layout/draw), LNV_ERR_OUT_OF_MEMORY, or LNV_ERR_WRONG_THREAD.
   * @stability experimental
   */
  LNV_API LnvResult lnv_status_bar_set_text(LnvUi *ui, LnvNode status_bar,
                                            const char *section_id, const char *text_utf8);

  /**
   * Update progress state of a `LNV_STATUS_SECTION_PROGRESS` section (`value_0_1` clamped to [0,1];
   * NaN/Inf rejected with LNV_ERR_INVALID_ARGUMENT).
   * @thread owner-thread
   * @ownership Borrows `ui` and `section_id`.
   * @return LNV_OK, LNV_ERR_INVALID_ARGUMENT, LNV_ERR_NOT_FOUND, LNV_ERR_PRECONDITION,
   *         LNV_ERR_STALE_HANDLE, or LNV_ERR_WRONG_THREAD.
   * @stability experimental
   */
  LNV_API LnvResult lnv_status_bar_set_progress(LnvUi *ui, LnvNode status_bar,
                                                const char *section_id, float value_0_1,
                                                bool indeterminate, bool visible);

  /**
   * Toggle visibility of an existing section.
   * @thread owner-thread
   * @ownership Borrows `ui` and `section_id`.
   * @return LNV_OK, LNV_ERR_INVALID_ARGUMENT, LNV_ERR_NOT_FOUND, LNV_ERR_PRECONDITION,
   *         LNV_ERR_STALE_HANDLE, or LNV_ERR_WRONG_THREAD.
   * @stability experimental
   */
  LNV_API LnvResult lnv_status_bar_set_visible(LnvUi *ui, LnvNode status_bar,
                                               const char *section_id, bool visible);
  ```
- **窄窗口降级与无障碍**：总宽不足时，按 `priority` 从低到高依次隐藏可折叠分区（同优先级隐藏靠后项），文本区采用省略号截断；无障碍角色 `LNV_ROLE_STATUS_BAR = 40u`（Windows UIA `UIA_StatusBarControlTypeId`）。

---

## 4. 键位系统与两段连按（`LnvKeymap`）

### 4.1 键位模型与两段连按状态机

- **两段连按（Chord）**：支持单段（如 `Primary+S`）与两段连按（如 `Primary+K Primary+C`）：
  - `LnvKeyChord { LnvShortcut first; LnvShortcut second; }`；`second.key == LNV_KEY_UNKNOWN` 表示单段，否则为两段连按。
  - 首段非空快捷键若为非功能键，推荐包含修饰键；无修饰单键仅在非文本焦点或显式上下文允许时生效，且**输入法组合期间严格抑制全部键位匹配**。
- **IME 组合抑制（强制不变量）**：
  - 当 `LnvUi` 当前存在活跃 IME 组合串（`TEXT_EDITING` 非空）时，键位调度器**绝不匹配或消费任何单段/两段快捷键**；若在 `PENDING_CHORD` 状态期间收到 `TEXT_EDITING`（进入 IME 组合），立即取消待定连按并回到 `IDLE`。
- **连按状态机**：
  - `IDLE` → 收到 `KEY_DOWN` 匹配至少一个当前有效上下文中的两段连按首段（且无冲突单段或精确命中首段前缀）：进入 `PENDING_CHORD`，记录 `pending_first` 并通过 UI 内部定时器设置超时（默认 `1500 ms`，可配 `200..10000 ms`，零忙等），发出 `LNV_UI_EVENT_KEY_CHORD_PENDING`（供 `StatusBar` 提示 `"Ctrl+K pressed. Waiting for second key..."`）；
  - `PENDING_CHORD` 下：
    1. 纯修饰键（`Ctrl`/`Shift`/`Alt`/`Super`）不取消也不推进状态；
    2. `Escape` 立即取消回 `IDLE` 并消费 `Escape`；
    3. 命中某活跃绑定的 `second` → 回 `IDLE`，消费该按键，同步执行对应 `LnvCommand`（若启用）；
    4. 其他任意非修饰键 → 回 `IDLE` 并消费该按键（防止误按连按第二键意外输入字符），发出 `LNV_UI_EVENT_KEY_CHORD_CANCELLED`；
    5. 超时、窗口失焦、焦点切换至其他窗口或进入 IME 组合 → 静默取消回 `IDLE`。
- **分层覆盖与冲突检测**：
  - 生效绑定由 **默认层**（来自 `LnvCommandDesc::shortcut` 与 `lnv_ui_keymap_set_default`）叠加 **用户覆盖层**（`bind_user` 新增/覆盖、`unbind_user` 显式解绑默认快捷键）合成；修改覆盖层会向关联命令发送 `LNV_COMMAND_CHANGE_SHORTCUT`，MenuBar/ToolBar/CommandPalette/macOS `NSMenu` 自动刷新快捷键文本。
  - **冲突查询**同时识别两类冲突：
    1. `LNV_KEY_CONFLICT_EXACT`：同一或重叠上下文中两条命令绑定相同 `LnvKeyChord`；
    2. `LNV_KEY_CONFLICT_PREFIX`：单段快捷键 `A` 与两段连按 `A B` 在同一或重叠上下文中冲突（会导致 `A` 无法即时触发或 `A B` 永不可达）。

### 4.2 公共 C API（`include/lunivect/ui_workbench.h`，`@stability experimental`）

```c
#define LNV_KEYMAP_MAX_JSON_BYTES    (256u * 1024u)
#define LNV_KEYMAP_MAX_BINDINGS      2048u
#define LNV_KEYMAP_MAX_JSON_DEPTH    8u
#define LNV_KEYMAP_MAX_KEY_STR_BYTES 64u
#define LNV_KEYMAP_MAX_CONTEXT_BYTES 128u

typedef struct LnvKeyChord {
    LnvShortcut first;                /* key == LNV_KEY_UNKNOWN means unbound */
    LnvShortcut second;               /* key == LNV_KEY_UNKNOWN means single-stroke */
} LnvKeyChord;

typedef uint32_t LnvKeybindingOrigin;
#define LNV_KEYBINDING_DEFAULT       0u
#define LNV_KEYBINDING_USER_OVERRIDE 1u
#define LNV_KEYBINDING_USER_UNBIND   2u

typedef uint32_t LnvKeyConflictKind;
#define LNV_KEY_CONFLICT_EXACT  1u    /* identical chord in overlapping context */
#define LNV_KEY_CONFLICT_PREFIX 2u    /* single stroke collides with two-chord prefix */

typedef struct LnvKeybindingConflict {
    LnvKeyConflictKind kind;
    LnvKeyChord existing_chord;
    char command_name[LNV_UI_MAX_COMMAND_STR_BYTES];
    char when_context[LNV_KEYMAP_MAX_CONTEXT_BYTES];
} LnvKeybindingConflict;

typedef struct LnvKeyChordEventArgs {
    LnvKeyChord pending;              /* first filled, second empty */
    bool cancelled;                   /* true on timeout/mismatch/Esc */
} LnvKeyChordEventArgs;

/**
 * Configure two-chord timeout in milliseconds (valid range [200, 10000]; default 1500).
 * @thread owner-thread
 * @ownership Borrows `ui`.
 * @return LNV_OK, LNV_ERR_INVALID_ARGUMENT, or LNV_ERR_WRONG_THREAD.
 * @stability experimental
 */
LNV_API LnvResult lnv_ui_keymap_set_chord_timeout_ms(LnvUi *ui, uint32_t timeout_ms);

/**
 * Bind a user override `chord` for `command_name` (optional `when_context`, NULL = global).
 * Emits `LNV_COMMAND_CHANGE_SHORTCUT` on matching live commands.
 * @thread owner-thread
 * @ownership Borrows `ui`, `command_name`, and `when_context` (deep-copied).
 * @return LNV_OK, LNV_ERR_INVALID_ARGUMENT, LNV_ERR_LIMIT_EXCEEDED, LNV_ERR_PRECONDITION (layout/draw),
 *         LNV_ERR_OUT_OF_MEMORY, or LNV_ERR_WRONG_THREAD.
 * @stability experimental
 */
LNV_API LnvResult lnv_ui_keymap_bind_user(LnvUi *ui, const char *command_name,
                                          LnvKeyChord chord, const char *when_context);

/**
 * Explicitly unbind `command_name` in user layer (suppresses its default shortcut without modifying
 * command registration).
 * @thread owner-thread
 * @ownership Borrows `ui`, `command_name`, and `when_context`.
 * @return LNV_OK, LNV_ERR_INVALID_ARGUMENT, LNV_ERR_LIMIT_EXCEEDED, LNV_ERR_PRECONDITION,
 *         LNV_ERR_OUT_OF_MEMORY, or LNV_ERR_WRONG_THREAD.
 * @stability experimental
 */
LNV_API LnvResult lnv_ui_keymap_unbind_user(LnvUi *ui, const char *command_name,
                                            const char *when_context);

/**
 * Remove user overrides for `command_name` (`NULL` resets ALL user overrides back to defaults).
 * @thread owner-thread
 * @ownership Borrows `ui` and `command_name`.
 * @return LNV_OK, LNV_ERR_INVALID_ARGUMENT, LNV_ERR_PRECONDITION, or LNV_ERR_WRONG_THREAD.
 * @stability experimental
 */
LNV_API LnvResult lnv_ui_keymap_reset_user(LnvUi *ui, const char *command_name);

/**
 * Query effective primary chord for `command_name` in `when_context` (NULL = global).
 * @thread owner-thread
 * @ownership Borrows `ui`; writes `*out_chord` and optional `*out_origin`.
 * @return LNV_OK, LNV_ERR_INVALID_ARGUMENT, LNV_ERR_NOT_FOUND (unbound), or LNV_ERR_WRONG_THREAD.
 * @stability experimental
 */
LNV_API LnvResult lnv_ui_keymap_get_effective(const LnvUi *ui, const char *command_name,
                                              const char *when_context, LnvKeyChord *out_chord,
                                              LnvKeybindingOrigin *out_origin);

/**
 * Find all exact and prefix conflicts for `chord` in `when_context`.
 * Passing `out == NULL && cap == 0` queries `*out_total` only.
 * @thread owner-thread
 * @ownership Borrows `ui`; writes up to `cap` entries into `out` and total count into `*out_total`.
 * @return LNV_OK, LNV_ERR_INVALID_ARGUMENT, or LNV_ERR_WRONG_THREAD.
 * @stability experimental
 */
LNV_API LnvResult lnv_ui_keymap_find_conflicts(const LnvUi *ui, LnvKeyChord chord,
                                               const char *when_context,
                                               LnvKeybindingConflict *out, uint32_t cap,
                                               uint32_t *out_total);

/**
 * Format `chord` into platform-idiomatic UTF-8 text (e.g. "Ctrl+K, Ctrl+C" or "Cmd+K, Cmd+C").
 * `buf == NULL || cap == 0` queries required bytes (excluding NUL) in `*out_len`.
 * @thread owner-thread
 * @ownership Borrows `ui`; writes NUL-terminated UTF-8 into `buf`.
 * @return LNV_OK, LNV_ERR_INVALID_ARGUMENT, LNV_ERR_LIMIT_EXCEEDED, or LNV_ERR_WRONG_THREAD.
 * @stability experimental
 */
LNV_API LnvResult lnv_ui_keymap_format_chord(const LnvUi *ui, LnvKeyChord chord,
                                             char *buf, size_t cap, size_t *out_len);

/**
 * Serialize user keymap overrides as versioned UTF-8 JSON (`{"version":1,"bindings":[...]}`).
 * Replaces `out_json` atomically on LNV_OK; leaves `out_json` untouched on failure.
 * @thread owner-thread
 * @ownership Borrows `ui` and `out_json`.
 * @return LNV_OK, LNV_ERR_INVALID_ARGUMENT, LNV_ERR_LIMIT_EXCEEDED, LNV_ERR_OUT_OF_MEMORY, or LNV_ERR_WRONG_THREAD.
 * @stability experimental
 */
LNV_API LnvResult lnv_ui_keymap_save_json(const LnvUi *ui, LnvStrBuf *out_json);

/**
 * Parse and atomically replace user keymap overrides from untrusted UTF-8 JSON.
 * Reuses `core_json_internal` with strict limits (`<= 256 KiB`, depth `<= 8`, bindings `<= 2048`,
 * duplicate object keys rejected, unknown `version != 1` rejected, malformed key strings rejected).
 * On any failure, existing user bindings remain 100% unchanged.
 * @thread owner-thread
 * @ownership Borrows `ui` and `json[0..len)`.
 * @return LNV_OK, LNV_ERR_INVALID_ARGUMENT, LNV_ERR_INVALID_DATA, LNV_ERR_LIMIT_EXCEEDED,
 *         LNV_ERR_PRECONDITION (layout/draw), LNV_ERR_OUT_OF_MEMORY, or LNV_ERR_WRONG_THREAD.
 * @stability experimental
 */
LNV_API LnvResult lnv_ui_keymap_load_json(LnvUi *ui, const char *json, size_t len);
```

- **不可信输入与 Fuzz**：新增 `tests/fuzz/fuzz_keymap_json.c`（调用 `lnv_ui_keymap_load_json` 并在成功时验证 `save_json` 往返与冲突查询不崩溃、零内存泄漏），纳入 `ci.yml` 60 s 冒烟与 G-07 目标列表。

---

## 5. `CommandPalette`（命令面板与异步可扩展数据源）

### 5.1 定位与交互模型

- 弹出式搜索面板（默认 `Ctrl/Cmd+Shift+P` 唤起），内置**命令提供方**（直接读取 `LnvUi` 命令表 + 键位系统），同时允许应用注册最多 `LNV_PALETTE_MAX_PROVIDERS = 16u` 个自定义提供方（按前缀分派，如 `""` / `">"` 匹配命令、`"@"` 匹配符号、`":"` 跳转地址/行号、`"#"` 工作区全局符号）。
- **模糊匹配算法（确定性、无正则回溯）**：
  - UTF-8 安全大小写折叠（ASCII + 基本拉丁，保持单次线性扫描 $O(n + m)$，杜绝 ReDoS）；
  - 评分权重：连续匹配加分 > 词首边界（空格、`.`、`_`、`/`、驼峰大写）加分 > 靠前位置加分 > 较短候选加分；并列时按注册顺序确定性排序；
  - 返回最多 `LNV_PALETTE_MAX_HIGHLIGHT_SPANS = 32u` 组 UTF-8 字节高亮区间供 UI 渲染强调色。
- **大数据源异步与 `epoch` 丢弃过期结果（复用 `TableView` 排序模式）**：
  - 每次查询文本变更，面板在 UI 线程递增单调 `uint64_t query_epoch` 并以 `memory_order_release` 写入内部 `LnvAtomicU64 cancel_epoch`；
  - 同步调用提供方的 `query(user, query_utf8, query_len, query_epoch, cancel_epoch, max_results)`；
  - 小数据源直接在 `query` 内同步调用 `lnv_command_palette_submit_results(..., query_epoch, ..., /*is_final=*/true)`；
  - 大数据源（如百万级反汇编符号表）将搜索作业投递至 `LnvJobExecutor`，工作线程周期性检查 `lnv_atomic_u64_load_acquire(cancel_epoch) != query_epoch` 协作取消，完成后通过 `lnv_app_wake` / 队列在 UI 线程调用 `lnv_command_palette_submit_results`（见 OQ-3）；
  - 若 `query_epoch != current_query_epoch` 或提供方已注销或面板已关闭，`submit_results` 返回 `LNV_OK` 且 `*out_accepted = false`，静默丢弃过期结果。

### 5.2 公共 C API（`include/lunivect/ui_workbench.h`，`@stability experimental`）

```c
#define LNV_PALETTE_MAX_PROVIDERS       16u
#define LNV_PALETTE_MAX_PREFIX_BYTES    16u
#define LNV_PALETTE_MAX_QUERY_BYTES     256u
#define LNV_PALETTE_MAX_RESULTS         200u
#define LNV_PALETTE_MAX_HIGHLIGHT_SPANS 32u
#define LNV_PALETTE_MAX_ITEM_TEXT_BYTES 512u

typedef uint64_t LnvPaletteProviderId;

typedef struct LnvTextByteSpan {
    uint32_t start;                   /* UTF-8 byte offset within label_utf8 */
    uint32_t len;                     /* UTF-8 byte length */
} LnvTextByteSpan;

typedef struct LnvPaletteItem {
    uint64_t item_id;                 /* provider-defined stable ID */
    const char *label_utf8;           /* primary text (1..512B UTF-8, copied) */
    const char *detail_utf8;          /* optional secondary text/category/address (<= 512B) */
    const char *shortcut_utf8;        /* optional right-aligned shortcut/badge (<= 64B) */
    const char *icon_name;            /* optional icon name (<= 128B) */
    int32_t score;                    /* higher ranks first */
    const LnvTextByteSpan *highlights;/* optional highlight spans (<= 32) */
    uint32_t highlight_count;
    bool enabled;                     /* false = shown dimmed, Enter ignored */
} LnvPaletteItem;

typedef void (*LnvPaletteQueryFn)(void *user, const char *query_utf8, size_t query_len,
                                  uint64_t query_epoch, const LnvAtomicU64 *cancel_epoch,
                                  uint32_t max_results);
typedef void (*LnvPaletteExecuteFn)(void *user, uint64_t item_id);

typedef struct LnvPaletteProviderDesc {
    uint32_t size;                    /* = sizeof(LnvPaletteProviderDesc) */
    const char *prefix_utf8;          /* e.g. "@", ":", "#" ("" = default mixed mode; unique per palette) */
    const char *placeholder_utf8;     /* optional search input placeholder when prefix active */
    LnvPaletteQueryFn query;          /* required */
    LnvPaletteExecuteFn execute;      /* required */
    void *user;
} LnvPaletteProviderDesc;

LNV_INLINE LnvPaletteProviderDesc lnv_palette_provider_desc_default(void);

/**
 * Open `command_palette` as a top-centered dismissible overlay on `viewport` (`LNV_VIEWPORT_MAIN`
 * or active floating viewport), optionally pre-filling `initial_query_utf8` (e.g. "@" or NULL).
 * Saves current focus for automatic restoration on Esc/dismiss.
 * @thread owner-thread
 * @ownership Borrows `ui` and `initial_query_utf8`.
 * @return LNV_OK, LNV_ERR_INVALID_ARGUMENT, LNV_ERR_LIMIT_EXCEEDED, LNV_ERR_STALE_HANDLE,
 *         LNV_ERR_PRECONDITION (layout/draw), LNV_ERR_OUT_OF_MEMORY, or LNV_ERR_WRONG_THREAD.
 * @stability experimental
 */
LNV_API LnvResult lnv_command_palette_open(LnvUi *ui, LnvNode palette, LnvViewportId viewport,
                                           const char *initial_query_utf8);

/**
 * Close `palette`, bump `cancel_epoch` to cancel in-flight async queries, and restore prior focus.
 * @thread owner-thread
 * @ownership Borrows `ui`.
 * @return LNV_OK, LNV_ERR_INVALID_ARGUMENT, LNV_ERR_STALE_HANDLE, LNV_ERR_PRECONDITION, or LNV_ERR_WRONG_THREAD.
 * @stability experimental
 */
LNV_API LnvResult lnv_command_palette_close(LnvUi *ui, LnvNode palette);

/**
 * Register a custom sync/async data provider on `palette`. Rejects duplicate `prefix_utf8` or >16 providers.
 * @thread owner-thread
 * @ownership Borrows `ui` and `desc` (`desc->user` remains caller-owned until unregistered or palette destroyed).
 * @return LNV_OK, LNV_ERR_INVALID_ARGUMENT, LNV_ERR_ALREADY_EXISTS, LNV_ERR_LIMIT_EXCEEDED,
 *         LNV_ERR_STALE_HANDLE, LNV_ERR_PRECONDITION, LNV_ERR_OUT_OF_MEMORY, or LNV_ERR_WRONG_THREAD.
 * @stability experimental
 */
LNV_API LnvResult lnv_command_palette_add_provider(LnvUi *ui, LnvNode palette,
                                                   const LnvPaletteProviderDesc *desc,
                                                   LnvPaletteProviderId *out_id);

/**
 * Unregister a custom provider and bump `cancel_epoch` so stale results are ignored. Safe if unknown/0.
 * @thread owner-thread
 * @ownership Borrows `ui`.
 * @stability experimental
 */
LNV_API void lnv_command_palette_remove_provider(LnvUi *ui, LnvNode palette, LnvPaletteProviderId id);

/**
 * Submit sync or async query results for `(provider_id, query_epoch)`.
 * If `query_epoch` is stale or `provider_id` is no longer active, discards cleanly (returns `LNV_OK`,
 * `*out_accepted = false`). Deep-copies all item strings/spans (capped at `LNV_PALETTE_MAX_RESULTS`).
 * @thread owner-thread
 * @ownership Borrows `ui` and `items[0..count-1]`; writes optional `*out_accepted`.
 * @return LNV_OK, LNV_ERR_INVALID_ARGUMENT, LNV_ERR_LIMIT_EXCEEDED, LNV_ERR_STALE_HANDLE,
 *         LNV_ERR_PRECONDITION (layout/draw), LNV_ERR_OUT_OF_MEMORY, or LNV_ERR_WRONG_THREAD.
 * @stability experimental
 */
LNV_API LnvResult lnv_command_palette_submit_results(LnvUi *ui, LnvNode palette,
                                                     LnvPaletteProviderId provider_id,
                                                     uint64_t query_epoch,
                                                     const LnvPaletteItem *items, uint32_t count,
                                                     bool is_final, bool *out_accepted);
```

- **重入与生命周期**：
  - 用户按 `Enter` 或点击条目时，面板**先关闭弹层并归还焦点**，随后在 `callback_depth` 保护下调用 `execute(user, item_id)`（或执行内置 `LnvCommand`），因此在执行回调内重新打开面板、销毁窗口或切换面板完全安全；
  - 销毁 `palette` 节点前原子递增 `cancel_epoch`，确保工作线程无 UAF；`cancel_epoch` 的内存仅随 `LnvUi`（或独立引用计数取消令牌，若 OQ-3 需要跨 `palette` 销毁存活）释放——明确约束：为杜绝 `palette` 销毁后工作线程悬空读 `cancel_epoch`，`palette` 内部持有小型原子引用计数取消块（仅 16 字节：`LnvAtomicU32 refs; LnvAtomicU64 epoch;`），或者要求调用方在移除提供方/销毁 `palette` 前通过 `LnvJobGroup` 等待在途工作线程结束（**两者同时文档化并推荐后者 `lnv_job_group_wait`，与 `TableView` 一致**）。

---

## 6. 文档级撤销栈（`LnvUndoStack`）

### 6.1 能力契约

- **合并（Coalescing）**：相邻两条命令若具有相同的非零 `merge_id`、且**未跨越干净状态标记、未跨越事务分组边界、未被显式 `seal_merge`**，则调用 `existing->try_merge(existing_user, incoming_user, &new_memory_bytes)`；返回 `true` 时销毁 `incoming` 载荷、更新总内存统计，不新增栈项（适合连续滑块拖动、连续字符键入、节点拖拽微调）。
- **事务分组（Grouping / Macro）**：支持 `begin_group` / `end_group` / `abort_group`（最多嵌套 `LNV_UNDO_MAX_GROUP_DEPTH = 16u`）。分组内多条子命令对外表现为单个原子撤销/重做单元；`abort_group` 按逆序对组内已压入命令执行 `undo` 并释放，回滚到分组开始前状态；分组打开期间禁止调用 `undo`/`redo`/`set_clean`/`clear`（返回 `LNV_ERR_PRECONDITION`）。
- **干净状态标记（Clean State）**：`set_clean` 将当前光标记录为已保存点 `clean_index`；压入新命令、撤销越过 `clean_index` 或因内存上限淘汰 `clean_index` 均使 `is_clean` 变为 `false`；撤销/重做精确回到 `clean_index` 时 `is_clean` 自动恢复 `true` 并触发变更回调（与文档标签未保存圆点联动）。
- **内存与条数上限**：默认 `max_bytes = 64 MiB`（可配 `>= 4 KiB`）、`max_entries = 4096u`（可配 `>= 1u`）；压入后超限时从最旧历史条目起依次淘汰并调用 `destroy`；单条命令自身 `memory_bytes > max_bytes` 时拒绝压入（返回 `LNV_ERR_LIMIT_EXCEEDED`，不截断已有历史）。

### 6.2 与输入控件自带撤销（`TextField` / `TextArea`）的关系（强制规则）

| 场景 | 控件 `undoMode` | `Ctrl/Cmd+Z` / `Ctrl/Cmd+Y` 与 macOS `UNDO`/`REDO` 归属 | 理由 |
|---|---|---|---|
| 对话框、属性面板输入框、搜索框、命令面板输入框 | `LNV_TEXT_UNDO_LOCAL`（默认） | 仅由该输入控件自身内置撤销缓冲处理并消费，**绝不触发**文档级 `LnvUndoStack` | 改属性过滤框或弹窗标题时撤销不应撤销主文档操作，杜绝“双撤销” |
| `TextArea` / `CodeEditor` 作为主文档编辑器 | `LNV_TEXT_UNDO_EXTERNAL`（显式开启） | 禁用控件私有撤销缓冲，按键与编辑菜单统一路由到文档级 `LnvCommand("edit.undo"/"edit.redo")` → `LnvUndoStack`；编辑回调将增量文本修改封装为带 `merge_id` 的命令压栈 | 文本编辑与文档级其他操作（如重命名符号、加注释、改元数据）共享统一撤销历史与脏标记 |
| 非文本控件（`Canvas`、`GraphView`、`TreeView`、`DockSpace` 等） | 不适用 | 直接路由到当前活动文档的 `LnvUndoStack` | 符合 IDA / Qt `QUndoStack` 桌面工作台直觉 |

`TextField` / `TextArea` 后续可在元数据中新增可选 `undoMode` 属性（默认 `local`，不影响任何既有测试与行为）。

### 6.3 公共 C API（`include/lunivect/core/undo.h`，见 OQ-1，`@stability experimental`）

```c
typedef struct LnvUndoStack LnvUndoStack;

#define LNV_UNDO_MAX_GROUP_DEPTH  16u
#define LNV_UNDO_MAX_LABEL_BYTES  256u
#define LNV_UNDO_DEFAULT_MAX_BYTES   (64u * 1024u * 1024u)
#define LNV_UNDO_DEFAULT_MAX_ENTRIES 4096u

typedef uint32_t LnvUndoPushFlags;
#define LNV_UNDO_PUSH_EXECUTE         0u   /* call redo() on push; if redo() fails, do not push */
#define LNV_UNDO_PUSH_ALREADY_APPLIED 0x1u /* mutation already applied; record without calling redo() */

typedef struct LnvUndoCommandVtbl {
    uint32_t size;                    /* = sizeof(LnvUndoCommandVtbl) */
    LnvResult (*redo)(void *cmd_user);
    LnvResult (*undo)(void *cmd_user);
    /* Optional: absorb `incoming_user` into `existing_user`; write updated size to `*inout_bytes`. */
    bool (*try_merge)(void *existing_user, void *incoming_user, size_t *inout_bytes);
    /* Required if cmd_user owns resources: called on eviction, redo-truncation, abort, clear, destroy. */
    void (*destroy)(void *cmd_user, const LnvAllocator *allocator);
} LnvUndoCommandVtbl;

typedef struct LnvUndoCommandDesc {
    uint32_t size;                    /* = sizeof(LnvUndoCommandDesc) */
    const LnvUndoCommandVtbl *vtbl;   /* required; must outlive stack (typically static const) */
    void *cmd_user;                   /* ownership transfers to stack on push (or destroyed on fail if flag clear) */
    const char *label_utf8;           /* <= 256B UTF-8, deep-copied */
    uint64_t merge_id;                /* 0 = never merge */
    size_t memory_bytes;              /* caller-estimated payload footprint */
    LnvUndoPushFlags flags;
} LnvUndoCommandDesc;

typedef struct LnvUndoStateSnapshot {
    uint32_t size;
    uint32_t count;
    uint32_t index;                   /* next redo slot; 0 = at bottom */
    size_t used_bytes;
    bool can_undo;
    bool can_redo;
    bool is_clean;
    const char *undo_label;           /* borrowed during listener / until next mutation; NULL if !can_undo */
    const char *redo_label;           /* borrowed during listener / until next mutation; NULL if !can_redo */
} LnvUndoStateSnapshot;

typedef void (*LnvUndoListenerFn)(LnvUndoStack *stack, const LnvUndoStateSnapshot *state, void *user);

typedef struct LnvUndoStackDesc {
    uint32_t size;                    /* = sizeof(LnvUndoStackDesc) */
    size_t max_bytes;                 /* 0 = 64 MiB; minimum 4096 when non-zero */
    uint32_t max_entries;             /* 0 = 4096; minimum 1 */
} LnvUndoStackDesc;

LNV_INLINE LnvUndoStackDesc lnv_undo_stack_desc_default(void);
LNV_INLINE LnvUndoCommandDesc lnv_undo_command_desc_default(void);

/**
 * Create a document undo stack bound to `ctx`'s owner thread and allocator.
 * @thread owner-thread (of `ctx`)
 * @ownership Caller owns `*out_stack` (NULL on error); destroy with lnv_undo_stack_destroy.
 * @return LNV_OK, LNV_ERR_INVALID_ARGUMENT, LNV_ERR_OUT_OF_MEMORY, or LNV_ERR_WRONG_THREAD.
 * @stability experimental
 */
LNV_API LnvResult lnv_undo_stack_create(LnvContext *ctx, const LnvUndoStackDesc *desc,
                                        LnvUndoStack **out_stack);

/** Destroy `stack` and invoke `destroy` on every retained command. Accepts NULL. @thread owner-thread */
LNV_API void      lnv_undo_stack_destroy(LnvUndoStack *stack);

/**
 * Push a command onto `stack`. Takes ownership of `desc->cmd_user` ONLY on `LNV_OK` (on any error,
 * including `redo()` failure or `LNV_ERR_LIMIT_EXCEEDED`, caller retains ownership of `cmd_user` and
 * stack state is unchanged).
 * @thread owner-thread
 * @ownership Borrows `stack` and `desc`; transfers `desc->cmd_user` on LNV_OK.
 * @return LNV_OK, LNV_ERR_INVALID_ARGUMENT, LNV_ERR_LIMIT_EXCEEDED, LNV_ERR_PRECONDITION (reentrant
 *         push inside undo/redo), LNV_ERR_OUT_OF_MEMORY, LNV_ERR_WRONG_THREAD, or error from `redo()`.
 * @stability experimental
 */
LNV_API LnvResult lnv_undo_stack_push(LnvUndoStack *stack, const LnvUndoCommandDesc *desc);

/** Undo top command/group. On `undo()` error, cursor does not move. @thread owner-thread */
LNV_API LnvResult lnv_undo_stack_undo(LnvUndoStack *stack);

/** Redo next command/group. On `redo()` error, cursor does not move. @thread owner-thread */
LNV_API LnvResult lnv_undo_stack_redo(LnvUndoStack *stack);

/** Begin a transaction group (nestable up to depth 16). @thread owner-thread */
LNV_API LnvResult lnv_undo_stack_begin_group(LnvUndoStack *stack, const char *label_utf8);

/** Commit the innermost open transaction group. Empty group is a no-op. @thread owner-thread */
LNV_API LnvResult lnv_undo_stack_end_group(LnvUndoStack *stack);

/** Abort the innermost open group, undoing and destroying its commands in reverse order. @thread owner-thread */
LNV_API LnvResult lnv_undo_stack_abort_group(LnvUndoStack *stack);

/** Prevent the next push from merging with the current top entry. @thread owner-thread */
LNV_API void      lnv_undo_stack_seal_merge(LnvUndoStack *stack);

/** Mark the current cursor position as clean (saved). Forbidden inside an open group. @thread owner-thread */
LNV_API LnvResult lnv_undo_stack_set_clean(LnvUndoStack *stack);

/** Clear all history entries and reset clean state to true. Forbidden inside an open group. @thread owner-thread */
LNV_API LnvResult lnv_undo_stack_clear(LnvUndoStack *stack);

/** Snapshot current stack state into `*out_state`. @thread owner-thread */
LNV_API LnvResult lnv_undo_stack_state(const LnvUndoStack *stack, LnvUndoStateSnapshot *out_state);

/** Set or clear (`fn == NULL`) single change listener. @thread owner-thread */
LNV_API LnvResult lnv_undo_stack_set_listener(LnvUndoStack *stack, LnvUndoListenerFn fn, void *user);
```

---

## 7. 三层版本化设置存储（`LnvSettings`）

### 7.1 分层覆盖、版本与原子持久化契约

1. **三层优先级（由高到低）**：
   - `LNV_SETTINGS_LAYER_WORKSPACE`（当前打开项目/工作区覆盖，可随切换工程动态加载/卸载）；
   - `LNV_SETTINGS_LAYER_USER`（用户级配置）；
   - `LNV_SETTINGS_LAYER_DEFAULT`（代码注册的应用默认值，不写盘）。
   - 读取任一键按 `WORKSPACE -> USER -> DEFAULT` 解析；`unset` 某层键后自动显露下一层值。
2. **版本化 JSON 与迁移**：
   - 文件格式：`{"version":1,"schema_version":<uint32>,"values":{"editor.tabSize":4,"ui.theme":"dark",...}}`；
   - `version != 1`（例如未来高版本或非法值）视为不兼容/损坏文件，**绝不覆盖原文件**；
   - `schema_version < app_schema_version` 时，若提供了 `migrate` 回调则按顺序迁移内存表，不自动静默覆写磁盘（待用户下次显式 `save` 落盘）。
3. **原子写入（临时文件 + 刷盘 + 替换）**：
   - 序列化到目标文件**同目录**临时文件（`<path>.tmp.<pid>.<counter>`，避免跨文件系统 `EXDEV` 导致 `rename` 失败）；
   - 写完全部字节后刷盘（Windows：`FlushFileBuffers`；POSIX：`fsync` 文件 + best-effort `fsync` 父目录）；
   - 关闭句柄后原子替换目标文件（Windows：`MoveFileExW(..., MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)`；POSIX：`rename()`）；
   - 任一步失败时删除临时文件，**原有目标文件保持 100% 完整未受损**。
4. **损坏文件保留与回退默认值**：
   - `lnv_settings_load_file` 读取 `USER` 或 `WORKSPACE` 文件时，若 JSON 语法错误、含重复键、含非法 UTF-8/NaN/Inf、超硬上限或 `version != 1`：
     1. 将目标层内存原子清空（自动回退到下层 / `DEFAULT`）；
     2. **保留损坏磁盘文件**：优先将损坏文件备份/重命名为同目录 `<path>.corrupt.<epoch_sec>`（若备份路径已存在则追加序号 `.1`..`.99`；若无写权限则保持原文件不动，绝不截断/删除）；
     3. 填写 `LnvSettingsLoadReport`（`corrupt = true`、`fell_back_to_defaults = true`、`backup_path` 与诊断消息）并返回 **`LNV_ERR_INVALID_DATA`**，使应用能向用户弹出 `Toast` 提示恢复信息，同时应用继续以默认值正常运行；
   - 文件不存在（`ENOENT`）视为正常首次启动：目标层保持空（回退默认值），`report.file_missing = true`，返回 `LNV_OK`。
5. **不可信输入上限与 Fuzz**：
   - 复用 `core_json_internal.{h,c}`；硬上限：`LNV_SETTINGS_MAX_JSON_BYTES = 1 MiB`、`LNV_SETTINGS_MAX_KEYS = 2048u`、`LNV_SETTINGS_MAX_KEY_BYTES = 128u`、`LNV_SETTINGS_MAX_STRING_BYTES = 16 KiB`、`LNV_SETTINGS_MAX_ARRAY_ITEMS = 256u`、`LNV_SETTINGS_MAX_DEPTH = 8u`；
   - 新增 `tests/fuzz/fuzz_settings_json.c` 覆盖 `lnv_settings_load_json` 全部类型、重复键、超限与内存泄漏检查，纳入 `ci.yml` 与 G-07。

### 7.2 公共 C API（`include/lunivect/core/settings.h`，见 OQ-1，`@stability experimental`）

```c
typedef struct LnvSettings LnvSettings;

typedef uint32_t LnvSettingsLayer;
#define LNV_SETTINGS_LAYER_DEFAULT   0u
#define LNV_SETTINGS_LAYER_USER      1u
#define LNV_SETTINGS_LAYER_WORKSPACE 2u

typedef uint32_t LnvSettingType;
#define LNV_SETTING_NONE         0u
#define LNV_SETTING_BOOL         1u
#define LNV_SETTING_INT64        2u
#define LNV_SETTING_DOUBLE       3u
#define LNV_SETTING_STRING       4u
#define LNV_SETTING_STRING_ARRAY 5u

#define LNV_SETTINGS_MAX_JSON_BYTES   (1024u * 1024u)
#define LNV_SETTINGS_MAX_KEYS         2048u
#define LNV_SETTINGS_MAX_KEY_BYTES    128u
#define LNV_SETTINGS_MAX_STRING_BYTES (16u * 1024u)
#define LNV_SETTINGS_MAX_ARRAY_ITEMS  256u
#define LNV_SETTINGS_MAX_LISTENERS    64u

typedef uint64_t LnvSettingsListenerId;

typedef struct LnvSettingsLoadReport {
    uint32_t size;                    /* = sizeof(LnvSettingsLoadReport) */
    uint32_t loaded_schema_version;
    bool file_missing;                /* true when target path did not exist (normal first run) */
    bool corrupt;                     /* true when input failed parse/limits/version check */
    bool fell_back_to_defaults;       /* true when layer was cleared to fall back to lower layer/defaults */
    char backup_path[512];            /* NUL-terminated preserved corrupt-file path if backed up */
    char diagnostic[256];             /* short ASCII/UTF-8 error summary */
} LnvSettingsLoadReport;

typedef LnvResult (*LnvSettingsMigrateFn)(uint32_t from_schema_version, LnvSettingsLayer layer,
                                          LnvSettings *settings, void *user);
typedef void (*LnvSettingsListenerFn)(LnvSettings *settings, const char *key,
                                      LnvSettingsLayer effective_layer, void *user);

typedef struct LnvSettingsDesc {
    uint32_t size;                    /* = sizeof(LnvSettingsDesc) */
    uint32_t schema_version;          /* application schema version (>= 1; default 1) */
    LnvSettingsMigrateFn migrate;     /* optional migration callback */
    void *migrate_user;
} LnvSettingsDesc;

LNV_INLINE LnvSettingsDesc lnv_settings_desc_default(void);
LNV_INLINE LnvSettingsLoadReport lnv_settings_load_report_default(void);

/** Create a three-layer settings store bound to `ctx` owner-thread. @thread owner-thread */
LNV_API LnvResult lnv_settings_create(LnvContext *ctx, const LnvSettingsDesc *desc,
                                      LnvSettings **out_settings);
/** Destroy `settings` (NULL-safe). @thread owner-thread */
LNV_API void      lnv_settings_destroy(LnvSettings *settings);

/* Typed write APIs (set value in specified layer; DEFAULT allowed only for app defaults).
 * Rejects invalid key syntax, NaN/Inf double, invalid UTF-8, or size limits. */
LNV_API LnvResult lnv_settings_set_bool(LnvSettings *s, LnvSettingsLayer layer, const char *key, bool v);
LNV_API LnvResult lnv_settings_set_i64(LnvSettings *s, LnvSettingsLayer layer, const char *key, int64_t v);
LNV_API LnvResult lnv_settings_set_f64(LnvSettings *s, LnvSettingsLayer layer, const char *key, double v);
LNV_API LnvResult lnv_settings_set_string(LnvSettings *s, LnvSettingsLayer layer, const char *key, const char *utf8);
LNV_API LnvResult lnv_settings_set_string_array(LnvSettings *s, LnvSettingsLayer layer, const char *key,
                                                const char *const *items, uint32_t count);
/** Remove `key` from `layer` (revealing lower layer's value). @thread owner-thread */
LNV_API LnvResult lnv_settings_unset(LnvSettings *s, LnvSettingsLayer layer, const char *key);
/** Clear all keys in `layer` (e.g. when detaching a workspace). @thread owner-thread */
LNV_API LnvResult lnv_settings_clear_layer(LnvSettings *s, LnvSettingsLayer layer);

/* Effective read APIs (resolve WORKSPACE -> USER -> DEFAULT; return LNV_ERR_NOT_FOUND or type mismatch
 * LNV_ERR_INVALID_DATA if key holds a different type). */
LNV_API LnvSettingType lnv_settings_get_type(const LnvSettings *s, const char *key,
                                             LnvSettingsLayer *out_origin);
LNV_API LnvResult lnv_settings_get_bool(const LnvSettings *s, const char *key, bool *out_v);
LNV_API LnvResult lnv_settings_get_i64(const LnvSettings *s, const char *key, int64_t *out_v);
LNV_API LnvResult lnv_settings_get_f64(const LnvSettings *s, const char *key, double *out_v);
/** Copy effective UTF-8 string into caller buffer; insufficient cap returns LNV_ERR_LIMIT_EXCEEDED + `*out_len`. */
LNV_API LnvResult lnv_settings_get_string(const LnvSettings *s, const char *key,
                                          char *out_buf, size_t cap, size_t *out_len);
/** Query count or copy index-th string of a STRING_ARRAY. */
LNV_API LnvResult lnv_settings_get_string_array_count(const LnvSettings *s, const char *key, uint32_t *out_count);
LNV_API LnvResult lnv_settings_get_string_array_item(const LnvSettings *s, const char *key, uint32_t index,
                                                     char *out_buf, size_t cap, size_t *out_len);

/* JSON memory & atomic file persistence (USER or WORKSPACE layers only; DEFAULT returns INVALID_ARGUMENT). */
LNV_API LnvResult lnv_settings_load_json(LnvSettings *s, LnvSettingsLayer layer,
                                         const char *json, size_t len, LnvSettingsLoadReport *out_report);
LNV_API LnvResult lnv_settings_save_json(const LnvSettings *s, LnvSettingsLayer layer, LnvStrBuf *out_json);
LNV_API LnvResult lnv_settings_load_file(LnvSettings *s, LnvSettingsLayer layer,
                                         const char *path_utf8, LnvSettingsLoadReport *out_report);
LNV_API LnvResult lnv_settings_save_file(const LnvSettings *s, LnvSettingsLayer layer,
                                         const char *path_utf8);

/* Change subscription (`key_prefix == NULL` receives all effective changes). */
LNV_API LnvResult lnv_settings_add_listener(LnvSettings *s, const char *key_prefix,
                                            LnvSettingsListenerFn fn, void *user,
                                            LnvSettingsListenerId *out_id);
LNV_API void      lnv_settings_remove_listener(LnvSettings *s, LnvSettingsListenerId id);
```

---

## 8. 文档标签增强（`TabView` & `DockSpace`：未保存标记、固定与 MRU `Ctrl+Tab`）

### 8.1 未保存标记（Dirty Indicator）

- **`TabView`（`metadata/widgets/TabView.json`）**：在页面子节点上新增附加属性 `dirty`（`LNV_PROP_TAB_VIEW_DIRTY`，`Bool`，默认 `false`，`affects: ["render", "semantics"]`）；
- **`DockSpace`（`include/lunivect/ui_pro.h`）**：
  - `LnvDockPanelDesc`（`@stability experimental`，首字段 `size`）末尾可选追加 `bool pinned; bool dirty;`（默认 `false`，`LNV_DESC_HAS` 读取）；
  - 新增 `lnv_dock_space_set_panel_dirty(LnvUi *ui, LnvNode dock, const char *panel_id, bool dirty)` 与 `lnv_dock_space_is_panel_dirty(const LnvUi *ui, LnvNode dock, const char *panel_id, bool *out_dirty)`；
- **视觉与无障碍**：
  - 未保存标签在关闭位渲染高亮圆点（悬停时切换显示关闭 `×`，不可关闭或已固定标签在标题旁显示圆点），高对比度主题使用实心前景色；
  - 内置文案表（`RFC-0023` §8.3）追加 `LNV_UI_STR_TAB_MODIFIED`（默认 `"modified"`）与 `LNV_UI_STR_TAB_PINNED`（默认 `"pinned"`），无障碍语义树自动拼入标签 `description`，屏幕阅读器可读出“未保存/已固定”状态。

### 8.2 固定标签（Pinned Tabs）

- **`TabView`**：在页面子节点上新增附加属性 `pinned`（`LNV_PROP_TAB_VIEW_PINNED`，`Bool`，默认 `false`，`affects: ["measure", "arrange", "render", "semantics"]`）；
- **`DockSpace`**：新增 `lnv_dock_space_set_panel_pinned(LnvUi *ui, LnvNode dock, const char *panel_id, bool pinned)` 与 `lnv_dock_space_is_panel_pinned(const LnvUi *ui, LnvNode dock, const char *panel_id, bool *out_pinned)`；
- **布局与交互契约**：
  - 同一标签栏内，已固定标签始终按稳定顺序聚集在起始端（LTR 最左、RTL 最右），位于全部非固定标签之前；
  - 已固定标签采用紧凑宽度、显示图钉矢量图标，**抑制关闭按钮、中键关闭与 `Ctrl+W`/`Delete` 快捷键关闭**（必须先取消固定，或由应用显式调用 `remove_panel` / 分离节点）；
  - `DockSpace` 布局 JSON `version: 1` 在 `TABS` 对象中可选写出 `"pinned": ["panel_a", ...]`（向后兼容：旧版无该字段的 JSON 默认全部未固定；若某面板不存在则忽略；重复或非字符串数组元素返回 `LNV_ERR_INVALID_DATA`）。

### 8.3 MRU `Ctrl+Tab` / `Ctrl+Shift+Tab` 切换

- **切换模式属性（见 OQ-4）**：`TabView` 与 `DockSpace` 均新增 `tabSwitchMode` 属性（`Enum`: `linear` = `0` / `mru` = `1`）；
- **MRU 状态机（严格使用物理 `LNV_MOD_CTRL`，不使用 `LNV_MOD_PRIMARY`，与 `RFC-0023` §2.7 一致避免与 macOS `Cmd+Tab` 冲突）**：
  1. 维护每个 `TabView` / `DockSpace` 的最近使用有序列表 `mru[]`（索引 `0` 为当前活动页）；仅在标签被**提交激活**（点击、程序调用 `activate_panel`/`selectedIndex` 或松开 `Ctrl` 确认切换）时将目标提升至 `mru[0]`；
  2. 按下 `Ctrl+Tab` 进入 `MRU_CYCLING` 态：冻结本轮 `mru[]` 快照，步进游标至 `1`（正向；`Ctrl+Shift+Tab` 反向步进至 `count - 1`），预览目标标签（并可展示轻量 MRU 切换弹层列出顺序与脏/固定徽标）；
  3. 保持按住 `Ctrl` 连续按 `Tab` / `Shift+Tab` 按冻结快照逐项移动（不打乱快照顺序）；
  4. 松开 `Ctrl` 键：正式提交最终选中项，将其提升至 `mru[0]`，关闭弹层；
  5. 在按住 `Ctrl` 期间按 `Escape`（或窗口失焦）：取消切换，立即恢复至 `mru[0]` 原活动页，不改变 `mru[]` 顺序；
  6. 面板/页面被移除或禁用时自动从 `mru[]` 摘除；若处于 `MRU_CYCLING` 期间发生回调重入移除目标面板，安全取消切换并回落至首个有效页。

---

## 9. 错误码、硬上限与安全边界汇总

| 组件 | 核心硬上限 | 不可信输入 / Fuzz 目标 | 原子性与失败保证 |
|---|---|---|---|
| 命令系统 | 4,096 命令、64 监听器、字符串 ≤ 256B（icon/group/cat ≤ 128B） | — | 校验失败不修改命令表；监听器重入安全 |
| `LnvMenuModel` / `MenuBar` | 32 顶层、深度 8、总项 512、标签 ≤ 256B | — | `set_items` 全量校验与拷贝后再提交 |
| `ToolBar` / `StatusBar` | ToolBar ≤ 128 项；StatusBar ≤ 32 分区、文本 ≤ 512B | — | `set_items`/`set_sections` 失败不接管 `custom_node` |
| `LnvKeymap` | JSON ≤ 256 KiB、深度 8、2,048 条绑定、键串 ≤ 64B、上下文 ≤ 128B | **`fuzz_keymap_json`**（复用 `core_json_internal`） | 失败保持原用户键位不变；IME 组合严格不触发 |
| `CommandPalette` | 16 提供方、查询 ≤ 256B、结果 ≤ 200 项、高亮 ≤ 32 段、文本 ≤ 512B | — | 过期 `query_epoch` 静默丢弃；先关弹层再执行 |
| `LnvUndoStack` | 默认 64 MiB / 4,096 项、分组嵌套 ≤ 16、标签 ≤ 256B | — | `redo`/`undo` 失败不移动游标；`abort_group` 逆序回滚 |
| `LnvSettings` | JSON ≤ 1 MiB、深度 8、2,048 键、键 ≤ 128B、串 ≤ 16 KiB、数组 ≤ 256 项 | **`fuzz_settings_json`**（复用 `core_json_internal`） | 临时文件 + 刷盘 + 原子替换；损坏文件保留备份并回退默认值 |
| 文档标签（`TabView`/`DockSpace`） | 沿用 `LNV_DOCK_MAX_PANELS = 256u`、`LNV_DOCK_MAX_JSON_BYTES = 256 KiB` | 扩展既有 **`fuzz_dock_layout`** 覆盖 `"pinned"` | 固定标签拒关闭；`Esc` 取消 MRU 切换无状态污染 |

新增语义角色汇总（`include/lunivect/ui.h`）：
- `LNV_ROLE_MENU_BAR = 38u`
- `LNV_ROLE_TOOL_BAR = 39u`
- `LNV_ROLE_STATUS_BAR = 40u`

---

## 10. 测试与验证计划

1. **单元测试（全平台 + ASan/UBSan/LSan，零泄漏）**：
   - **命令与监听**：`LnvCommandDesc` 旧 `size` 向后兼容、单选组互斥切换、标签/图标变更扇出、监听器内重入销毁/退订；
   - **菜单模型与 `MenuBar`**：助记键 `&` 解析与 `&&` 转义、`Alt` / `F10` / 方向键 / RTL 镜像 / `Esc` 归还焦点、IME 组合期间 `Alt+F` 不劫持、macOS `NSMenu` 桥接（跨平台 `host` 后端 + macOS CI 真 `NSMenu` 校验 `SERVICES`/`WINDOW_MENU`/`HELP_MENU`/`TOGGLE_FULLSCREEN`、增量 `set_item_state` 不递增 `menu_epoch`、两段连按不注册给 AppKit）；
   - **`ToolBar` / `StatusBar`**：4 种显示模式、窄宽溢出至弹出菜单、roving tabindex、分区优先级折叠、进度条有限/不定态与 NaN 拒绝；
   - **键位系统**：两段连按命中/错误键取消/`Esc` 取消/超时取消/纯修饰键不取消、IME 组合严格抑制、用户覆盖与 `USER_UNBIND`、精确冲突与前缀冲突检测、JSON 往返与畸形/重复键原子回滚；
   - **`CommandPalette`**：确定性模糊评分与高亮区间、前缀切换提供方、**TSan 并发异步查询测试**（连续输入引发多次 `query_epoch` 推进，验证旧结果 100% 丢弃、工作线程取消且无数据竞争）、执行回调重入安全；
   - **`LnvUndoStack`**：合并（同 `merge_id`、跨越 `clean` 不合并、跨越分组/显式 `seal_merge` 不合并）、嵌套分组与 `abort_group` 逆序回滚、干净状态追踪（含淘汰越过 `clean` 变脏）、内存上限淘汰与单条超限拒绝、与 `TextField`/`TextArea` `local` vs `external` 撤销模式零双撤销回归；
   - **`LnvSettings`**：三层优先级与 `unset` 回落、版本迁移回调、原子写盘（模拟写入失败不破坏旧文件）、损坏文件保留 `.corrupt.*` 备份并回退默认值、只读目录不截断损坏文件、前缀监听器重入；
   - **文档标签**：脏圆点与无障碍 `description`、固定排序与拒绝中键/`Ctrl+W` 关闭、`"pinned"` JSON 往返、MRU `Ctrl+Tab` / `Ctrl+Shift+Tab` 冻结快照、松开 `Ctrl` 提交与 `Esc` 取消恢复、RTL 镜像。
2. **Fuzz 目标（接入 `ci.yml` 60 s 冒烟与 G-07）**：
   - `fuzz_keymap_json`（新增）；
   - `fuzz_settings_json`（新增）；
   - `fuzz_dock_layout`（扩充 `"pinned"` 语料）。
3. **四后端 Golden（D3D11 / D3D12 / Vulkan / Metal，含 Dark/Light × 100%/150% × RTL）**：
   - `ui_workbench_chrome`（`MenuBar` 展开下拉 + `ToolBar` 含溢出按钮 + `StatusBar` 含分区与进度条）；
   - `ui_command_palette`（带模糊高亮、分类、快捷键与异步加载态）；
   - `ui_doc_tabs`（脏圆点、固定图钉标签与 MRU 切换弹层）。
   - Metal 参考图在对应 PR 内取自 macOS CI 真实制品，绝不跨后端代用。
4. **Windows UIA 客户端测试**：验证 `MenuBar` / `ToolBar` / `StatusBar` 的 `ControlType`、扩展/折叠与脏/固定标签无障碍描述。

---

## 11. 实现拆分（每个 PR 一块，顺序清晰、可独立验收）

| PR 序号 | 建议任务 ID | 范围 | 依赖 | 交付与验收 |
|---|---|---|---|---|
| PR 1 | `T5-WB-01` | 命令扩展（`LnvCommandDesc` 尾字段、勾选/单选/标签/图标、枚举与监听）+ `LnvKeymap`（两段连按、用户覆盖、冲突查询、JSON 存取、`fuzz_keymap_json`） | `RFC-0028` Accepted | 单测 + IME 抑制回归 + `fuzz_keymap_json` + ABI 增量门禁通过 |
| PR 2 | `T5-WB-02` | `LnvMenuModel` + 窗口内 `MenuBar` 控件（`Alt`/`F10`/方向键/RTL/UIA）+ `LnvApp` macOS `NSMenu` 自动桥接（衔接 `RFC-0026` §7 含 4 新角色） | `T5-WB-01`、`T5-PLAT-01`（`NSMenu`） | 单测 + `host` & macOS CI 真 `NSMenu` 测试 + UIA 测试 + 四后端 Golden |
| PR 3 | `T5-WB-03` | `ToolBar`（4 种模式、溢出菜单、roving tabindex）+ `StatusBar`（分区、进度条、窄宽优先级折叠） | `T5-WB-01` | 单测 + UIA 测试 + 四后端 Golden（`ui_workbench_chrome`） |
| PR 4 | `T5-WB-04` | `CommandPalette`（内置命令模糊匹配与高亮、自定义前缀提供方、异步 `epoch` 丢弃与 TSan 测试） | `T5-WB-01` | 单测 + TSan 并发取消回归 + 四后端 Golden（`ui_command_palette`） |
| PR 5 | `T5-WB-05` | `LnvUndoStack`（合并、嵌套分组与中止、干净状态、内存上限、输入控件 `undoMode` 边界）+ `LnvSettings`（三层、版本迁移、原子写盘、坏文件备份与回退、`fuzz_settings_json`） | `RFC-0028` Accepted（可与 PR 2–4 并行） | 单测 + 崩溃/坏文件/双撤销回归 + `fuzz_settings_json` |
| PR 6 | `T5-WB-06` | 文档标签增强（`TabView` & `DockSpace` 未保存圆点、固定标签与 JSON `"pinned"`、MRU `Ctrl+Tab` 切换与弹层）+ Gallery Workbench 集成演示页 | `T5-UI-07`（已合入基础）、`T5-WB-02`–`05` | 单测 + `fuzz_dock_layout` 语料 + 四后端 Golden（`ui_doc_tabs`） |

> 注：PR 2 的 `MenuBar` 控件部分可独立于 `T5-PLAT-01` 的 macOS `NSMenu` 先合入，待 `NSMenu` 落地后再接通 `LnvApp` 的 macOS 翻译路径（非 macOS 与 `host` 后端可先测通）。

---

## 12. 开放问题（共 4 项，待架构审定）

### OQ-1：`LnvUndoStack` 与 `LnvSettings` 的模块归属（Core vs UI）

- **方案 A（推荐）**：将 `LnvUndoStack`（`include/lunivect/core/undo.h`）与 `LnvSettings`（`include/lunivect/core/settings.h`）放入 `Lunivect::Core`；将 `MenuBar`/`ToolBar`/`StatusBar`/`CommandPalette`/`LnvMenuModel`/`LnvKeymap` 放入 `Lunivect::UI`（新增 `include/lunivect/ui_workbench.h` + `ui.h` 中 `LnvCommandDesc` 尾扩展）；`lnv_app_set_menu_model` 放入 `include/lunivect/app.h`。
  - 优点：零 UI 依赖，无头工具/CLI/`Scene3D`/音频引擎/嵌入宿主均可复用撤销栈与原子三层设置；直接访问 `src/core/core_json_internal.h` 零新增依赖边。
- **方案 B**：全部 8 项均放在 `Lunivect::UI`（`include/lunivect/ui_workbench.h`），保持 `Lunivect::Core` 极简。
  - 缺点：非 UI 模块或命令行工具若需使用三层设置/撤销栈被迫拉入整个 UI/Render2D/Text 树。

### OQ-2：macOS 下 `lnv_app_set_menu_model` 对窗口内 `MenuBar` 的默认协调方式

- **方案 A（推荐）**：在 `LnvApp` 上调用 `lnv_app_set_menu_model(app, model)` 后，Windows/Linux 自动绑定并显示窗口内 `MenuBar`（若应用布局树中已显式放置 `MenuBar` 则绑定该节点，否则可选由窗口顶栏自动托管）；macOS 上自动同步至 `lnv_platform_set_app_menu` 并令 `MenuBar` 默认按 `autoHideOnNativeAppMenu = true` 折叠为 0 高度（应用可显式置 `false` 保留窗口内栏）。
  - 优点：真正兑现“应用只写一次菜单描述”，Windows/Linux/macOS 零 `#ifdef` 分支均符合本地桌面习惯。
- **方案 B**：`LnvApp` 仅负责在 macOS 同步 `NSMenu`，Windows/Linux 由应用显式创建 `MenuBar` 并在 macOS 自行判断隐藏。
  - 缺点：每个跨平台应用都要写平台判断与双份绑定样板。

### OQ-3：`CommandPalette` 大数据源异步结果提交的线程约束

- **方案 A（推荐）**：严格沿用 `TableView` 后台排序（`RFC-0023` §2.5）的单向线程模型——`lnv_command_palette_submit_results` 为 `@thread owner-thread`，工作线程检查 `const LnvAtomicU64 *cancel_epoch` 协作取消后，由应用/可选轻量无锁通道发回 UI 线程调用 `submit_results`（配合 `lnv_app_wake`）。
  - 优点：`LnvUi` 维持 100% 单线程零锁不变量（符合 `08-threading.md`），无隐藏锁竞争与死锁风险。
- **方案 B**：允许工作线程直接调用 `lnv_command_palette_submit_results`，在 `CommandPalette` 内部加互斥锁缓存并于下一帧 `lnv_ui_update` 排空。
  - 优点：调用方少写一步回投；缺点：首次在 `LnvUi` 节点内部引入跨线程互斥锁与节点销毁竞态复杂度。

### OQ-4：`TabView` 与 `DockSpace` 的 `Ctrl+Tab` 默认切换顺序与 MRU 弹层

- **方案 A（推荐）**：新增 `tabSwitchMode` 枚举属性（`LINEAR = 0` / `MRU = 1`）：`TabView` 默认 `LINEAR`（保持全部既有单测与表单页签习惯不变，文档型 `TabView` 显式设 `MRU`），`DockSpace` 面向工作台默认 `MRU`（仍可设回 `LINEAR`）；启用 `MRU` 时按住 `Ctrl` 连续 `Ctrl+Tab` 展示轻量 MRU 切换弹层、松开 `Ctrl` 提交、`Esc` 取消恢复原面板。
  - 优点：零破坏既有 `TabView` 行为，同时 `DockSpace` 开箱即具备 IDA / VS Code 级 MRU 体验。
- **方案 B**：`TabView` 与 `DockSpace` 统一默认 `LINEAR`，MRU 仅由应用显式开启，且 1.0 不绘制 MRU 切换弹层。
  - 缺点：工作台默认体验弱于主流 IDE，多面板切换缺乏视觉反馈。
