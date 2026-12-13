# 4. Layout 声明式布局与工具链

`Lunivect::Layout` 允许用纯声明式 `.lnvl` 文件（严格 Lua 5.4 子集，可被标准 Lua 语法解析）描述界面树、组件、主题、条件显示、列表重复与数据绑定，并在开发期热重载或在发布期预编译为 `.lnvlb` 二进制。

完整规范见 [RFC-0015](../rfc/0015-layout-v1.md)、[`specs/layout.ebnf`](../../specs/layout.ebnf) 与 [Layout API 参考](../api/reference/layout.md)；可编译示例见 [`examples/layout-demo/`](../../examples/layout-demo/)。

## 4.1 `.lnvl` 基础写法

```lua
-- hello.lnvl
return Window {
    width = 100%, height = 100%,
    Column {
        padding = 16, gap = 12,
        Text { id = "title", text = bind("app.title"), fontSize = 20 },
        Row {
            gap = 8,
            Button { text = "Increment", onClick = handler("on_inc") },
            Text { text = bind(fmt("Count: {}", count)) },
        },
        Grid {
            columns = "1fr 1fr", gap = 8,
            Panel { ["Grid.row"] = 0, ["Grid.column"] = 0, Text { text = "Left" } },
            Panel { ["Grid.row"] = 0, ["Grid.column"] = 1, Text { text = "Right" } },
        },
    },
}
```

核心要点：
- **带点的附加属性必须使用方括号引号语法**：`["Grid.row"] = 0`、`["Dock.side"] = "left"`、`["SplitView.size"] = 260`、`["TabView.title"] = "General"`；
- **组件与条件/重复**：支持顶层 `Component { name = "...", props = { ... }, ... }`、`Theme { ... }`、`when = bind(...)` 与 `Repeat { items = bind("items"), as = "item", index = "i", ... }`；
- **动态下标限制（v1）**：每条模型路径最多包含一个动态下标（如 `tracks[index].title`），总路径段数上限 16 段；
- **数值格式**：浮点数解析与 `fmt` 格式化严格采用与 locale 无关的 `"C"` 规则（小数点始终为 `.`）。

## 4.2 在 C 代码中加载、绑定与差量热重载

```c
#include "lunivect/layout.h"

LnvStoreDesc sd = lnv_store_desc_default();
LnvLayoutLoadDesc ld = lnv_layout_load_desc_default();
LnvLayoutInstantiateDesc id = lnv_layout_instantiate_desc_default();
LnvStore *store = NULL;
LnvLayoutDoc *doc = NULL;
LnvLayoutInstance *inst = NULL;
LnvLayoutDiagList *diags = NULL;
LnvValue val;

TRY(ctx, lnv_store_create(ctx, &sd, &store));
memset(&val, 0, sizeof(val));
val.type = LNV_VALUE_STRING;
val.u.str.ptr = "Lunivect Demo";
val.u.str.len = strlen(val.u.str.ptr);
TRY(ctx, lnv_store_set(store, "app.title", &val));

memset(&val, 0, sizeof(val));
val.type = LNV_VALUE_INT32;
val.u.i = 0;
TRY(ctx, lnv_store_set(store, "count", &val));

TRY(ctx, lnv_ui_register_handler(ui, "on_inc", my_on_inc, store));
TRY(ctx, lnv_layout_load_uri(ctx, "res://hello.lnvl", &ld, &doc, &diags));

id.model = lnv_store_model(store);
TRY(ctx, lnv_layout_instantiate(ui, doc, &id, &inst));
```

- 生产环境可将 `layoutc build` 生成的 `.lnvlb` 通过 `lnv_layout_load_binary` 加载，跳过文本词法/语法分析（实测 1000 节点仅约 1.6 ms，且与 `.lnvl` 渲染逐像素一致）；
- 开发期在文件变化时重新加载 `new_doc` 并调用 `lnv_layout_apply_patch(inst, new_doc, ...)` 进行**差量热重载**：相同 `id` 的 `TextField` 文本/光标、`ScrollView` 滚动位置与当前焦点会自动保留。

## 4.3 `layoutc` 命令行工具

构建目标 `layoutc`（仅依赖 `Lunivect::Core`，零图形依赖）提供三个子命令：

```sh
layoutc check ui/main.lnvl                     # 静态语法/类型/属性/绑定字节码校验
layoutc build ui/main.lnvl -o out/main.lnvlb   # 编译为二进制 .lnvlb
layoutc fmt --check ui/main.lnvl               # 无损格式化校验（去掉 --check 原地格式化）
```

## 4.4 `lnvl-ls` 语言服务器（LSP）

构建目标 `lnvl-ls`（`tools/lnvl-ls/`，同样仅依赖 `Lunivect::Core`）通过标准输入输出提供 JSON-RPC 2.0 LSP 服务：
- 支持 `utf-8` / `utf-16` 位置编码协商、增量同步（万行文档单字符编辑 P95 ≈ 4.1 ms）、实时诊断与 QuickFix、文档格式化、控件/属性/枚举补全、悬停文档、跳转定义、符号重命名、语义高亮与颜色装饰器。
- 在支持自定义 LSP 的编辑器（VS Code / Neovim / Helix / Zed）中将 `.lnvl` 关联至 `lnvl-ls` 可执行文件即可启用。

下一步：[5. Audio 音频播放与时钟同步](05-audio-and-clocks.md)。
