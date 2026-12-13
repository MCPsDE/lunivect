# 5. Audio 音频播放与时钟同步

`Lunivect::Audio` 提供跨平台低延迟音频输出、无锁命令与环形缓冲供流、总线/DSP 管线以及音频时钟输出，适合音乐播放器、音游与多媒体工具。

完整接口见 [Audio API 参考](../api/reference/audio.md) 与 [RFC-0012](../rfc/0012-audio-api.md)；完整示例见 [`apps/player-demo/`](../../apps/player-demo/)。

## 5.1 设备模式选择

在 `LnvAudioEngineDesc::mode` 中指定输出模式：

| 模式 | 语义 | 适用场景 | 平台支持 |
|---|---|---|---|
| `LNV_AUDIO_MODE_SHARED` | 系统混音共享模式（默认） | 绝大多数桌面/移动应用 | Windows WASAPI、macOS CoreAudio、Linux PulseAudio/ALSA、Android AAudio |
| `LNV_AUDIO_MODE_EXCLUSIVE` | 独占低延迟模式 | 音游、实时监听 | Windows WASAPI 独占、macOS CoreAudio 独占、Linux ALSA、Android AAudio 独占 |
| `LNV_AUDIO_MODE_BITPERFECT` | 逐样本无损直通（不重采样、不混音、不调增益） | Hi-Fi 播放器 | Windows WASAPI 独占、macOS CoreAudio、Linux ALSA（硬件格式不匹配时返回 `LNV_ERR_UNSUPPORTED`；Android 1.0 返回 `UNSUPPORTED`） |

当 `mode = LNV_AUDIO_MODE_SHARED` 时，流采样率与设备采样率不一致会自动经内置 `SpeexDSP` 高质量重采样器（稳态零分配）转换。

## 5.2 实时音频线程铁律

Lunivect 音频引擎严格分离**属主控制线程**与**实时音频回调线程**：
- 属主线程负责创建/销毁流、总线、EQ/限幅器/抽头、以及向 `lnv_audio_stream_write_pcm` 写入 PCM 数据；
- **实时音频回调路径绝不分配堆内存、绝不加阻塞锁、绝不做文件/网络 IO、绝不格式化日志**；
- 属主线程与音频线程通过无锁 SPSC 命令队列与快照原子序号（seqlock）通信，确保零欠载与零数据竞争。

## 5.3 基本播放流程

```c
#include "lunivect/audio.h"

LnvAudioEngineDesc ed = lnv_audio_engine_desc_default();
LnvAudioEngine *engine = NULL;
TRY(ctx, lnv_audio_engine_create(ctx, &ed, &engine));

LnvAudioOutputDesc od = lnv_audio_output_desc_default();
od.mode = LNV_AUDIO_MODE_SHARED;
od.sample_rate = 48000u;
od.channels = 2u;
LnvAudioOutput *output = NULL;
TRY(ctx, lnv_audio_output_open(engine, &od, &output));

LnvAudioStreamDesc sd = lnv_audio_stream_desc_default();
sd.sample_rate = 48000u;
sd.channels = 2u;
sd.format = LNV_AUDIO_FORMAT_F32;
LnvAudioStream stream = {0u};
TRY(ctx, lnv_audio_stream_create(output, &sd, &stream));
TRY(ctx, lnv_audio_stream_play(output, stream));
/* 在解码/供流线程持续调用 lnv_audio_stream_write_pcm(output, stream, ...) */
```

- **内置稳定 DSP（`@stability stable`）**：总线（`LnvAudioBus`、`lnv_audio_bus_create`）、级联双二阶均衡器与前视砖墙限幅器（`lnv_audio_dsp_create`）与无锁频谱抽头（`LnvAudioTap`，KISS FFT）；
- **时钟同步（`LnvClockMap`）**：从 `lnv_audio_stream_position` 读取带有系统单调时间戳的播放位置，喂入 Core 的 `LnvClockMap`（稳健线性拟合）即可将音频时钟平滑映射到显示帧时钟，驱动歌词滚动、动画时间线（`LnvTimeline`）或音游判定。

## 5.4 `@stability experimental` 边界说明

在 1.0 稳定化范围（[`specs/1.0-stable-scope.md`](../../specs/1.0-stable-scope.md)）中：
- `Lunivect::Audio` 的核心播放、时钟、总线、EQ、限幅与频谱抽头为 **`@stability stable`**；
- 独立变速变调（`LnvAudioStretch`）、BPM 检测（`LnvAudioBpm`）、波形金字塔构建器（`LnvAudioWaveformBuilder`）以及整个 `Lunivect::Media`（音频/视频解码、字幕、`VideoView`）与 `Lunivect::Game2D` 模块在 1.0 中标注为 **`@stability experimental`**，可在 1.x 次版本中按需演进。

下一步：[6. 嵌入既有 D3D11 / Vulkan / Metal 引擎](06-embedding.md)。
