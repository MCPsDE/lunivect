#include "lunivect/audio.h"
#include "lunivect/media.h"
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define TRY_GOTO(expr)              \
    do {                            \
        r = (expr);                 \
        if (r != LNV_OK) goto fail; \
    } while (0)

LnvResult lnv_mini_player_decode_offline(LnvContext *ctx,
                                         const void *wav_data,
                                         size_t wav_size,
                                         LnvMediaAudioFeederStats *out_stats)
{
    LnvMediaSource *source = NULL;
    LnvMediaMetadata *meta = NULL;
    LnvMediaMetadataView meta_view;
    LnvMediaAudioDecoder *dec = NULL;
    LnvMediaAudioFeeder *feeder = NULL;
    LnvAudioEngine *eng = NULL;
    LnvAudioOutput *out = NULL;
    LnvAudioStream stream = {0u};
    LnvMediaAudioDecoderDesc dd;
    LnvMediaAudioFeederDesc fd;
    LnvMediaAudioFeederStats stats;
    LnvAudioEngineDesc ed = lnv_audio_engine_desc_default();
    LnvAudioOutputDesc od = lnv_audio_output_desc_default();
    LnvAudioStreamDesc sd = lnv_audio_stream_desc_default();
    float pcm_out[512 * 2];
    uint32_t pushed = 0u;
    LnvResult r = LNV_OK;

    if (!ctx || !wav_data || wav_size == 0u) return LNV_ERR_INVALID_ARGUMENT;

    TRY_GOTO(lnv_media_source_open_memory(ctx, wav_data, wav_size, NULL, &source));

    TRY_GOTO(lnv_media_source_read_metadata(source, NULL, &meta));
    memset(&meta_view, 0, sizeof(meta_view));
    TRY_GOTO(lnv_media_metadata_view(meta, &meta_view));
    lnv_media_metadata_destroy(meta);
    meta = NULL;

    memset(&dd, 0, sizeof(dd));
    dd.size = (uint32_t)sizeof(dd);
    TRY_GOTO(lnv_media_audio_decoder_create(source, &dd, &dec));

    od.mode = LNV_AUDIO_MODE_STANDARD;
    od.desired_period_frames = 512u;
    TRY_GOTO(lnv_media_audio_decoder_spec(dec, &od.spec));
    od.spec.format = LNV_AUDIO_FMT_F32;

    ed.flags = LNV_AUDIO_ENGINE_OFFLINE;
    TRY_GOTO(lnv_audio_engine_create(ctx, &ed, &eng));
    TRY_GOTO(lnv_audio_output_open(eng, &od, &out));

    sd.source_spec = od.spec;
    sd.ring_capacity_frames = 4096u;
    TRY_GOTO(lnv_audio_stream_create(out, &sd, &stream));
    TRY_GOTO(lnv_audio_stream_play(out, stream));

    memset(&fd, 0, sizeof(fd));
    fd.size = (uint32_t)sizeof(fd);
    fd.flags = LNV_MEDIA_FEEDER_MANUAL;
    TRY_GOTO(lnv_media_audio_feeder_create(ctx, out, stream, dec, &fd, &feeder));

    TRY_GOTO(lnv_media_audio_feeder_pump(feeder, 512u, &pushed));

    memset(&stats, 0, sizeof(stats));
    TRY_GOTO(lnv_media_audio_feeder_stats(feeder, &stats));
    if (out_stats) *out_stats = stats;

    TRY_GOTO(lnv_audio_output_render_offline(out, pcm_out, 512u));

fail:
    if (feeder) lnv_media_audio_feeder_destroy(feeder);
    if (stream.id != 0u) lnv_audio_stream_destroy(out, stream);
    if (out) lnv_audio_output_close(out);
    if (eng) lnv_audio_engine_destroy(eng);
    if (dec) lnv_media_audio_decoder_destroy(dec);
    if (meta) lnv_media_metadata_destroy(meta);
    if (source) lnv_media_source_destroy(source);
    return r;
}
