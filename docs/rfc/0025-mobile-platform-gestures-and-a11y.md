# RFC-0025：移动端平台层（Android / iOS）、多点触控手势与非 Windows 无障碍 API

- **状态**：Draft（待 Claude 审定；开放问题 OQ-1 至 OQ-4 见 §11）
- **任务编号**：`T7-RFC-01`（驱动 `T7-TOUCH-01`、`T7-AND-01`、`T7-IOS-01`、`T7-A11Y-01`、`T7-COMPAT-01`）
- **起草**：Neon（2026-12-20）
- **关联文档**：`docs/tasks/phase5-7-taskbook.md`（§2 第 8 项、§4.3）、`docs/architecture/10-platform.md`、`docs/architecture/11-cross-platform.md`、`docs/architecture/14-dependencies.md`、`docs/rfc/0002-platform-abstraction.md`、`docs/rfc/0008-text.md`、`docs/rfc/0011-ui.md`、`docs/rfc/0017-accessibility-and-semantics.md`、`docs/rfc/0023-phase5-pro-widgets-and-uia-richtext.md`、`docs/rfc/0026-desktop-integration-and-inspect.md`、`docs/adr/0020-gles3-and-gl33-backend.md`、`DECISIONS.md`（2026-12-05、2026-12-14、2026-12-20）
- **API 稳定度**：本 RFC 新增的全部公共符号在 1.0 期间标注 `@stability experimental`（按 `RFC-0021` §3 增量扩展既有头文件，不破坏 `specs/abi-1.0.json` 既有基线）

---

## 1. 背景与目标

Lunivect 1.0 已明确包含完整的 Android 适配、iOS 适配（Tier 2，CI 以 arm64 交叉编译 + iOS Simulator 验收）、多点触控手势与惯性滚动，以及 macOS `NSAccessibility` / iOS `VoiceOver` / Android `TalkBack` 三个非 Windows 原生无障碍桥接（`DECISIONS.md` 2026-12-14、2026-12-20）。

本 RFC 固定以下范围的架构决策、公共 C17/C++17 API 契约、生命周期不变量与可机检门禁：

1. **Android 平台后端**：AGDK `GameActivity` + `GameTextInput` 源码编译（NDK r30 + `c++_static`，最低 API 26）、16 KB ELF 页对齐门禁、Prefab AAR 打包；
2. **iOS 平台后端**：`UIKit` + `CAMetalLayer` + `UITextInput` + `AVAudioSession`、`PrivacyInfo.xcprivacy`、`XCFramework` + SwiftPM；
3. **跨移动平台统一模型**：表面销毁与设备丢失分离、单原生窗口与覆盖层约束、全面屏安全区与软键盘 insets 自动避让、返回手势（含预测性返回）、SAF / 安全作用域描述符文件访问、48 dp 触控目标与舒适密度、`AChoreographer` / `CADisplayLink` 高刷零空转节拍、屏幕方向与触觉反馈；
4. **多点触控手势与惯性滚动**（`T7-TOUCH-01`）：Pinch / Rotate / Swipe 手势事件与 `ScrollView`/`ListView` 触摸拖拽滑行；
5. **Android 系统字体与 SA 断行**：`AFontMatcher`（API 29+）+ `/system/etc/fonts.xml`（API 26–28）与 NDK ICU4C 断行（API 31+）；
6. **非 Windows 无障碍桥接**（`T7-A11Y-01`）：TalkBack、VoiceOver 与 macOS `NSAccessibility` 共用既有语义树（Linux `AT-SPI2` 延后 1.1）。

### 1.1 已锁定的前置架构决策（无需再议）

以下 10 条由架构师与负责人预先定案，本 RFC 直接将其展开为可实现契约：

1. **Android 宿主与构建**：采用 AGDK `GameActivity` 与 `GameTextInput` **源码**（Apache-2.0），以 **NDK r30 + `c++_static`** 编译（2026-12-05 已定），最低 **API 26**。
2. **表面销毁 ≠ 设备丢失**：`SURFACE_DESTROYED` 只释放交换链，GPU 设备与全部资源保留；回前台重建交换链。
3. **移动端单原生窗口**：弹出层、对话框、停靠浮动窗都在同一表面内覆盖显示；创建第二个窗口返回 `LNV_ERR_UNSUPPORTED`；`DockSpace` 在移动端不允许浮出。
4. **全面屏与软键盘 insets**：目标 API 35 起系统强制内容铺满屏幕，安全区、刘海、手势条与软键盘高度均通过 insets 上报；获得焦点的输入框自动滚到软键盘上方。
5. **返回手势**：`LNV_EVENT_BACK_REQUESTED`，支持预测性返回；UI 先用它关闭最上层弹出层，没有才交给应用。
6. **系统文件选择（SAF）**：打开和保存走系统文件选择器，返回 `content://` URI 而非路径；提供基于描述符的读写接口，禁止假装有 POSIX 文件路径。
7. **触控目标与默认密度**：触控目标最小 **48 dp**，移动端默认 `LNV_DENSITY_COMFORTABLE` 密度；桌面默认外观与密度不变。
8. **高刷新率不空转**：Android 用 `AChoreographer`（iOS 用 `CADisplayLink`）对齐 60 / 90 / 120 Hz，静止时不空转。
9. **无障碍共用语义树**：TalkBack、VoiceOver、macOS `NSAccessibility` 统一消费既有 `LnvUi` 语义树与增量事件队列。
10. **16 KB 页对齐门禁**：库与示例 APK 的全部原生 ELF 段按 16 KB 对齐，设为 CI 可检查门禁。

---

## 2. 平台后端标识、事件枚举与核心数据结构

所有新增枚举与常量采用追加式数值（不改动既有 `0x100..0x701` 与 `LNV_PLATFORM_BACKEND_0..2`）。

### 2.1 `include/lunivect/platform.h` 后端常量扩展

```c
#define LNV_PLATFORM_BACKEND_ANDROID 3u /* AGDK GameActivity + GameTextInput (Android) */
#define LNV_PLATFORM_BACKEND_IOS     4u /* UIKit + CAMetalLayer (iOS) */
```

- `LNV_PLATFORM_BACKEND_AUTO`（`0u`）在 Android 构建中选 `LNV_PLATFORM_BACKEND_ANDROID`，在 iOS 构建中选 `LNV_PLATFORM_BACKEND_IOS`，在桌面仍优先 SDL3（无 SDL3 时回退 `HOST`）。
- 在非对应平台上显式请求 `ANDROID` 或 `IOS` 后端返回 `LNV_ERR_UNSUPPORTED`。

### 2.2 `include/lunivect/core/event.h` 新增事件常量

不修改既有 `LnvEvent` 固定头部字段；新载荷放入 `LnvEvent::u` 既有尺寸预算内（不增大 `sizeof(LnvEvent)` 超过 ABI 断言上限，需同步核对 `tests/abi/test_abi_layout.c`）。

```c
/* App lifecycle & system navigation (0x103..0x108) */
#define LNV_EVENT_WILL_ENTER_BACKGROUND 0x103u /* pause audio/heavy work; save state */
#define LNV_EVENT_DID_ENTER_BACKGROUND  0x104u /* app is no longer visible */
#define LNV_EVENT_WILL_ENTER_FOREGROUND 0x105u /* app is about to become visible */
#define LNV_EVENT_DID_ENTER_FOREGROUND  0x106u /* app is active again */
#define LNV_EVENT_LOW_MEMORY            0x107u /* OS memory pressure; u.low_memory.level */
#define LNV_EVENT_BACK_REQUESTED        0x108u /* back button / predictive back gesture */

/* Surface & insets (0x210..0x212) */
#define LNV_EVENT_SURFACE_CREATED       0x210u /* native render surface ready/recreated */
#define LNV_EVENT_SURFACE_DESTROYED     0x211u /* native render surface detached (device kept!) */
#define LNV_EVENT_INSETS_CHANGED        0x212u /* safe area / cutout / gesture bar / IME insets */

/* Multi-touch / trackpad high-level gestures (0x410..0x412) */
#define LNV_EVENT_GESTURE_PINCH         0x410u /* 2-finger pinch zoom */
#define LNV_EVENT_GESTURE_ROTATE        0x411u /* 2-finger rotation */
#define LNV_EVENT_GESTURE_SWIPE         0x412u /* directional swipe */
```

事件载荷结构（值类型，无堆分配，归入 `LnvEvent::u`）：

```c
typedef enum LnvMemoryPressureLevel {
    LNV_MEM_PRESSURE_MODERATE = 0u,
    LNV_MEM_PRESSURE_HIGH     = 1u,
    LNV_MEM_PRESSURE_CRITICAL = 2u
} LnvMemoryPressureLevel;

typedef struct LnvLowMemoryEventData {
    uint32_t level; /* LnvMemoryPressureLevel */
} LnvLowMemoryEventData;

typedef enum LnvBackPhase {
    LNV_BACK_COMMIT              = 0u, /* final back action */
    LNV_BACK_PREDICTIVE_START    = 1u, /* Android 14+ predictive gesture began */
    LNV_BACK_PREDICTIVE_PROGRESS = 2u, /* progress in [0, 1] */
    LNV_BACK_PREDICTIVE_CANCEL   = 3u  /* user aborted back gesture */
} LnvBackPhase;

typedef enum LnvBackEdge {
    LNV_BACK_EDGE_NONE  = 0u,
    LNV_BACK_EDGE_LEFT  = 1u,
    LNV_BACK_EDGE_RIGHT = 2u
} LnvBackEdge;

typedef struct LnvBackEventData {
    uint32_t phase;    /* LnvBackPhase */
    uint32_t edge;     /* LnvBackEdge */
    float    progress; /* [0.0, 1.0] for PREDICTIVE_PROGRESS, else 0.0 */
    float    touch_x;  /* DIP in window coords, or 0 if hardware key */
    float    touch_y;  /* DIP in window coords, or 0 if hardware key */
} LnvBackEventData;

typedef enum LnvGesturePhase {
    LNV_GESTURE_BEGIN  = 0u,
    LNV_GESTURE_UPDATE = 1u,
    LNV_GESTURE_END    = 2u,
    LNV_GESTURE_CANCEL = 3u
} LnvGesturePhase;

typedef enum LnvSwipeDirection {
    LNV_SWIPE_LEFT  = 1u,
    LNV_SWIPE_RIGHT = 2u,
    LNV_SWIPE_UP    = 3u,
    LNV_SWIPE_DOWN  = 4u
} LnvSwipeDirection;

typedef struct LnvGestureEventData {
    uint32_t phase;        /* LnvGesturePhase */
    uint32_t finger_count; /* active touch points (2 for pinch/rotate, 1..N for swipe) */
    float    center_x;     /* centroid X in window DIP */
    float    center_y;     /* centroid Y in window DIP */
    float    scale;        /* pinch: multiplicative delta since previous UPDATE (1.0 at BEGIN) */
    float    rotation_rad; /* rotate: angular delta in radians (CCW positive, 0.0 at BEGIN) */
    float    velocity_x;   /* DIP/s at END (swipe/pinch/rotate) */
    float    velocity_y;   /* DIP/s at END */
    uint32_t direction;    /* LnvSwipeDirection (for SWIPE, else 0) */
} LnvGestureEventData;
```

---

## 3. 生命周期与表面分离契约（`SURFACE_DESTROYED` ≠ 设备丢失）

### 3.1 完整状态机

移动应用进程与渲染表面拥有不同生命周期。Android 的 `onNativeWindowDestroyed`（切后台、锁屏、分屏切换、部分机型旋转）只销毁 `ANativeWindow`，**不销毁** `VkDevice` 或 `EGLContext`；iOS 切后台时 Metal 命令提交被系统禁止（提交会触发 GPU 崩溃），必须先完成在途帧并暂停渲染。

| 平台回调 | Lunivect 事件序列 | `LnvApp` 内部动作 |
|---|---|---|
| Android `onNativeWindowCreated` / iOS `viewDidAppear` | `LNV_EVENT_SURFACE_CREATED` → `LNV_EVENT_WINDOW_RESIZED` → `LNV_EVENT_INSETS_CHANGED` | 创建/重建交换链，标记需重绘，按需注册 `AChoreographer`/`CADisplayLink` |
| Android `onNativeWindowDestroyed` | `LNV_EVENT_SURFACE_DESTROYED` | `lnv_gpu_wait_idle(dev)` → 仅销毁 `LnvGpuSwapchain`；**保留** `LnvGpuDevice`、Render2D/3D、纹理/缓冲/管线与 `LnvUi` 树；取消帧回调 |
| Android `onPause` / `onStop`；iOS `willResignActive` / `didEnterBackground` | `LNV_EVENT_WILL_ENTER_BACKGROUND` → `LNV_EVENT_DID_ENTER_BACKGROUND` | iOS 在 `WILL_ENTER_BACKGROUND` 内完成 `wait_idle` 并停止向 Metal 提交新命令；暂停 `AChoreographer`/`CADisplayLink`；音频按会话配置静音/暂停 |
| Android `onStart` / `onResume`；iOS `willEnterForeground` / `didBecomeActive` | `LNV_EVENT_WILL_ENTER_FOREGROUND` → `LNV_EVENT_DID_ENTER_FOREGROUND` | 恢复帧节拍（待 `SURFACE_CREATED` 就绪后呈现） |
| Android `onTrimMemory` / iOS `didReceiveMemoryWarning` | `LNV_EVENT_LOW_MEMORY` | `LnvTextEngine` / `LnvRender2D` 可选清理可重建字形/临时缓存；应用收到通知释放可再生资产 |

### 3.2 `SURFACE_DESTROYED` 期间各 API 返回值精确契约

在 `LNV_EVENT_SURFACE_DESTROYED` 之后、下一次 `LNV_EVENT_SURFACE_CREATED` 之前的**无表面窗口期**（surface-detached state），系统必须遵守以下精确行为：

| API | 返回值 / 行为 | 说明 |
|---|---|---|
| `lnv_platform_window_native_surface(p, w, &surf)` | `LNV_ERR_NOT_READY`（清零 `*surf`） | 表面当前不可用，不返回悬空 `ANativeWindow*` |
| `lnv_gpu_swapchain_create`（对无表面窗口） | `LNV_ERR_NOT_READY` | 须等待 `SURFACE_CREATED` |
| `lnv_gpu_swapchain_acquire` / `present` / `resize`（若调用方仍持有旧交换链） | `LNV_ERR_SURFACE_LOST` | 提示销毁并重建交换链，**不触发**设备丢失 |
| `lnv_gpu_buffer_create` / `texture_create` / `pipeline_create` / 离屏渲染 | **`LNV_OK`**（正常执行） | `LnvGpuDevice` 仍有效（仅在真实 `VK_ERROR_DEVICE_LOST` / `EGL_CONTEXT_LOST` 时返回 `LNV_ERR_DEVICE_LOST`）；注：iOS 后台期禁止 GPU 提交，应等待 `WILL_ENTER_FOREGROUND` |
| `lnv_ui_update` / `lnv_platform_poll_event` / `wait_event` | **`LNV_OK`** | 事件泵、定时器与 UI 状态更新正常推进 |
| `lnv_app_poll` / `lnv_app_run` | **`LNV_OK`**（跳过呈现，不空转） | 挂起渲染提交与帧回调，阻塞等待平台唤醒/生命周期事件，**不视为错误退出** |

> **错误码说明**：`LNV_ERR_NOT_READY` 与 `LNV_ERR_SURFACE_LOST` 核对 `include/lunivect/core/base.h`；若 `LNV_ERR_NOT_READY` / `LNV_ERR_SURFACE_LOST` 尚不在 `base.h`，本 RFC 明确定义二者与既有错误码对齐（或复用 `LNV_ERR_SWAPCHAIN_OUT_OF_DATE` / 新增负数错误码，实现 PR 同步更新 `specs/abi-1.0.json` 与 `lnv_result_name`）。具体核查：`base.h` 已有 `LNV_ERR_SWAPCHAIN_OUT_OF_DATE` 与 `LNV_ERR_DEVICE_LOST`，建议新增 `LNV_ERR_NOT_READY`（暂未就绪，稍后重试）并在 `SURFACE_DESTROYED` 期间旧交换链调用返回 `LNV_ERR_SWAPCHAIN_OUT_OF_DATE`。

---

## 4. 移动端单原生窗口、全面屏 Insets 与软键盘避让

### 4.1 单原生窗口与覆盖层规则

- 移动端平台（`LNV_PLATFORM_BACKEND_ANDROID`、`LNV_PLATFORM_BACKEND_IOS`）仅提供**唯一主原生窗口**（由系统 Activity / UIWindow 拥有）。
- `lnv_platform_window_create` / `lnv_window_create`：
  - 首次调用绑定主原生窗口并返回有效句柄（窗口尺寸、内容缩放由系统控制，忽略桌面 `x`/`y`/`width`/`height` 初始值）；
  - 第二次调用（在首个窗口未销毁前）返回 **`LNV_ERR_UNSUPPORTED`**。
- **弹出层、对话框与 `DockSpace`**：
  - `Menu`、`ComboBox` 下拉列表、`Tooltip`、`Dialog` 与 `Toast` 全部在主表面覆盖层（主 `LnvUi` 覆盖层树）渲染，禁止尝试创建次级原生窗口；
  - `LnvUi` 在移动端初始化时将 `supports_floating_windows = false`；
  - `lnv_dock_space_float_panel` 在移动端直接返回 **`LNV_ERR_UNSUPPORTED`**，不修改停靠树；`lnv_dock_space_load_layout` 加载含 `floating` 段的跨平台布局 JSON 时，自动将原浮动面板并入默认中心停靠组并记录一条非致命诊断日志（保证同一份布局文件在平板/手机也能无损打开）。

### 4.2 全面屏、安全区与软键盘 Insets API

Android 15（API 35+）起系统强制启用 edge-to-edge 全面屏，状态栏、挖孔/刘海、底部导航手势条与软键盘均覆盖在应用表面之上；iOS 亦同。

```c
/* include/lunivect/platform.h */
typedef struct LnvWindowInsets {
    uint32_t size;        /* sizeof(LnvWindowInsets) */
    /* Safe area (status bar, display cutout/notch, home/gesture bar), in DIP >= 0 */
    float    safe_left;
    float    safe_top;
    float    safe_right;
    float    safe_bottom;
    /* Soft keyboard (IME) occluded area from window edges, in DIP >= 0 */
    float    ime_left;
    float    ime_top;
    float    ime_right;
    float    ime_bottom;
    bool     ime_visible;
    uint8_t  _pad[3];
} LnvWindowInsets;

static inline LnvWindowInsets lnv_window_insets_init(void)
{
    LnvWindowInsets in = { (uint32_t)sizeof(LnvWindowInsets), 0.0f, 0.0f, 0.0f, 0.0f,
                           0.0f, 0.0f, 0.0f, 0.0f, false, { 0u, 0u, 0u } };
    return in;
}

/**
 * Query current safe-area and soft-keyboard insets for `window` (in DIP).
 * On desktop backends without cutouts/IME overlays, all fields are 0 and `ime_visible = false`.
 * @thread owner
 * @ownership Writes into caller-owned `out_insets`.
 * @return LNV_OK, LNV_ERR_INVALID_ARGUMENT (NULL/bad size), LNV_ERR_STALE_HANDLE, LNV_ERR_WRONG_THREAD.
 * @stability experimental
 */
LNV_API LnvResult lnv_platform_window_get_insets(LnvPlatform *platform, LnvPlatformWindow *window,
                                                 LnvWindowInsets *out_insets);
```

- 每次系统 `WindowInsetsCompat`（Android `Type.systemBars() | Type.displayCutout()` 与 `Type.ime()`）或 iOS `safeAreaInsets` / `UIKeyboardWillChangeFrameNotification` 变化时，平台派发 `LNV_EVENT_INSETS_CHANGED`；应用或 `LnvApp` 调用 `lnv_platform_window_get_insets` 读取最新值。
- `LnvUiFrameInfo` 通过尾扩展（或 `lnv_ui_set_safe_insets(LnvUi *ui, LnvThickness safe, LnvThickness ime, bool ime_visible)`，owner 线程）接收当前 insets，使 `LnvUi` 内置安全区与键盘避让无需耦合平台头。

### 4.3 软键盘输入类型提示与焦点输入框自动滚动避让

```c
/* include/lunivect/platform.h */
typedef enum LnvTextInputKind {
    LNV_TEXT_INPUT_DEFAULT   = 0u,
    LNV_TEXT_INPUT_EMAIL     = 1u,
    LNV_TEXT_INPUT_URL       = 2u,
    LNV_TEXT_INPUT_NUMBER    = 3u, /* integer keypad */
    LNV_TEXT_INPUT_DECIMAL   = 4u, /* signed decimal keypad (SpinBox) */
    LNV_TEXT_INPUT_PASSWORD  = 5u, /* disables suggestions / auto-correct */
    LNV_TEXT_INPUT_SEARCH    = 6u,
    LNV_TEXT_INPUT_MULTILINE = 7u  /* TextArea: enter inserts newline */
} LnvTextInputKind;

typedef enum LnvTextInputAction {
    LNV_TEXT_ACTION_DEFAULT = 0u,
    LNV_TEXT_ACTION_DONE    = 1u,
    LNV_TEXT_ACTION_NEXT    = 2u,
    LNV_TEXT_ACTION_SEARCH  = 3u,
    LNV_TEXT_ACTION_SEND    = 4u,
    LNV_TEXT_ACTION_GO      = 5u
} LnvTextInputAction;

typedef struct LnvTextInputConfig {
    uint32_t size;        /* sizeof(LnvTextInputConfig) */
    bool     enabled;
    bool     autocorrect;
    uint8_t  _pad[2];
    uint32_t kind;        /* LnvTextInputKind */
    uint32_t action;      /* LnvTextInputAction */
    LnvRect  caret_dip;   /* caret/selection anchor in window DIP */
} LnvTextInputConfig;

/**
 * Extended text-input activation with soft-keyboard kind and action hints.
 * Existing `lnv_platform_window_set_text_input` remains ABI-stable and forwards with DEFAULT hints.
 * @thread owner
 * @ownership Borrows `cfg` for the duration of the call.
 * @return LNV_OK, LNV_ERR_INVALID_ARGUMENT, LNV_ERR_STALE_HANDLE, LNV_ERR_WRONG_THREAD.
 * @stability experimental
 */
LNV_API LnvResult lnv_platform_window_set_text_input_ex(LnvPlatform *platform, LnvPlatformWindow *window,
                                                        const LnvTextInputConfig *cfg);
```

- **自动滚到键盘上方不变量**：
  1. 当 `ime_visible == true` 且 `ime_bottom > 0`，`LnvUi` 检查当前聚焦节点（若为可输入控件 `TextField`/`TextArea`/`SpinBox`）：取其光标/控件底边 `target_bottom`（DIP），令安全可视底边 `visible_bottom = viewport_h - ime_bottom - 12.0f`。
  2. 若 `target_bottom > visible_bottom`（被软键盘遮挡），沿祖先链找最近可垂直滚动的 `ScrollView`，临时增加其底部内容留白 `ime_bottom` 并递增 `scroll_y` 使 `target_bottom <= visible_bottom`（同时保证光标顶边 ≥ `safe_top + 8.0f`）。
  3. 若无祖先 `ScrollView`，`LnvUi` 对根内容视口应用受限垂直避让偏移 `ime_pan_y = -min(target_bottom - visible_bottom, ime_bottom)`（保持命中测试、光标坐标与绘制统一变换）。
  4. 当 `ime_visible` 变为 `false` 时，清除临时留白与 `ime_pan_y` 并夹紧滚动偏移回合法范围。

---

## 5. 返回手势与预测性返回（`LNV_EVENT_BACK_REQUESTED`）

1. **Android 接入**：
   - API 33+ 注册 `OnBackInvokedCallback`（API 34+ 用 `OnBackAnimationCallback` 上报 `PREDICTIVE_START` / `PREDICTIVE_PROGRESS` / `PREDICTIVE_CANCEL` / `COMMIT`）；
   - API 26–32 拦截 `KEYCODE_BACK`（`ACTION_UP`）转为 `LNV_BACK_COMMIT`。
2. **三段优先级路由**：
   - **第一优先（`LnvUi` 弹出层）**：当 `LnvUi` 存在打开的弹出层（`Menu`、`ComboBox` 弹层、模态 `Dialog` 等），在 `LNV_BACK_COMMIT` 时关闭最上层弹出层并标记事件已消费（不传递给应用）。
   - **第二优先（应用层）**：若 UI 无可关闭弹出层，交由应用事件处理器；应用可通过 `lnv_window_consume_back` / 回调返回 `true` 消费（如返回上一页、取消选区）。
   - **第三优先（系统默认）**：若 UI 与应用均未消费，转交系统执行默认返回（Android 退后台/关闭 Activity）。
3. **系统预测性返回桌面动画协作**：提供 `lnv_platform_set_back_intercept(LnvPlatform *p, LnvPlatformWindow *w, bool intercept)`（owner 线程）：当 UI 有弹出层或应用声明当前有内部返回栈时设 `intercept = true`（接收 `LNV_EVENT_BACK_REQUESTED`）；当位于根页面且无弹出层时设 `intercept = false`，让 Android 14+ 直接播放系统级预测返回桌面动画。

---

## 6. 移动端文件选择与 SAF 描述符读写

Android 10+ 分区存储下，系统文件选择器（SAF `ACTION_OPEN_DOCUMENT` / `ACTION_CREATE_DOCUMENT`）返回的是 `content://...` URI，底层只能经 `ContentResolver.openFileDescriptor(uri, mode)` 获得 `ParcelFileDescriptor`，**不存在可 `fopen()` 的 POSIX 路径**。iOS `UIDocumentPickerViewController` 返回安全作用域 URL（需配对 `startAccessingSecurityScopedResource` / `stopAccessingSecurityScopedResource`）。

1. **文件对话框事件兼容扩展**：
   - 既有 `LnvFileDialogEventData::paths` 在移动端存放 UTF-8 URI 字符串（如 `content://...` 或 iOS `file://...`）；
   - 增设 `uint32_t item_flags`（或通过 `lnv_platform_uri_is_opaque(const char *uri)` 判定）：`LNV_FILE_DIALOG_ITEM_OPAQUE_URI = 0x1u`，明确告知调用方不可将其传入 `fopen()` / `lnv_fs_open()`，必须改用下述平台文件接口。
2. **基于描述符的平台文件接口（`include/lunivect/platform.h`）**：

```c
typedef struct LnvPlatformFile LnvPlatformFile; /* opaque; wraps Android fd / iOS security-scoped fd / desktop FILE */

#define LNV_PLATFORM_FILE_READ     0x1u
#define LNV_PLATFORM_FILE_WRITE    0x2u
#define LNV_PLATFORM_FILE_TRUNCATE 0x4u

typedef enum LnvSeekOrigin {
    LNV_SEEK_SET = 0u,
    LNV_SEEK_CUR = 1u,
    LNV_SEEK_END = 2u
} LnvSeekOrigin;

/**
 * Open a URI or path returned by `LNV_EVENT_FILE_DIALOG` (Android SAF `content://`, iOS security-scoped URL,
 * or desktop path) using OS file descriptors without fabricating a filesystem path.
 * @thread any-thread (Android JNI attaches thread if needed; caller must not use one handle concurrently)
 * @ownership Caller owns `*out_file` and must release it with `lnv_platform_file_close`.
 * @return LNV_OK, LNV_ERR_INVALID_ARGUMENT, LNV_ERR_PERMISSION_DENIED, LNV_ERR_NOT_FOUND, LNV_ERR_IO, LNV_ERR_OUT_OF_MEMORY.
 * @stability experimental
 */
LNV_API LnvResult lnv_platform_file_open_uri(LnvPlatform *platform, const char *uri_utf8, uint32_t open_flags,
                                             LnvPlatformFile **out_file);

/**
 * Read up to `size` bytes from `file`. `*out_read == 0` with LNV_OK signals EOF.
 * @thread single-thread-per-handle
 * @ownership Borrows `file` and `buf`.
 * @return LNV_OK, LNV_ERR_INVALID_ARGUMENT, LNV_ERR_IO.
 * @stability experimental
 */
LNV_API LnvResult lnv_platform_file_read(LnvPlatformFile *file, void *buf, size_t size, size_t *out_read);

/**
 * Write `size` bytes to `file`. Loops on short writes until complete or error.
 * @thread single-thread-per-handle
 * @ownership Borrows `file` and `buf`.
 * @return LNV_OK, LNV_ERR_INVALID_ARGUMENT, LNV_ERR_IO, LNV_ERR_UNSUPPORTED (opened read-only).
 * @stability experimental
 */
LNV_API LnvResult lnv_platform_file_write(LnvPlatformFile *file, const void *buf, size_t size, size_t *out_written);

/**
 * Seek within `file` and optionally return the new byte offset.
 * @thread single-thread-per-handle
 * @ownership Borrows `file`.
 * @return LNV_OK, LNV_ERR_INVALID_ARGUMENT, LNV_ERR_UNSUPPORTED (non-seekable pipe/stream), LNV_ERR_IO.
 * @stability experimental
 */
LNV_API LnvResult lnv_platform_file_seek(LnvPlatformFile *file, int64_t offset, LnvSeekOrigin origin,
                                         uint64_t *out_pos);

/**
 * Query total byte size of `file` via fstat / OS metadata.
 * @thread single-thread-per-handle
 * @ownership Borrows `file`.
 * @return LNV_OK, LNV_ERR_INVALID_ARGUMENT, LNV_ERR_UNSUPPORTED (unknown stream size), LNV_ERR_IO.
 * @stability experimental
 */
LNV_API LnvResult lnv_platform_file_size(LnvPlatformFile *file, uint64_t *out_size);

/**
 * Flush (if writable), close the OS descriptor, release iOS security scope if held, and free `file`. NULL is a no-op.
 * @thread single-thread-per-handle
 * @ownership Consumes `file`.
 * @return LNV_OK or LNV_ERR_IO (flush/close error; handle is still freed and invalid afterwards).
 * @stability experimental
 */
LNV_API LnvResult lnv_platform_file_close(LnvPlatformFile *file);
```

- 桌面平台同样完整实现这组接口（底层委托受限 OS 文件句柄），使跨平台应用可用同一套代码消费 `LNV_EVENT_FILE_DIALOG` 的结果。
- 不可信 URI 与读写尺寸上限：URI 长度上限 `8192` 字节；含 NUL 字节或非法 UTF-8 返回 `LNV_ERR_INVALID_ARGUMENT`；不接受任意 `file://` 路径穿越绕过沙盒（iOS 仅放行系统选择器授权的 URL）。

---

## 7. 触控目标、密度、高刷新率、多点触控手势与触控惯性滚动

### 7.1 触控目标 ≥ 48 dp 与默认密度策略

- **最小触控热区**：`LnvUi` 增加 `touch_mode`（在移动端自动启用，桌面收到真实触摸事件时可选按指针类型 `LNV_POINTER_TOUCH` 生效）。对触摸指针（`LNV_POINTER_TOUCH`），所有可交互控件（`Button`、`CheckBox`、`RadioButton`、`Switch`、`Slider` 滑块、`TabView` 标签、`SpinBox` 步进钮、`TreeView` 展开箭头、`Toast` 关闭钮等）的命中热区按控件中心外扩至**至少 `48 × 48 dp`**（两邻接控件热区重叠时按到控件几何中心最近者胜出），无需破坏视觉排版。
- **默认主题密度**：`LnvApp` 在 Android / iOS 上创建默认主题时采用 **`LNV_DENSITY_COMFORTABLE`**（见 `metadata/themes/*.json` 已有 `comfortable` 档）；桌面平台保持 `LNV_DENSITY_REGULAR` 与既有外观完全不变。

### 7.2 高刷新率与零空转帧节拍

| 平台 | 帧节拍机制 | 90 / 120 Hz 支持 | 静止零空转保证 |
|---|---|---|---|
| Android | `AChoreographer_postFrameCallback64`（API 29+；API 26–28 用 `AChoreographer_postFrameCallback`） | 默认跟随系统刷新率；API 30+ 经 `ANativeWindow_setFrameRate` 声明期望帧率（`LnvFramePacingMode`：`AUTO` / `POWER_SAVE_60` / `HIGH_REFRESH`） | 仅在 `lnv_ui_needs_frame() || frame_mode == CONTINUOUS || 动画/惯性滑行活跃` 时请求下一帧回调；静止时不调用 `postFrameCallback`，主线程在 `ALooper_pollOnce(-1)` 零 CPU 休眠 |
| iOS | `CADisplayLink`（主 RunLoop `NSRunLoopCommonModes`） | iOS 15+ 通过 `preferredFrameRateRange = CAFrameRateRangeMake(60, 120, 120)` 启用 ProMotion 120 Hz | 静止时设 `displayLink.paused = YES`，事件到达时解除暂停 |

### 7.3 多点触控手势与惯性滚动（`T7-TOUCH-01`）

1. **手势识别器**（位于 `src/ui/ui_events.c`，纯状态机、稳态零堆分配、独立于平台后端，可用合成多点 `LNV_EVENT_POINTER_*` 完整单测）：
   - **Pinch**：追踪 2 个活跃触点间距比 `d_t / d_{t-1}`，跨越阈值（`> 4 dp` 或 `|scale - 1| > 0.03`）进入 `BEGIN` → `UPDATE` → `END`/`CANCEL`，派发 `LNV_EVENT_GESTURE_PINCH`。
   - **Rotate**：追踪 2 个活跃触点连线角度增量 `Δθ`，跨越 `> 0.05 rad` 进入 `BEGIN` → `UPDATE` → `END`/`CANCEL`，派发 `LNV_EVENT_GESTURE_ROTATE`（Pinch 与 Rotate 可同时活跃，驱动 `Viewport3D` 双指轨道/缩放）。
   - **Swipe**：单指快速滑动（总位移 ≥ 36 dp、释放速度 ≥ 320 dp/s、主轴占比 ≥ 75%、持续 ≤ 350 ms）在 `POINTER_UP` 时派发单次 `LNV_EVENT_GESTURE_SWIPE`。
   - 桌面精密触控板（macOS/Windows/Wayland）的原生捏合/旋转事件由平台层直接映射为相同 `LNV_EVENT_GESTURE_PINCH`/`ROTATE`。
2. **`ScrollView` 与 `ListView` 触摸拖拽 + 惯性滑行**：
   - `LNV_POINTER_TOUCH` 拖动超过触摸 slop（`8 dp`）后接管滚动（向原按下子控件发 `POINTER_CANCEL`，防止误触发点击）。
   - 释放时用最近 `100 ms` 滑动窗口估计速度（上限 `6000 dp/s`），以指数衰减 `v(t) = v0 * exp(-k * t)`（`k = 3.2 s⁻¹`）驱动惯性滑行直至 `|v| < 12 dp/s`；抵达边界施加弹性阻尼并在松手后弹簧回弹。
   - 遵循 `reduced_motion` 偏好（开启时禁用越界回弹、缩短滑行衰减）；稳态全程零堆分配。

### 7.4 屏幕方向与触觉反馈

```c
/* include/lunivect/platform.h */
typedef enum LnvScreenOrientation {
    LNV_ORIENTATION_UNSPECIFIED      = 0u,
    LNV_ORIENTATION_PORTRAIT         = 1u,
    LNV_ORIENTATION_LANDSCAPE        = 2u,
    LNV_ORIENTATION_SENSOR_PORTRAIT  = 3u,
    LNV_ORIENTATION_SENSOR_LANDSCAPE = 4u
} LnvScreenOrientation;

typedef enum LnvHapticKind {
    LNV_HAPTIC_SELECTION = 0u,
    LNV_HAPTIC_LIGHT     = 1u,
    LNV_HAPTIC_MEDIUM    = 2u,
    LNV_HAPTIC_HEAVY     = 3u,
    LNV_HAPTIC_SUCCESS   = 4u,
    LNV_HAPTIC_WARNING   = 5u,
    LNV_HAPTIC_ERROR     = 6u
} LnvHapticKind;

/** @thread owner @ownership Borrows pointers. @return LNV_OK, LNV_ERR_UNSUPPORTED (desktop), LNV_ERR_INVALID_ARGUMENT, LNV_ERR_WRONG_THREAD. @stability experimental */
LNV_API LnvResult lnv_platform_set_preferred_orientation(LnvPlatform *platform, LnvPlatformWindow *window,
                                                         LnvScreenOrientation orientation);

/** @thread owner @ownership Borrows pointers. @return LNV_OK, LNV_ERR_UNSUPPORTED (no haptic hardware / desktop), LNV_ERR_INVALID_ARGUMENT, LNV_ERR_WRONG_THREAD. @stability experimental */
LNV_API LnvResult lnv_platform_trigger_haptic(LnvPlatform *platform, LnvPlatformWindow *window,
                                              LnvHapticKind kind);
```

---

## 8. Android 专属细节：AGDK 源码、字体/断行、16 KB 页对齐门禁与 Prefab AAR

### 8.1 `include/lunivect/platform_android.h` 与 AGDK 集成

- **依赖入库**（遵循 `docs/architecture/14-dependencies.md`）：将 Google AGDK `games-activity` 与 `games-text-input`（Apache-2.0）锁定提交源码入库 `third_party/agdk/`，记录 SHA-256 至 `third_party/MANIFEST.json` 与 `THIRD_PARTY_NOTICES.txt`；以 NDK r30 + `c++_static` 编译，最低 API 26。
- `include/lunivect/platform_android.h` 提供最小入口绑定（不泄漏 JNI 头文件给公共 `platform.h`）：
  - `lnv_platform_android_attach_activity(void *game_activity)`：将 `GameActivity*` 与 `LnvPlatform` 关联，注册输入/文本/生命周期/insets/返回手势回调。
  - `lnv_platform_android_app_data_dir(LnvPlatform *p, char *buf, size_t cap, size_t *out_len)`：返回应用内部私有存储路径（`internalDataPath`，用于设置/缓存文件，与 SAF 外部用户文档区分）。
- **GPU 后端自动回退**（配合 `ADR-0020` / `T7-GPU-01`）：Android `LNV_GPU_BACKEND_AUTO` 在 Vulkan 不可用（例如 Adreno 650 / Android 13 / Vulkan 1.1.128 缺少 `VK_KHR_dynamic_rendering`）或命中黑名单时自动切换到 GLES 3.0，并在日志记录设备名、驱动版本与回退原因。

### 8.2 Android 系统字体发现与 SA 断行（关闭 `KI-048` 与 `KI-034` Android 部分）

- 无需新增公共 API（直接落地 `src/text/platform_android.c`）：
  - **API 29+**：通过 `dlopen("libandroid.so")` + `dlsym` 解析 `ASystemFontIterator_*`、`AFont_*`、`AFontMatcher_*`，按码点、字重、斜体与 BCP-47 locale（区分 `zh-Hans` / `zh-Hant` / `ja` / `ko` 字形，覆盖拉丁、CJK、阿拉伯、泰文、彩色表情）匹配系统字体文件并直接供 FreeType/HarfBuzz 加载。
  - **API 26–28 回退**：解析 `/system/etc/fonts.xml`（有界只读 XML 扫描，文件大小上限 512 KiB，无外部 XML 依赖）构建按语言与字重索引的字体表，定位 `/system/fonts/*.ttf` / `.ttc`。
  - **SA 字典断行（泰文、老挝文、高棉文、缅甸文）**：API 31+ 通过 `dlopen("libicu.so")` 解析 NDK 稳定 C API `ubrk_open` / `ubrk_setText` / `ubrk_next` / `ubrk_close`（`UBRK_LINE`）；API 26–30 退回既有 `libunibreak` 规则（不崩溃、诚实标注）。

### 8.3 16 KB ELF 页对齐硬门禁

Android 15+ 在 16 KB 页大小设备上强制要求所有共享库（`.so`）与 APK 内未压缩 `.so` 的 ELF `PT_LOAD` 段对齐为 **16384 字节（`0x4000`）**（Google Play 2025-11 起强制要求）。

- **链接选项**：`cmake/` 中 Android 工具链统一为所有共享库与可执行目标追加 `-Wl,-z,max-page-size=16384`（且不设更小的 `common-page-size`）。
- **可机检门禁**：新增 `tools/android/check_16k_alignment.py`（纯 Python 解析 ELF64 `PT_LOAD` program headers，零外部依赖，配单元测试）：
  - 检查单个 `.so` 或整个 `.apk` / `.aar`（zip 内 `lib/arm64-v8a/*.so`）的每个 `PT_LOAD` 段满足 `p_align >= 16384` 且 `(p_align % 16384) == 0`；
  - 对 APK 内未压缩 `.so` 额外检查其在 zip 内的文件偏移满足 16 KB 对齐（`offset % 16384 == 0`）；
  - 接入 `.github/workflows/ci.yml` 的 `Android arm64 cross-build` 任务与 `tools/release/check_release.py` 发布门禁，不满足直接失败。
- **Prefab AAR**：`tools/android/package_aar.py` 生成标准 Prefab v2 `.aar`（`prefab/modules/lunivect/` + `jni/arm64-v8a/liblunivect.so` + 头文件 + `THIRD_PARTY_NOTICES.txt`），CI 校验 AAR 结构、符号导出与 16 KB 对齐。

---

## 9. iOS 平台层与分发（`T7-IOS-01`）

- **定位**：1.0 期间与 Android 共享全部上层 UI / 触控 / Insets / 手势 / 生命周期 / 文件 API；实现排在 Android 之后，CI 在 macOS runner 上执行 `ios-arm64` 交叉编译、`XCFramework` + `PrivacyInfo.xcprivacy` + `Package.swift` 校验及 iOS Simulator 单元测试；未在 iOS 真机测试前在文档中诚实标注 `implemented (untested on iOS hardware)`。
- **`include/lunivect/platform_ios.h`**：提供 `UIViewController` / `UIView`（`CAMetalLayer`）宿主绑定与 `LnvPlatform` 桥接，处理 `UITextInput` IME、安全区 `safeAreaInsets`、键盘通知、`CADisplayLink`（ProMotion 120 Hz + 静止暂停）、`UIImpactFeedbackGenerator` / `UISelectionFeedbackGenerator` / `UINotificationFeedbackGenerator`、`AVAudioSession` 音频中断恢复、应用前后台与 `didReceiveMemoryWarning`。
- **Metal iOS 差异**：统一内存（`MTLStorageModeShared`），无需离散显存回读拷贝；后台期在 `WILL_ENTER_BACKGROUND` 排空并禁止提交新 Metal 命令缓冲。
- **`PrivacyInfo.xcprivacy`**：随 `XCFramework` 打包，逐项声明 Lunivect 与第三方库实际使用的 Required Reason API（例如 `NSPrivacyAccessedAPICategoryFileTimestamp`、`NSPrivacyAccessedAPICategorySystemBootTime`、`NSPrivacyAccessedAPICategoryDiskSpace`），禁止虚报或漏报。
- **`XCFramework` 与 SwiftPM**：提供打包脚本生成 `Lunivect.xcframework` 与根 `Package.swift` 二进制目标清单模板，由 macOS CI 校验清单语法与符号切片。

---

## 10. 非 Windows 无障碍桥接（`T7-A11Y-01`）

三平台无障碍桥**完全复用**既有 `LnvUi` 语义树（`RFC-0017`、`LnvSemanticNode`、`LnvSemanticEvent` 增量队列、焦点/值/状态/文本选区/Live Region 通知），不新增平行语义数据结构：

| 平台 | 原生接口 | 桥接文件 | 核心映射与动作 | CI 自动化验证 |
|---|---|---|---|---|
| **macOS**（Tier 1） | `NSAccessibility`（`NSAccessibilityElement` 子类） | `src/app/a11y_macos.m` | `LnvSemanticRole` → `NSAccessibilityRole`；`accessibilityChildren` / `accessibilityFrame`（Cocoa 翻转 Y）/ `accessibilityLabel` / `accessibilityValue` / `accessibilityPerformPress`；焦点/值/Live Region 通过 `NSAccessibilityPostNotification` 推送 | macOS CI 单元测试直接查询 `NSAccessibilityElement` 树、角色、边界、执行 `accessibilityPerformPress` 并验证增量通知 |
| **Android**（TalkBack） | `View.getAccessibilityNodeProvider()` → `AccessibilityNodeProvider` / `AccessibilityNodeInfo`（JNI） | `src/app/a11y_android.c` + Java 轻量桥 | 虚拟节点 ID = `LnvSemanticId`（低 31 位映射表防冲突）；映射 `className`、`contentDescription`、`text`、`boundsInScreen`（物理像素）、`isCheckable`/`isChecked`/`isFocusable`；转发 `ACTION_CLICK`、`ACTION_ACCESSIBILITY_FOCUS`、`ACTION_SCROLL_*`、`ACTION_SET_TEXT`；通过 `TYPE_VIEW_FOCUSED` / `TYPE_WINDOW_CONTENT_CHANGED` / `TYPE_ANNOUNCEMENT` 推送更新 | 宿主侧纯 C 映射与 ID 表单元测试（全平台 CI）+ Android arm64 交叉编译；TalkBack 真机听读归 `TR-VAL-01` |
| **iOS**（VoiceOver） | `UIAccessibilityContainer` / `UIAccessibilityElement` | `src/app/a11y_ios.m` | 映射 `accessibilityTraits`（Button / Selected / NotEnabled / Adjustable / Header / Link / StaticText）、`accessibilityLabel`、`accessibilityValue`、`accessibilityFrameInContainerSpace`；支持 `accessibilityActivate` / `accessibilityIncrement` / `accessibilityDecrement`；通知走 `UIAccessibilityPostNotification` | macOS CI iOS Simulator 单元测试查询 `UIAccessibilityElement` 属性与动作；VoiceOver 真机听读归 `TR-VAL-01`（视设备） |
| **Linux**（`AT-SPI2`） | — | **延后至 1.1** | 需 D-Bus/AT-SPI 外部守护进程，不在 1.0 引入运行时外部依赖；在 `feature-matrix.md` 与 1.0 Release Notes 显式说明 | — |

- 全部三个桥接遵循 `LNV_PLATFORM_WINDOW_NO_A11Y` 标志（置位时零初始化开销），且不触碰密码字段明文（遵循 `RFC-0023` §4 密码四条不变量）。

---

## 11. 开放问题（最多 4 项，待 Claude 审定）

### OQ-1：SAF / 安全作用域文件读写采用独立 `LnvPlatformFile` 还是扩展 `LnvFileSystem`？

- **方案 A（推荐）**：按 §6 在 `platform.h` 提供显式 `LnvPlatformFile` 句柄组（`open_uri`/`read`/`write`/`seek`/`size`/`close`），并与 `LnvFileSystem` 保持正交；应用如需把打开的只读文档喂给 `Media`/`ModelImport`，可用已有 `LnvMediaReader` / 内存读取适配。
  - **优点**：`LnvFileSystem` 保持纯路径树抽象（`list`/`stat`/`join`），不会被迫为不支持目录遍历的单个 SAF `content://` 文件伪造路径或目录操作；权限撤销与 `close` 生命周期清晰。
- **方案 B**：在 `LnvFileSystem` 中引入 `content://` 虚拟路径方案。
  - **缺点**：容易误导调用方以为可以拼接相对路径或列目录，违反“不能假装有文件路径”的既定约束。

### OQ-2：预测性返回（`LNV_BACK_PREDICTIVE_PROGRESS`）期间 `LnvUi` 的默认行为？

- **方案 A（推荐）**：`LnvUi` 仅在 `LNV_BACK_COMMIT` 时自动关闭最上层弹出层，并把 `PREDICTIVE_START` / `PREDICTIVE_PROGRESS` / `PREDICTIVE_CANCEL` 原样透传给应用（若应用需要自定义页面转场动画）；当位于根页面且无弹出层时通过 `lnv_platform_set_back_intercept(..., false)` 让 Android 原生播放系统级返回桌面预览动画。
  - **优点**：不强加与业务导航栈冲突的硬编码弹出层位移动画，同时原生保留 Android 14+ 预测返回桌面体验。
- **方案 B**：`LnvUi` 在 `PREDICTIVE_PROGRESS` 期间内置弹出层缩放/滑出动画。
  - **缺点**：与对话框/菜单多样布局及 `reduced_motion` 交互复杂，可在 1.1 作为可选动效增强。

### OQ-3：移动端 48 dp 最小触控热区的实现层？

- **方案 A（推荐）**：在 `src/ui/ui_events.c` 命中测试层对触摸指针（`LNV_POINTER_TOUCH`）将可交互叶子控件的命中矩形绕中心外扩至至少 `48 × 48 dp`（重叠时按几何中心最近胜出），不强改控件视觉布局尺寸；同时移动端默认启用 `LNV_DENSITY_COMFORTABLE` 提升视觉控件高度。
  - **优点**：既严格满足 48 dp 无障碍触控标准，又不破坏窄屏多列工具栏或图标按钮的视觉对齐，桌面鼠标点击行为零变化。
- **方案 B**：在主题中把所有控件 `minWidth`/`minHeight` 硬性抬升至 `48 dp`。
  - **缺点**：复选框、单选钮、滑块、工具栏图标排布过度膨胀，在 360 dp 窄屏上极易溢出。

### OQ-4：1.0 `XCFramework` 是否只包含 `ios-arm64` 与 `ios-arm64_x86_64-simulator` 双片？

- **方案 A（推荐）**：1.0 交付 `ios-arm64`（真机）+ `ios-arm64_x86_64-simulator`（模拟器）两片 `XCFramework`，暂不包含 Mac Catalyst 切片（macOS 桌面已有原生 Cocoa + Metal 目标）。
- **方案 B**：同时打包 Mac Catalyst 切片。
  - **缺点**：增加 CI 构建时长与 Cocoa/UIKit 混合宏维护面，1.0 无实际需求。

---

## 12. 测试与验收计划

1. **自动化单元测试（桌面 + Android 真机 + iOS Simulator CI）**：
   - `platform.mobile_lifecycle`：模拟 `SURFACE_DESTROYED` → 无表面期 API 返回码核对（`NOT_READY` / `SWAPCHAIN_OUT_OF_DATE` / 设备资源保留）→ `SURFACE_CREATED` 恢复；第二窗口返回 `LNV_ERR_UNSUPPORTED`；`DockSpace` 禁止浮出与跨平台布局 JSON 浮动段自动回落。
   - `platform.insets_and_ime_pan`：注入 `LNV_EVENT_INSETS_CHANGED`，验证焦点 `TextField`/`TextArea` 自动滚至软键盘上方（≥ 12 dp 余量）及键盘收起后还原。
   - `platform.back_routing`：验证弹出层优先关闭 → 应用消费 → 系统默认三段优先级，及预测返回 `START`/`PROGRESS`/`CANCEL`/`COMMIT` 状态机。
   - `platform.file_uri`：测试 `lnv_platform_file_*` 读写/seek/size/边界错误/超长 URI 拒绝与计数分配器零泄漏。
   - `ui.touch_gestures_and_inertia`：合成多点触控序列验证 Pinch/Rotate/Swipe、48 dp 外扩命中测试与重叠最近胜出、`ScrollView`/`ListView` 触摸拖拽+惯性滑行+边界回弹（稳态零分配、`reduced_motion` 遵守）。
   - `android.check_16k_alignment`：`tools/android/test_check_16k_alignment.py` 构造对齐与未对齐 ELF/ZIP 样本正反验证，CI 对 `liblunivect.so` 与示例 APK/AAR 强制门禁。
   - `a11y.macos` / `a11y.ios` / `a11y.android_map`：按 §10 覆盖三平台无障碍桥接映射、动作回调、通知与密码字段零泄漏。
2. **Android 两台真机实测（小米 14 Pro Adreno 750 Android 16 + 小米平板 M2105K81C Adreno 650 Android 13）**：
   - 完整演示 APK（Gallery + 3D 场景）：触摸滑行、Pinch 缩放、中文/英文软键盘输入与避让、全面屏安全区、返回手势、10 次前后台切换与旋转、`AFontMatcher` 中/日/韩/阿/泰/Emoji 字体渲染与泰文 ICU4C 断行、SAF 打开/保存文件、Vulkan（手机）与 GLES 3.0（平板）双路径。
   - 两台均为 Adreno GPU，文档继续诚实标注“未在 Mali / PowerVR 上测试”。
