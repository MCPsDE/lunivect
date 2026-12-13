#include "lunivect/audio.h"
#include <string.h>

#define TRY_GOTO(expr)                   \
    do {                                 \
        r = (expr);                      \
        if (r != LNV_OK) goto fail;      \
    } while (0)

LnvResult lnv_audio_dual_stream_mix_offline(LnvContext *ctx,
                                            LnvAudioPosition *out_pos1,
                                            LnvAudioPosition *out_pos2)
{
    LnvAudioEngineDesc ed = lnv_audio_engine_desc_default();
    LnvAudioOutputDesc od = lnv_audio_output_desc_default();
    LnvAudioStreamDesc sd = lnv_audio_stream_desc_default();
    LnvAudioEngine *eng = NULL;
    LnvAudioOutput *out = NULL;
    LnvAudioStream stream1 = {0u};
    LnvAudioStream stream2 = {0u};
    LnvAudioPosition pos1;
    LnvAudioPosition pos2;
    float pcm1[512 * 2];
    float pcm2[512 * 2];
    float pcm_out[512 * 2];
    uint32_t written1 = 0u;
    uint32_t written2 = 0u;
    uint32_t i;
    LnvResult r = LNV_OK;

    if (!ctx) return LNV_ERR_INVALID_ARGUMENT;

    ed.flags = LNV_AUDIO_ENGINE_OFFLINE;
    TRY_GOTO(lnv_audio_engine_create(ctx, &ed, &eng));

    od.mode = LNV_AUDIO_MODE_STANDARD;
    od.spec.format = LNV_AUDIO_FMT_F32;
    od.spec.sample_rate = 44100u;
    od.spec.channels = 2u;
    od.desired_period_frames = 512u;
    TRY_GOTO(lnv_audio_output_open(eng, &od, &out));

    sd.source_spec = od.spec;
    sd.ring_capacity_frames = 4096u;
    TRY_GOTO(lnv_audio_stream_create(out, &sd, &stream1));
    TRY_GOTO(lnv_audio_stream_create(out, &sd, &stream2));

    TRY_GOTO(lnv_audio_stream_set_gain(out, stream1, 0.75f));
    TRY_GOTO(lnv_audio_stream_set_gain(out, stream2, 0.25f));
    TRY_GOTO(lnv_audio_stream_play(out, stream1));
    TRY_GOTO(lnv_audio_stream_play(out, stream2));

    for (i = 0u; i < 512u * 2u; ++i) {
        pcm1[i] = 0.4f;
        pcm2[i] = -0.2f;
    }

    TRY_GOTO(lnv_audio_stream_write_pcm(out, stream1, pcm1, 512u, &written1));
    TRY_GOTO(lnv_audio_stream_write_pcm(out, stream2, pcm2, 512u, &written2));
    TRY_GOTO(lnv_audio_output_render_offline(out, pcm_out, 512u));

    memset(&pos1, 0, sizeof(pos1));
    memset(&pos2, 0, sizeof(pos2));
    TRY_GOTO(lnv_audio_stream_position(out, stream1, &pos1));
    TRY_GOTO(lnv_audio_stream_position(out, stream2, &pos2));

    if (out_pos1) *out_pos1 = pos1;
    if (out_pos2) *out_pos2 = pos2;

fail:
    if (stream2.id != 0u) lnv_audio_stream_destroy(out, stream2);
    if (stream1.id != 0u) lnv_audio_stream_destroy(out, stream1);
    if (out) lnv_audio_output_close(out);
    if (eng) lnv_audio_engine_destroy(eng);
    return r;
}
