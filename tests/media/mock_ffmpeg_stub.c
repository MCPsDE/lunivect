/*
 * Minimal ABI-faithful mock libavutil / libavcodec shared libraries (T4S-TEST-01, ADR-0008).
 * SPDX-License-Identifier: MIT
 *
 * Tests Lunivect Media's runtime-dlopen FFmpeg loader across 59/57, 61/59, and mismatch
 * major ABI pairs without distributing or statically linking FFmpeg.
 * Compile with -DMOCK_IS_AVUTIL=1 -DMOCK_AVUTIL_MAJOR=<57|58|59>
 *           or -DMOCK_IS_AVCODEC=1 -DMOCK_AVCODEC_MAJOR=<59|60|61|99>.
 */
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#  define MOCK_EXPORT __declspec(dllexport)
#else
#  define MOCK_EXPORT __attribute__((visibility("default")))
#endif

/* Pixel format IDs returned by mock av_get_pix_fmt(). */
#define MOCK_PIX_YUV420P     0
#define MOCK_PIX_NV12        23
#define MOCK_PIX_YUV420P10LE 62
#define MOCK_PIX_P010LE      161

#define MOCK_FRAME_W 16
#define MOCK_FRAME_H 8

/* Must match struct tag `FfAvPacket_` in src/media/media_video_ffmpeg.c so Clang
 * UBSan `-fsanitize=function` sees identical indirect call function types. */
typedef struct FfAvPacket_ {
    void    *buf;
    int64_t  pts;
    int64_t  dts;
    uint8_t *data;
    int      size;
} FfAvPacket_;

typedef struct MockAvRational_ {
    int num;
    int den;
} MockAvRational_;

/* Exact ABI-frozen prefix of AVFrame for libavutil 57 / 58 / 59 (FF_API_FRAME_KEY < 60),
 * followed by inline plane storage owned by avutil so avcodec never allocates across DLL heaps. */
typedef struct MockAvFrame_ {
    uint8_t         *data[8];
    int              linesize[8];
    uint8_t        **extended_data;
    int              width;
    int              height;
    int              nb_samples;
    int              format;
    int              key_frame;
    int              pict_type;
    MockAvRational_  sample_aspect_ratio;
    int64_t          pts;
    /* Private storage after ABI prefix (16x8 * 2 Bpp = 256 B max per plane). */
    uint8_t          plane_buf[3][512];
} MockAvFrame_;

#if defined(__LP64__) || defined(_WIN64) || defined(__aarch64__) || defined(__x86_64__)
typedef char mock_assert_linesize_[offsetof(MockAvFrame_, linesize) == 64u ? 1 : -1];
typedef char mock_assert_extdata_[offsetof(MockAvFrame_, extended_data) == 96u ? 1 : -1];
typedef char mock_assert_width_[offsetof(MockAvFrame_, width) == 104u ? 1 : -1];
typedef char mock_assert_height_[offsetof(MockAvFrame_, height) == 108u ? 1 : -1];
typedef char mock_assert_format_[offsetof(MockAvFrame_, format) == 116u ? 1 : -1];
typedef char mock_assert_keyframe_[offsetof(MockAvFrame_, key_frame) == 120u ? 1 : -1];
typedef char mock_assert_pict_[offsetof(MockAvFrame_, pict_type) == 124u ? 1 : -1];
typedef char mock_assert_sar_[offsetof(MockAvFrame_, sample_aspect_ratio) == 128u ? 1 : -1];
typedef char mock_assert_pts_[offsetof(MockAvFrame_, pts) == 136u ? 1 : -1];
#endif

#ifdef MOCK_IS_AVUTIL

MOCK_EXPORT unsigned avutil_version(void);
MOCK_EXPORT void *av_frame_alloc(void);
MOCK_EXPORT void av_frame_free(void **frame);
MOCK_EXPORT void av_frame_unref(void *frame);
MOCK_EXPORT int av_get_pix_fmt(const char *name);

MOCK_EXPORT unsigned avutil_version(void)
{
    return ((unsigned)(MOCK_AVUTIL_MAJOR) << 16) | (10u << 8) | 100u;
}

MOCK_EXPORT void *av_frame_alloc(void)
{
    return calloc(1u, sizeof(MockAvFrame_));
}

MOCK_EXPORT void av_frame_unref(void *frame)
{
    MockAvFrame_ *f = (MockAvFrame_ *)frame;
    if (f == NULL) return;
    memset(f->data, 0, sizeof(f->data));
    memset(f->linesize, 0, sizeof(f->linesize));
    f->extended_data = NULL;
    f->width = 0;
    f->height = 0;
    f->nb_samples = 0;
    f->format = -1;
    f->key_frame = 0;
    f->pict_type = 0;
    f->pts = 0;
}

MOCK_EXPORT void av_frame_free(void **frame)
{
    if (frame == NULL || *frame == NULL) return;
    av_frame_unref(*frame);
    free(*frame);
    *frame = NULL;
}

MOCK_EXPORT int av_get_pix_fmt(const char *name)
{
    if (name == NULL) return -1;
    if (strcmp(name, "yuv420p") == 0) return MOCK_PIX_YUV420P;
    if (strcmp(name, "yuv420p10le") == 0) return MOCK_PIX_YUV420P10LE;
    if (strcmp(name, "nv12") == 0) return MOCK_PIX_NV12;
    if (strcmp(name, "p010le") == 0) return MOCK_PIX_P010LE;
    return -1;
}

#endif /* MOCK_IS_AVUTIL */

#ifdef MOCK_IS_AVCODEC

typedef struct MockAvCtx_ {
    int     opened;
    int     has_frame;
    int     flushed;
    uint8_t fmt_tag;
    uint8_t val_y;
    uint8_t val_u;
    uint8_t val_v;
    int64_t pts;
} MockAvCtx_;

static const int k_mock_codec_h264_ = 1;
static const int k_mock_codec_hevc_ = 2;
static const int k_mock_codec_vp9_  = 3;
static const int k_mock_codec_vp8_  = 4;
static const int k_mock_codec_av1_  = 5;

MOCK_EXPORT unsigned avcodec_version(void);
MOCK_EXPORT const void *avcodec_find_decoder_by_name(const char *name);
MOCK_EXPORT void *avcodec_alloc_context3(const void *codec);
MOCK_EXPORT void avcodec_free_context(void **avctx);
MOCK_EXPORT int avcodec_open2(void *avctx, const void *codec, void **options);
MOCK_EXPORT int avcodec_send_packet(void *avctx, const FfAvPacket_ *pkt);
MOCK_EXPORT int avcodec_receive_frame(void *avctx, void *frame);
MOCK_EXPORT void avcodec_flush_buffers(void *avctx);
MOCK_EXPORT FfAvPacket_ *av_packet_alloc(void);
MOCK_EXPORT void av_packet_free(FfAvPacket_ **pkt);
MOCK_EXPORT int av_new_packet(FfAvPacket_ *pkt, int size);
MOCK_EXPORT void av_packet_unref(FfAvPacket_ *pkt);

MOCK_EXPORT unsigned avcodec_version(void)
{
    return ((unsigned)(MOCK_AVCODEC_MAJOR) << 16) | (5u << 8) | 100u;
}

MOCK_EXPORT const void *avcodec_find_decoder_by_name(const char *name)
{
    if (name == NULL) return NULL;
    if (strcmp(name, "h264") == 0) return &k_mock_codec_h264_;
    if (strcmp(name, "hevc") == 0) return &k_mock_codec_hevc_;
    if (strcmp(name, "vp9") == 0) return &k_mock_codec_vp9_;
    if (strcmp(name, "vp8") == 0) return &k_mock_codec_vp8_;
    if (strcmp(name, "av1") == 0) return &k_mock_codec_av1_;
    return NULL;
}

MOCK_EXPORT void *avcodec_alloc_context3(const void *codec)
{
    (void)codec;
    return calloc(1u, sizeof(MockAvCtx_));
}

MOCK_EXPORT void avcodec_free_context(void **avctx)
{
    if (avctx == NULL || *avctx == NULL) return;
    free(*avctx);
    *avctx = NULL;
}

MOCK_EXPORT int avcodec_open2(void *avctx, const void *codec, void **options)
{
    MockAvCtx_ *c = (MockAvCtx_ *)avctx;
    (void)options;
    if (c == NULL || codec == NULL) return -22;
    c->opened = 1;
    c->has_frame = 0;
    c->flushed = 0;
    return 0;
}

MOCK_EXPORT void avcodec_flush_buffers(void *avctx)
{
    MockAvCtx_ *c = (MockAvCtx_ *)avctx;
    if (c == NULL) return;
    c->has_frame = 0;
    c->flushed = 0;
}

MOCK_EXPORT int avcodec_send_packet(void *avctx, const FfAvPacket_ *pkt)
{
    MockAvCtx_ *c = (MockAvCtx_ *)avctx;
    if (c == NULL || !c->opened) return -22;
    if (pkt == NULL) {
        c->flushed = 1;
        return 0;
    }
    if (pkt->data == NULL || pkt->size < 4) return -1094995529; /* AVERROR_INVALIDDATA */
    c->fmt_tag = pkt->data[0];
    c->val_y = pkt->data[1];
    c->val_u = pkt->data[2];
    c->val_v = pkt->data[3];
    c->pts = pkt->pts;
    c->has_frame = 1;
    return 0;
}

MOCK_EXPORT int avcodec_receive_frame(void *avctx, void *frame)
{
    MockAvCtx_ *c = (MockAvCtx_ *)avctx;
    MockAvFrame_ *f = (MockAvFrame_ *)frame;
    int cw = MOCK_FRAME_W / 2;
    int ch = MOCK_FRAME_H / 2;
    int i;

    if (c == NULL || f == NULL || !c->opened) return -22;
    if (!c->has_frame) return -11; /* AVERROR(EAGAIN) / EOF */
    c->has_frame = 0;

    memset(f->data, 0, sizeof(f->data));
    memset(f->linesize, 0, sizeof(f->linesize));
    f->width = MOCK_FRAME_W;
    f->height = MOCK_FRAME_H;
    f->nb_samples = 0;
    f->key_frame = 1;
    f->pict_type = 1;
    f->sample_aspect_ratio.num = 1;
    f->sample_aspect_ratio.den = 1;
    f->pts = c->pts;
    f->extended_data = f->data;

    if (c->fmt_tag == 0u) {
        /* yuv420p (I420 8-bit) */
        f->format = MOCK_PIX_YUV420P;
        f->linesize[0] = MOCK_FRAME_W;
        f->linesize[1] = cw;
        f->linesize[2] = cw;
        f->data[0] = f->plane_buf[0];
        f->data[1] = f->plane_buf[1];
        f->data[2] = f->plane_buf[2];
        memset(f->plane_buf[0], c->val_y, (size_t)(MOCK_FRAME_W * MOCK_FRAME_H));
        memset(f->plane_buf[1], c->val_u, (size_t)(cw * ch));
        memset(f->plane_buf[2], c->val_v, (size_t)(cw * ch));
    } else if (c->fmt_tag == 1u) {
        /* yuv420p10le (I420 10-bit LE) */
        uint16_t y10 = (uint16_t)(((uint16_t)c->val_y << 2) & 0x3ffu);
        uint16_t u10 = (uint16_t)(((uint16_t)c->val_u << 2) & 0x3ffu);
        uint16_t v10 = (uint16_t)(((uint16_t)c->val_v << 2) & 0x3ffu);
        f->format = MOCK_PIX_YUV420P10LE;
        f->linesize[0] = MOCK_FRAME_W * 2;
        f->linesize[1] = cw * 2;
        f->linesize[2] = cw * 2;
        f->data[0] = f->plane_buf[0];
        f->data[1] = f->plane_buf[1];
        f->data[2] = f->plane_buf[2];
        for (i = 0; i < MOCK_FRAME_W * MOCK_FRAME_H; ++i) {
            f->plane_buf[0][i * 2] = (uint8_t)(y10 & 0xffu);
            f->plane_buf[0][i * 2 + 1] = (uint8_t)((y10 >> 8) & 0xffu);
        }
        for (i = 0; i < cw * ch; ++i) {
            f->plane_buf[1][i * 2] = (uint8_t)(u10 & 0xffu);
            f->plane_buf[1][i * 2 + 1] = (uint8_t)((u10 >> 8) & 0xffu);
            f->plane_buf[2][i * 2] = (uint8_t)(v10 & 0xffu);
            f->plane_buf[2][i * 2 + 1] = (uint8_t)((v10 >> 8) & 0xffu);
        }
    } else if (c->fmt_tag == 2u) {
        /* nv12 (8-bit semi-planar) */
        f->format = MOCK_PIX_NV12;
        f->linesize[0] = MOCK_FRAME_W;
        f->linesize[1] = cw * 2;
        f->data[0] = f->plane_buf[0];
        f->data[1] = f->plane_buf[1];
        memset(f->plane_buf[0], c->val_y, (size_t)(MOCK_FRAME_W * MOCK_FRAME_H));
        for (i = 0; i < cw * ch; ++i) {
            f->plane_buf[1][i * 2] = c->val_u;
            f->plane_buf[1][i * 2 + 1] = c->val_v;
        }
    } else {
        /* p010le (10-bit semi-planar) */
        uint16_t y16 = (uint16_t)((uint16_t)c->val_y << 8);
        uint16_t u16 = (uint16_t)((uint16_t)c->val_u << 8);
        uint16_t v16 = (uint16_t)((uint16_t)c->val_v << 8);
        f->format = MOCK_PIX_P010LE;
        f->linesize[0] = MOCK_FRAME_W * 2;
        f->linesize[1] = cw * 4;
        f->data[0] = f->plane_buf[0];
        f->data[1] = f->plane_buf[1];
        for (i = 0; i < MOCK_FRAME_W * MOCK_FRAME_H; ++i) {
            f->plane_buf[0][i * 2] = (uint8_t)(y16 & 0xffu);
            f->plane_buf[0][i * 2 + 1] = (uint8_t)((y16 >> 8) & 0xffu);
        }
        for (i = 0; i < cw * ch; ++i) {
            f->plane_buf[1][i * 4] = (uint8_t)(u16 & 0xffu);
            f->plane_buf[1][i * 4 + 1] = (uint8_t)((u16 >> 8) & 0xffu);
            f->plane_buf[1][i * 4 + 2] = (uint8_t)(v16 & 0xffu);
            f->plane_buf[1][i * 4 + 3] = (uint8_t)((v16 >> 8) & 0xffu);
        }
    }
    return 0;
}

MOCK_EXPORT FfAvPacket_ *av_packet_alloc(void)
{
    return (FfAvPacket_ *)calloc(1u, sizeof(FfAvPacket_));
}

MOCK_EXPORT void av_packet_unref(FfAvPacket_ *pkt)
{
    if (pkt == NULL) return;
    free(pkt->data);
    pkt->data = NULL;
    pkt->size = 0;
    pkt->buf = NULL;
    pkt->pts = 0;
    pkt->dts = 0;
}

MOCK_EXPORT int av_new_packet(FfAvPacket_ *pkt, int size)
{
    uint8_t *buf;
    if (pkt == NULL || size <= 0) return -22;
    av_packet_unref(pkt);
    buf = (uint8_t *)calloc(1u, (size_t)size);
    if (buf == NULL) return -12;
    pkt->data = buf;
    pkt->size = size;
    return 0;
}

MOCK_EXPORT void av_packet_free(FfAvPacket_ **pkt)
{
    if (pkt == NULL || *pkt == NULL) return;
    av_packet_unref(*pkt);
    free(*pkt);
    *pkt = NULL;
}

#endif /* MOCK_IS_AVCODEC */
