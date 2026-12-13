# RFC-0021: 宿主接口表演进机制（`TD-004`）与 1.0 C ABI 兼容规则

- 状态：**Draft（待 Claude 审定，2026-12-13）**
- 作者：Neon
- 审查者：Claude
- 关联任务 / ADR / RFC：`T4S-RFC-01`、`T4S-API-01`、`T4S-ABI-01`、`TD-004`；前置规范 `specs/1.0-stable-scope.md`（Accepted，PR #177）、`docs/tasks/phase4s-taskbook.md`（§4）、`docs/api/01-c-api-conventions.md`（§2.1、§3）、`docs/architecture/12-build-test-release.md`（§5）、`docs/architecture/07-memory-and-lifetime.md`（§1）

---

## 1. 动机

`specs/1.0-stable-scope.md`（Accepted，PR #177）已确定 Lunivect 1.0 的稳定边界（41 份公共文件、**699 个 `@stability stable` 导出符号**）。在 1.0 ABI 冻结之前，必须先解决登记于 `TECH_DEBT.md` 的结构性债务 **`TD-004`**：

1. Core 模块的 4 个核心宿主接口表（`LnvAllocator`、`LnvFileSystem`、`LnvJobExecutor`、`LnvLogSink`）与 Platform 模块的嵌入式宿主服务表（`LnvPlatformHostServices`）目前**缺少 `uint32_t size` 首字段或版本协商机制**。事实上，`LnvFileSystem` 在 Phase 1–4 中已经两次在末尾追加可选回调（`map`/`unmap` 与 `seek`），这仅在 0.x 阶段安全；一旦进入 1.0，若继续追加成员，新版本库读取旧版本宿主传入的结构体会发生**越界读与崩溃**。
2. 仓库中其余 8 个较晚设计的接口表（`LnvUiHostServices`、`LnvModelVtbl`、`LnvListModelVtbl`、`LnvListViewDelegate`、`LnvWidgetCallbacks`、`LnvLayoutResolveHooks`、`LnvMediaReader`、`LnvGpuBackendInterface`）均已采用首字段 `uint32_t size` + `LNV_DESC_HAS` 方案，但全仓尚无统一的 1.0 ABI 兼容规则文档约束结构体分类（带 `size` 可扩展结构、按值嵌入/数组元素固定布局结构、只写输出结构）、枚举演进与废弃标记（`LNV_DEPRECATED`），导致下游 `T4S-API-01` 与 `T4S-ABI-01` 缺少成文依据。

本 RFC 不新增运行时依赖、不新增模块依赖边，在 1.0 冻结前一次性完成宿主接口表演进机制与 1.0 ABI 规则的定型。

---

## 2. 全仓宿主接口表与回调结构盘点

经实盘扫描全部 41 份 `include/lunivect/` 公共头文件，仓库内全部包含函数指针的公共结构体共 **21 个**，按 1.0 稳定归属与现有 `size` 状态分为五组：

### 2.1 A 组：1.0 `stable` 已有 `uint32_t size` 的宿主接口表（6 个，保持机制并统一校验）

| 结构体 | 头文件 | 传递方式 | 1.0 处置 |
|---|---|---|---|
| `LnvUiHostServices` | `ui.h` | `const LnvUiHostServices *`（嵌入拷贝） | 保持首字段 `uint32_t size`，核对所有可选字段均用 `LNV_DESC_HAS` 守卫 |
| `LnvModelVtbl` | `ui.h` | `LnvModel { const LnvModelVtbl *vtbl; void *self; }` | 同上 |
| `LnvListModelVtbl` | `ui.h` | `LnvListModel { const LnvListModelVtbl *vtbl; void *self; }` | 同上（含可选 `index_of_key`） |
| `LnvListViewDelegate` | `ui.h` | `const LnvListViewDelegate *`（拷贝） | 同上 |
| `LnvWidgetCallbacks` | `ui.h` | `const LnvWidgetCallbacks *`（拷贝） | 同上（已含 14 个回调，文档推荐 C99 指定初始化器，对应 `#152`） |
| `LnvLayoutResolveHooks` | `layout.h` | `const LnvLayoutResolveHooks *`（借用） | 同上 |

### 2.2 B 组：1.0 `stable` 缺失 `uint32_t size` 且按指针传递的宿主接口表（5 个，**本 RFC 解决目标**）

| 结构体 | 头文件 | 当前首字段 | 传递与持有方式 | 历史/未来演进需求 |
|---|---|---|---|---|
| `LnvAllocator` | `core/alloc.h` | `alloc` | `const LnvAllocator *`（`LnvContextDesc` 借用，大量 Core 容器/API 直接接收） | 未来可能追加对齐/调试/统计可选钩子 |
| `LnvFileSystem` | `core/fs.h` | `open_read` | `const LnvFileSystem *`（`LnvContextDesc`、`lnv_fs_*`、`lnv_pak_open_fs` 借用） | 已两次追加 `map`/`unmap` 与 `seek`，1.x 可能追加 `stat`/目录遍历等可选回调 |
| `LnvJobExecutor` | `core/job.h` | `submit` | `const LnvJobExecutor *`（`LnvContextDesc`、`lnv_job_*` 借用） | 未来可能追加带优先级/亲和性提交或取消可选回调 |
| `LnvLogSink` | `core/log.h` | `write` | `const LnvLogSink *`（`LnvContextDesc`、`lnv_log_*` 借用） | 未来可能追加 `flush` 或结构化扩展回调 |
| `LnvPlatformHostServices` | `platform.h` | `user` | `const LnvPlatformHostServices *`（`LnvPlatformDesc::host`，创建时按值拷贝） | 与 `LnvUiHostServices` 对偶，1.x 可能追加 `open_url` / 文件对话框 / 拖放等宿主桥接回调 |

### 2.3 C 组：按值嵌入或数组提交的固定布局回调结构（2 个，不加 `size`）

| 结构体 | 头文件 | 原因与 1.0 ABI 约束 |
|---|---|---|
| `LnvAppCallbacks` | `app.h` | **按值嵌入在 `LnvAppDesc` 中部**（位于 `frame_stats_capacity`、`theme`、`theme_options` 之前）。即使给它加 `size`，1.x 也不可能向其追加字段（否则会偏移外层 `LnvAppDesc` 后续字段导致 ABI 破坏）。因此 `LnvAppCallbacks` 在 1.0 定为**固定布局值结构**；1.x 如需新增 App 回调，须追加至外层带 `size` 的 `LnvAppDesc` 末尾或提供独立注册函数 |
| `LnvJob` | `core/job.h` | 按数组 `LnvJob *jobs, size_t count` 提交的轻量工作项（含侵入式链表指针 `next_`），不是虚表；数组元素布局在 1.0 永久冻结 |

### 2.4 D 组：`experimental` 模块中的宿主接口表（2 个，已有 `uint32_t size`）

- `LnvMediaReader`（`media.h`，按 `specs/1.0-stable-scope.md` OQ-3 为 `experimental`）：已有首字段 `uint32_t size`，已遵循 `LNV_DESC_HAS`，无需改动。
- `LnvGpuBackendInterface`（`backend/gpu.h`，按 OQ-5 为 `experimental`）：已有首字段 `uint32_t size`，不纳入 1.0 ABI 冻结。

### 2.5 E 组：含单个回调成员的 `Desc` 结构体（6 个，均已有 `uint32_t size`）

- `LnvAnimDesc`（`animation.h`，`stable`）、`LnvTimelineDesc`（`animation.h`，`experimental`）、`LnvAudioOutputDesc`（`audio.h`，`stable`）、`LnvLayoutInstantiateDesc`（`layout.h`，`stable`）、`LnvCommandDesc`（`ui.h`，`stable`）、`LnvBindingDesc`（`ui.h`，`stable`）——均已采用首字段 `uint32_t size`。

---

## 3. 演进机制选型与详细设计（解决 `TD-004`）

### 3.1 方案对比

| 维度 | 方案 A（推荐）：首字段 `uint32_t size` + `LNV_DESC_HAS` | 方案 B：按版本号查询函数表（`query_interface(user, ver, out)`） |
|---|---|---|
| 与全仓一致性 | 与全部 40+ 个 `Desc` 结构及 A/D 组 8 个已有接口表 **100% 一致** | 引入第二套接口表协议，调用方需记两套约定 |
| C17/C++17 使用体验 | 静态常量表 `{ .size = sizeof(LnvAllocator), .alloc = ... }` 一行写完，零样板 | 即使 1 个函数的 `LnvLogSink` 也得实现版本分发回调并处理查询结果 |
| 热路径性能 | 1.0 必填字段零额外检查；可选/1.1+ 字段仅 1 次 L1 整数比较 `tbl->size >= K` | 首次查询后需拷贝缓存到内部结构，但 `lnv_alloc`/`lnv_fs_read_all` 等无状态函数每次调用仍需版本握手 |
| 内存成本 | 每个静态/上下文单例多 8 字节（`uint32_t size` + 4 字节对齐填充），零堆分配增量 | 额外函数指针 + 静态表管理代码 |

**推荐采纳方案 A**：为 B 组 5 个宿主接口表统一在首位新增 `uint32_t size;` 字段，彻底关闭 `TD-004`。

### 3.2 五个结构体的目标定义与初始化约定

```c
/* include/lunivect/core/alloc.h */
typedef struct LnvAllocator {
    uint32_t size; /* = sizeof(LnvAllocator) */
    void *(*alloc)(void *user, size_t size, size_t align);
    void *(*realloc)(void *user, void *ptr, size_t old_size, size_t new_size, size_t align);
    void (*free)(void *user, void *ptr, size_t size, size_t align);
    void *user;
} LnvAllocator;

/* include/lunivect/core/fs.h */
typedef struct LnvFileSystem {
    uint32_t size; /* = sizeof(LnvFileSystem) */
    LnvResult (*open_read)(void *user, const char *path, LnvFile **out_file);
    LnvResult (*read)(void *user, LnvFile *file, void *dst, size_t size, size_t *out_read);
    LnvResult (*size)(void *user, LnvFile *file, uint64_t *out_size);
    void (*close)(void *user, LnvFile *file);
    void *user;
    LnvResult (*map)(void *user, LnvFile *file, const void **out_data, uint64_t *out_size);
    void (*unmap)(void *user, const void *data, uint64_t size);
    LnvResult (*seek)(void *user, LnvFile *file, uint64_t offset);
} LnvFileSystem;

/* include/lunivect/core/job.h */
typedef struct LnvJobExecutor {
    uint32_t size; /* = sizeof(LnvJobExecutor) */
    LnvResult (*submit)(void *self, LnvJob *jobs, size_t count);
    bool (*help)(void *self);
    uint32_t concurrency;
    void *self;
} LnvJobExecutor;

/* include/lunivect/core/log.h */
typedef struct LnvLogSink {
    uint32_t size; /* = sizeof(LnvLogSink) */
    void (*write)(void *user, const LnvLogRecord *record);
    void *user;
    LnvLogLevel min_level;
} LnvLogSink;

/* include/lunivect/platform.h */
typedef struct LnvPlatformHostServices {
    uint32_t size; /* = sizeof(LnvPlatformHostServices) */
    void *user;
    LnvResult (*set_clipboard_text)(void *user, const char *utf8);
    LnvResult (*get_clipboard_text)(void *user, LnvStrBuf *out);
    LnvResult (*set_cursor)(void *user, uint32_t window_id, LnvSystemCursor cursor);
    LnvResult (*set_text_input)(void *user, uint32_t window_id, bool enabled, LnvRect caret);
} LnvPlatformHostServices;
```

> **字段命名核查**：注意 `LnvFileSystem` 中已有成员 `LnvResult (*size)(...)` 与首字段 `uint32_t size;` **重名**！这是一个在写代码前就必须规避的编译冲突！
> - **解决**：在 `LnvFileSystem` 中，首字段命名为 `uint32_t struct_size;`（不可与 `LNV_DESC_HAS` 通用宏冲突），**或**将函数指针 `size` 改名为 `file_size`（1.0 冻结前唯一可改名窗口，且保持全仓所有接口表首字段统一为 `uint32_t size;` 以复用 `LNV_DESC_HAS`）。
> - **推荐**：1.0 冻结前将 `LnvFileSystem::size` 回调改名为 **`file_size`**（`LnvResult (*file_size)(void *user, LnvFile *file, uint64_t *out_size)`），使首字段与全仓 50+ 结构体 100% 统一为 `uint32_t size` 并无缝适用 `LNV_DESC_HAS`；同步在 `docs/migration/0.x-to-1.0.md` 明确列出该改名（见 **OQ-1**）。

**默认初始化助手（C17/C++17 通用）**：
- 为 5 个结构体提供零值+尺寸初始化内联函数（与 `lnv_context_desc_default()`、`lnv_app_desc_default()` 风格一致，避免宏魔法与 C++17 聚合初始化差异）：
  - `lnv_allocator_init()` / `lnv_file_system_init()` / `lnv_job_executor_init()` / `lnv_log_sink_init()` / `lnv_platform_host_services_init()`（均 `LNV_INLINE`，返回全零且 `.size = (uint32_t)sizeof(T)` 的结构体）；
- 静态常量表与 C99 指定初始化器写法直接设置 `.size = (uint32_t)sizeof(T)`。
- 全部库内内置实现（`lnv_default_allocator()`、`lnv_native_file_system()`、`lnv_dir_fs_interface()`、`lnv_pak_as_file_system()`、`lnv_job_inline_executor()`、`lnv_job_pool_executor()`、`lnv_log_default_sink()`、`lnv_tracking_allocator_init()`）自动填入 `.size = (uint32_t)sizeof(T)`。

### 3.3 `size` 校验、最小尺寸与越界防护规则

1. **最小合法尺寸常量**：每个可演进接口表在 1.0 冻结基线时确定最小合法尺寸（记为 `MIN_SIZE_1_0`，见 **OQ-2**），并在对应实现文件以静态断言核对 `MIN_SIZE_1_0 <= sizeof(T)`。
2. **`LnvResult` 入口严格拒绝非法 `size`**：
   - `lnv_context_create`：若 `desc->allocator != NULL`、`desc->fs != NULL`、`desc->log != NULL`、`desc->jobs != NULL`，逐一核对 `tbl->size >= MIN_SIZE_1_0` 及对应必填回调非空；失败时返回 `LNV_ERR_INVALID_ARGUMENT`（注意分配器非法时不调用其 `alloc`）。
   - `lnv_platform_create`（`host` 后端）：若 `desc->host != NULL`，核对 `desc->host->size >= MIN_SIZE_1_0`，拷贝时仅按 `LNV_DESC_HAS` 逐字段读取（或按 `min(desc->host->size, sizeof(LnvPlatformHostServices))` 拷贝到零初始化内部副本），绝不越界读取旧宿主结构。
   - 独立函数入口：`lnv_tracking_allocator_init`、`lnv_fs_read_all`、`lnv_fs_view_open`、`lnv_dir_fs_create`、`lnv_pak_open_fs`、`lnv_job_submit`、`lnv_job_parallel_for`、`lnv_log_ring_init` 等在调用自定义表前校验 `tbl->size >= MIN_SIZE_1_0`，非法返回 `LNV_ERR_INVALID_ARGUMENT`。
3. **非 `LnvResult` 热路径的零越界防护**：
   - `lnv_alloc` / `lnv_realloc` / `lnv_free`、`lnv_log_writev` / `lnv_log_write`、`lnv_job_group_wait` 遇到 `tbl->size < MIN_SIZE_1_0` 时：Debug 下触发 `LNV_ASSERT` 立即暴露漏填 `.size` 的编码错误；Release 下不越界读取（`lnv_alloc`/`realloc` 返回 `NULL`，`lnv_free`/`lnv_log_write*`/`lnv_job_group_wait` 安全空返回）。
   - `1.0` 已验证通过后，1.0 必填字段在热路径直接调用；任何 `1.1+` 新追加的可选回调必须通过 `LNV_DESC_HAS(tbl, Type, field) && tbl->field != NULL` 守护。
4. **前向兼容（`tbl->size > sizeof(Type)`）**：
   - 当未来 `1.x` 头文件编译的调用方把更大的 `tbl->size` 传入 `1.0` 动态库时，按 **OQ-3** 决定接受并忽略尾部未知可选字段（与现有 `LNV_DESC_HAS` 一致）。

---

## 4. Lunivect 1.0 C ABI 兼容规则（适用于全部 1.x 版本）

本节规则约束 `specs/1.0-stable-scope.md` 中定案的全部 **699 个 `@stability stable` 导出符号**及相关公共类型，并将由 `T4S-ADR-01`（`ADR-0018`）与 `T4S-ABI-01` 转化为自动化 CI 门禁。

### 4.1 导出符号规则

- 在 `1.x`（`1.0.0` ≤ 版本 `< 2.0.0`）周期内，任何 `@stability stable` 符号**禁止删除、禁止改名、禁止修改参数数量/类型/顺序、禁止修改返回类型与调用约定**；
- 允许新增 `@stability stable` 或 `@stability experimental` 符号（次版本 `1.y.0` 递增）；
- 单个动态库 `Lunivect::Lunivect`（`LNV_BUILD_SHARED=ON`）在 Windows / Linux / macOS / Android 上仅允许导出 `LNV_API` 声明的 `lnv_*` 符号，禁止泄露任何第三方库或内部符号（由 `shared.exports` 守卫）。

### 4.2 公共结构体四分类与演进规则

| 类别 | 识别特征 | 代表类型 | 1.x 允许的变化 | 1.x 禁止的变化 |
|---|---|---|---|---|
| **① 带 `size` 输入/接口表结构** | 首字段为 `uint32_t size`，由调用方填 `sizeof(T)` 并以 `const T *` 传入 | `LnvContextDesc`、`LnvWindowDesc`、`LnvAllocator`、`LnvFileSystem`、`LnvUiHostServices`、`LnvWidgetCallbacks` 等 | 仅允许在**末尾追加可选字段**，且旧程序不传（`size` 较小）或传零值时保持 1.0 语义 | 删除/重排/改类型/改对齐既有字段；要求新追加字段非零才工作 |
| **② 带 `size` 输出查询结构** | 首字段为 `uint32_t size`，由调用方先填 `sizeof(T)` 再以 `T *` 传入由库填写 | `LnvPlatformRawInputCaps`（及未来 `1.x` 扩展查询结构） | 仅允许在**末尾追加字段**；库写入不得超出调用方传入的 `out->size` | 不检查 `out->size` 直接整结构 `memset`/`memcpy` 写越界 |
| **③ 固定布局值 / 输出 / 数组元素 / 值嵌入结构** | 无 `size` 字段（含纯值类型、按值嵌入外层结构的子结构、数组元素、只写 `void` 输出结构） | `LnvRect`、`LnvEvent`、`LnvAppCallbacks`、`LnvGpuCaps`、`LnvPlatformCaps`、`LnvPropertyDesc`、`LnvEventDesc`、`LnvJob`、`LnvAudioSpec`、`LnvAudioPosition`、`LnvGpuRenderPassDesc`、`LnvGpuBindGroupDesc`、`LnvGlyphRasterDesc` | **1.x 内完全冻结**（`sizeof`、`_Alignof`、所有成员 `offsetof` 零变化）；需新能力时新增函数或独立的 ①/② 类结构体 | 追加任何字段、更改任何字段类型/顺序/数组长度 |
| **④ 不透明指针与生成式句柄** | 头文件仅前向声明 `typedef struct LnvFoo LnvFoo;` 或 `typedef struct LnvBar { uint64_t id; } LnvBar;` | `LnvContext *`、`LnvUi *`、`LnvNode`、`LnvGpuTexture`、`LnvAudioStream` | 不透明结构内部布局可任意演进；生成式句柄保持 8 字节，新对象从 `07-memory-and-lifetime.md` §1 空闲段分配新标签 | 改变句柄布局或复用已废弃对象标签 |

### 4.3 枚举与位标志规则

- 所有公共枚举与位标志均以定宽无符号整数 `typedef uint32_t LnvXxx;` + `#define LNV_XXX_... <N>u` 声明（绝不使用依赖编译器位宽的原生 C `enum` 作为结构体成员或参数）；
- `1.x` 仅允许追加新常量值/新标志位，**禁止修改、删除或复用既有数值**；
- 所有接收位标志的稳定函数遇到未知标志位必须返回 `LNV_ERR_INVALID_ARGUMENT` 或 `LNV_ERR_UNSUPPORTED`（`LNV_GPU_IMPORT_ASSUME_DIRTY`、`LnvContextDesc::flags` 等既有模式）。

### 4.4 废弃标记（`LNV_DEPRECATED`）

在 `include/lunivect/config.h` 中定义跨编译器废弃宏（纯标准编译器属性，不引入宏魔法，兼容 C17 与 C++17）：

```c
#if !defined(LNV_DEPRECATED)
#  if defined(LNV_DISABLE_DEPRECATION_WARNINGS)
#    define LNV_DEPRECATED(msg)
#  elif defined(LNV_COMPILER_MSVC)
#    define LNV_DEPRECATED(msg) __declspec(deprecated(msg))
#  elif defined(LNV_COMPILER_GNU_LIKE)
#    define LNV_DEPRECATED(msg) __attribute__((deprecated(msg)))
#  else
#    define LNV_DEPRECATED(msg)
#  endif
#endif
```

- 废弃规则：`1.0.0` 基线不含废弃符号；`1.x` 中若标记某 `stable` 符号为 `LNV_DEPRECATED("use lnv_... instead")`，该符号**必须至少保留至 `2.0.0` 主版本之前**，不得在任何 `1.y` 次版本删除。

### 4.5 `@stability experimental` 演进与晋升规则

- `specs/1.0-stable-scope.md` 中定案的 197 个 `experimental` 导出符号及其专用结构体可在 `1.x` 次版本按需调整，并在发行说明中明确标注；
- `experimental` 符号成熟后经架构师审查通过可晋升为 `@stability stable`，自晋升版本起纳入 `T4S-ABI-01` ABI 基线快照；
- 禁止任何 `@stability stable` 结构体或函数签名新增对 `@stability experimental` 类型的依赖（维持 `specs/1.0-stable-scope.md` §4 OQ-2/OQ-5 已确立的零反向引用不变式）。

---

## 5. 待架构师定案的未决问题（OQ-1 – OQ-4）

### OQ-1：`LnvFileSystem` 首字段与现有 `size` 回调重名处理

- **事实**：`LnvFileSystem` 现有成员 `LnvResult (*size)(void *user, LnvFile *file, uint64_t *out_size)`，与统一首字段 `uint32_t size` 冲突。
- **方案 A（推荐）**：1.0 冻结前将回调 `size` 改名为 **`file_size`**，使首字段与全仓统一为 `uint32_t size` 并直接复用 `LNV_DESC_HAS`；改名写入 `docs/migration/0.x-to-1.0.md`。
- **方案 B**：保留回调名 `size`，将 `LnvFileSystem` 首字段命名为 `uint32_t struct_size`，并为其单写专用检查宏（缺点：打破全仓统一的 `.size` 约定与 `LNV_DESC_HAS`）。

### OQ-2：宿主接口表 1.0 最小合法尺寸 `MIN_SIZE_1_0` 口径

- **方案 A（推荐）**：每个 1.0 稳定接口表的最小合法尺寸直接冻结为 **`1.0.0` 的完整 `sizeof(T)`**（例如 `LnvFileSystem` 覆盖到 `seek`，`LnvPlatformHostServices` 覆盖到 `set_text_input`），以具名常量记录于内部实现并用 `_Static_assert` 锁定。理由：1.0.0 是首个稳定版本，不存在“1.0 之前的稳定旧二进制”，统一要求 `size >= MIN_SIZE_1_0`（即 1.0.0 完整尺寸）语义最简单、零半残版本状态；进入 1.1+ 后，新追加的字段位于 `MIN_SIZE_1_0` 之后，1.0 旧程序传 `MIN_SIZE_1_0` 可无缝运行。
- **方案 B**：仅将最小尺寸设为最后一个“必填”1.0 字段的末尾（如 `LnvFileSystem` 到 `user`，不含 `map`/`unmap`/`seek`），允许调用方只传前半段结构体。缺点：对 1.0 尚无历史包袱时反而增加了结构体截断构造的复杂性。

### OQ-3：前向兼容（`tbl->size > sizeof(CurrentType)`）与其余 3 个无 `size` `Desc` 结构

1. **前向 `size`（`tbl->size > sizeof(CurrentType)`）**：
   - **方案 A（推荐）**：接受并忽略尾部未知可选字段（与现有 `LNV_DESC_HAS` 全仓行为一致）。
   - **方案 B**：拒绝 `size > sizeof(CurrentType)` 返回 `LNV_ERR_UNSUPPORTED`。
2. **审计发现的 3 个无 `size` `stable` `Desc` 结构**（`LnvGlyphRasterDesc`、`LnvGpuRenderPassDesc`、`LnvGpuBindGroupDesc`）与 2 个无 `size` `Caps` 输出结构（`LnvGpuCaps`、`LnvPlatformCaps`）：
   - **方案 A（推荐）**：五者均归入 §4.2 第 ③ 类（1.0 固定布局结构），不改现有签名；`LnvGpuCaps`/`LnvPlatformCaps` 的 1.x 扩展沿用 `RFC-0018` `LnvPlatformRawInputCaps` 的独立带 `size` 查询结构模式；Phase 6 深度模板渲染通道新增 `lnv_gpu_cmd_begin_render_pass_ex`。
   - **方案 B**：仅在 1.0 前为 `LnvGlyphRasterDesc`（Phase 2 已扩展过一次 `foreground`/`palette`）和/或 `LnvGpuRenderPassDesc` 补充 `uint32_t size`。

### OQ-4：非 `LnvResult` 热路径函数遇到非法 `size` 的行为

- **方案 A（推荐）**：`lnv_alloc` / `lnv_realloc` / `lnv_free`、`lnv_log_writev` / `lnv_log_write`、`lnv_job_group_wait` 遇到 `tbl->size < MIN_SIZE_1_0` 时，Debug 下 `LNV_ASSERT` 快速失败，Release 下安全空退化（返回 `NULL` 或无操作，绝不越界读取）；全部返回 `LnvResult` 的入口（含 `lnv_context_create`、`lnv_platform_create`、`lnv_fs_*`、`lnv_pak_open_fs`、`lnv_job_submit`）一律返回 `LNV_ERR_INVALID_ARGUMENT`。
- **方案 B**：热路径函数不做 `size` 检查，仅在 `lnv_context_create` 等构造入口校验（缺点：直接向 `lnv_alloc`/`lnv_log_write` 传自定义表的调用方在 Release 下无越界保护）。

---

## 6. 迁移影响与验证计划（在 `T4S-API-01` 落地）

本 RFC 转为 `Accepted` 后，由 `T4S-API-01` 实施并补齐以下自动化验证：

1. **全仓调用点更新**：为 B 组 5 个结构体添加 `uint32_t size`（及 OQ-1 定案的 `LnvFileSystem::file_size`）并更新 `src/`、`tests/`、`examples/`、`apps/`、`tools/` 全部字面量初始化点与 `SKILL.md` / `docs/api/` / `docs/migration/0.x-to-1.0.md`。
2. **宿主接口表版本演进单元测试（6 组，ASan+UBSan 全覆盖）**：
   - 正常 1.0 尺寸（`size == sizeof(T)`）与初始化助手均工作；
   - `size == 0` 被所有 `LnvResult` 入口以 `LNV_ERR_INVALID_ARGUMENT` 拒绝；
   - `size == MIN_SIZE_1_0 - 1`（过小尺寸）被拒绝且绝不解引用任何回调或越界读；
   - 模拟旧版/更小尺寸 + 尾部紧邻不可读保护页（或 ASan 红区），验证可选回调（`map`/`unmap`/`seek`、`help`、`set_text_input` 等）与未来扩展检查绝不越界读；
   - 模拟前向更大尺寸（`struct { LnvFileSystem base; uintptr_t extra; }`，按 OQ-3 定案验证接受或拒绝）；
   - `LNV_DEPRECATED` 在 MSVC / Clang / GCC 下 C17 与 C++17 双编译验证（含 `LNV_DISABLE_DEPRECATION_WARNINGS` 静默开关）。
3. **跨头 ABI 门禁衔接**：`T4S-ABI-01`（依据 `ADR-0018`）对 §4.2 第 ③ 类固定布局结构体与所有 `stable` 接口表 1.0 字段生成编译期 `_Static_assert(sizeof/alignof/offsetof)` 回归测试，确保 1.x 零静默偏移。
