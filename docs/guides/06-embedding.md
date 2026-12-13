# 6. 嵌入既有 D3D11 / Vulkan / Metal 引擎

Lunivect 支持像 Dear ImGui 一样嵌入到已有的 C/C++ 应用或游戏引擎中：**不接管宿主的窗口、消息循环、线程模型或 GPU 设备**，你可以只嵌入 `Render2D`，也可以嵌入完整的 `UI + Layout`。

完整可编译示例：
- D3D11 嵌入：[`examples/embed-d3d11/main.c`](../../examples/embed-d3d11/main.c)
- Vulkan 嵌入：[`examples/embed-vulkan/main.c`](../../examples/embed-vulkan/main.c)
- 完整 UI 嵌入：[`examples/embed-ui/main.c`](../../examples/embed-ui/main.c)

## 6.1 导入宿主 GPU 设备与纹理

根据宿主的图形后端包含对应公共头文件（纯 C17/C++17，不暴露操作系统私有头）：
- Direct3D 11：`include/lunivect/gpu_d3d11.h` → `lnv_gpu_device_import_d3d11` + `lnv_gpu_texture_import_d3d11`
- Vulkan：`include/lunivect/gpu_vulkan.h` → `lnv_gpu_device_import_vulkan` + `lnv_gpu_texture_import_vulkan`
- Metal：`include/lunivect/gpu_metal.h` → `lnv_gpu_device_import_metal` + `lnv_gpu_texture_import_metal`

关键契约（详见 [GPU API 参考](../api/reference/gpu.md)）：
1. **宿主设备生命周期**：Lunivect 持有导入设备的引用，**宿主在 Lunivect 仍在使用该设备期间不得强制释放或析构其底层上下文**；销毁顺序应为先销毁 `LnvUi` / `LnvRender2D` / `LnvGpuDevice`，再销毁宿主 GPU 设备。
2. **不创建交换链、不主动 Submit/Present**：嵌入模式下，每帧把宿主的命令列表/命令缓冲与当前后台缓冲纹理传给 Lunivect 录制，提交与呈现完全由宿主控制。
3. **稳态零分配**：每帧导入临时纹理包装走内部空闲链表复用，稳态帧零堆分配。

## 6.2 宿主平台服务（`LnvPlatformHostServices`）

嵌入完整 UI 时，使用 `LnvPlatformHostServices` 把剪贴板、光标切换与输入法位置通知桥接回宿主窗口系统：

```c
#include "lunivect/platform.h"

LnvPlatformHostServices host = lnv_platform_host_services_init(); /* 必填 .size */
host.set_cursor = my_host_set_cursor;
host.get_clipboard_text = my_host_get_clipboard;
host.set_clipboard_text = my_host_set_clipboard;
host.set_text_input = my_host_set_text_input;
host.user = my_window_ctx;

LnvPlatformDesc pd = lnv_platform_desc_default();
pd.backend = LNV_PLATFORM_BACKEND_HOST;
pd.host = &host;
LnvPlatform *platform = NULL;
if (lnv_platform_create(ctx, &pd, &platform) == LNV_OK) {
    /* 宿主循环结束后销毁 platform */
    lnv_platform_destroy(platform);
}
```

然后在宿主事件循环中把鼠标、键盘与 IME 事件翻译为 `LnvEvent` 并调用 `lnv_ui_push_event(ui, &ev)`。

## 6.3 帧内录制顺序

在宿主的每帧渲染循环中：
1. 推送本帧累计的输入事件（`lnv_ui_push_event`）；
2. 调用 `lnv_ui_begin_frame(ui, &fi)` 与 `lnv_ui_update(ui)`；
3. 导入宿主本帧的后台纹理（`lnv_gpu_texture_import_{d3d11,vulkan,metal}`），并在 Vulkan/Metal 嵌入模式下绑定本帧宿主命令缓冲（`lnv_gpu_vulkan_set_command_buffer` / `lnv_gpu_metal_set_command_buffer`）；
4. 调用 `lnv_gpu_begin_frame(dev, NULL)` → `lnv_render2d_begin(r2d, &target, &canvas)` → `lnv_ui_draw(ui, canvas)` → `lnv_render2d_end(r2d, canvas, NULL)` → `lnv_gpu_end_frame(dev)`；
5. 由宿主自行提交命令缓冲并 Present。

## 6.4 宿主设备丢失恢复

当宿主检测到设备重置（如 D3D11 `DXGI_ERROR_DEVICE_REMOVED`）并重建自身 GPU 设备后：
1. 调用 `lnv_gpu_device_lost(dev)` 标记旧资源失效；
2. 传入宿主的新设备调用 `lnv_gpu_device_restore_d3d11` 或 `lnv_gpu_device_restore_metal`（Vulkan 嵌入按需重建导入设备），Lunivect 会自动重建内部管线与图集，无需重建整个 UI 树。

## 6.5 多线程保护说明（D3D11 + 视频）

若宿主自行创建的 D3D11 设备同时启用了试验性 `Lunivect::Media` 硬件视频解码，但宿主未开启 `ID3D11Multithread::SetMultithreadProtected(TRUE)`，Lunivect **不会擅自修改宿主设备状态**，而是自动安全退回 CPU 上传路径并上报 `LNV_MEDIA_HW_FALLBACK_DEVICE_NOT_MULTITHREAD`（见 [RFC-0019](../rfc/0019-media-video-player-and-subtitles.md)）。
