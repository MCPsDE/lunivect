#include "lunivect/audio.h"
#include "lunivect/media.h"
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define TRY_GOTO(expr)                   \
    do {                                 \
        r = (expr);                      \
        if (r != LNV_OK) goto fail;      \
    } while (0)

LnvResult lnv_mini_player_pump_wav_memory(LnvContext *ctx,
                                          const void *wav_data,
                                          size_t wav_size,
                                          LnvMediaAudioFeederStats *out_stats)
{
    LnvMediaSource *source = NULL;
    LnvMediaMetadata *meta = NULL;
    LnvMediaMetadataView meta_view;
    LnvMediaAudioDecoder *dec = NULL;
    LnvMediaAudioDecoderDesc dec_desc;
    LnvAudioEngineDesc ed = lnv_audio_engine_desc_default();
    LnvAudioOutputDesc od = lnv_audio_output_desc_default();
    LnvAudioStreamDesc sd = lnv_audio_stream_desc_default();
    LnvAudioEngine *eng = NULL;
    LnvAudioOutput *out = NULL;
    LnvAudioStream stream = {0u};
    LnvMediaAudioFeeder *feeder = NULL;
    LnvMediaAudioFeederDesc feed_desc;
    LnvMediaAudioFeederStats stats;
    float pcm_out[512 * 2];
    uint32_t pushed = 0u;
    LnvResult r = LNV_OK;

    if (!ctx || !wav_data || wav_size == 0u) {
        return LNV_ERR_INVALID_ARGUMENT;
    }

    TRY_GOTO(lnv_media_source_open_memory(ctx, wav_data, wav_size, NULL, &source));

    TRY_GOTO(lnv_media_source_read_metadata(source, NULL, &meta));
    memset(&meta_view, 0, sizeof(meta_view));
    TRY_GOTO(lnv_media_metadata_view(meta, &meta_view));
    lnv_media_metadata_destroy(meta);
    meta = NULL;

    memset(&dec_desc, 0, sizeof(dec_desc));
    dec_desc.size = (uint32_t)sizeof(dec_desc);
    TRY_GOTO(lnv_media_audio_decoder_create(source, &dec_desc, &dec));
    TRY_GOTO(lnv_media_audio_decoder_spec(dec, &sd.source_spec));

    ed.flags = LNV_AUDIO_ENGINE_OFFLINE;
    TRY_GOTO(lnv_audio_engine_create(ctx, &ed, &eng));

    od.mode = LNV_AUDIO_MODE_STANDARD;
    od.spec = sd.source_spec;
    od.spec.format = LNV_AUDIO_FMT_F32;
    if (od.spec.sample_rate == 0u) od.spec.sample_rate = 48000u;
    if (od.spec.channels == 0u) od.spec.channels = 2u;
    od.desired_period_frames = 512u;
    TRY_GOTO(lnv_audio_output_open(eng, &od, &out));

    sd.ring_capacity_frames = 4096u;
    TRY_GOTO(lnv_audio_stream_create(out, &sd, &stream));
    TRY_GOTO(lnv_audio_stream_play(out, stream));

    memset(&feed_desc, 0, sizeof(feed_desc));
    feed_desc.size = (uint32_t)sizeof(feed_desc);
    feed_desc.flags = LNV_MEDIA_FEEDER_MANUAL;
    TRY_GOTO(lnv_media_audio_feeder_create(ctx, out, stream, dec, &feed_desc, &feeder));

    TRY_GOTO(lnv_media_audio_feeder_pump(feeder, 512u, &pushed));
    memset(&stats, 0, sizeof(stats));
    TRY_GOTO(lnv_media_audio_feeder_stats(feeder, &stats));
    if (out_stats) *out_stats = stats;

    memset(pcm_out, 0, sizeof(pcm_out));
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
