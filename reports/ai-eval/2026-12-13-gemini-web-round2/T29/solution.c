#include "lunivect/audio.h"
#include "lunivect/ui.h"
#include <stdint.h>
#include <string.h>

typedef struct SpectrumViewState {
    float bins[1025];
    uint32_t bin_count;
} SpectrumViewState;

static void draw_spectrum_bars(LnvUi *ui,
                               LnvNode node,
                               LnvCanvas *canvas,
                               LnvRect bounds,
                               void *user)
{
    const SpectrumViewState *st = (const SpectrumViewState *)user;
    LnvPaint bg = lnv_paint_solid(lnv_color8(18u, 24u, 38u, 255u));
    LnvPaint bar = lnv_paint_solid(lnv_color8(56u, 189u, 248u, 255u));
    uint32_t i, bar_count;
    float bar_w;

    LNV_UNUSED(ui);
    LNV_UNUSED(node);

    lnv_canvas_fill_rect(canvas, bounds, &bg);
    if (!st || st->bin_count == 0u || bounds.w <= 0.0f || bounds.h <= 0.0f) return;

    bar_count = st->bin_count > 64u ? 64u : st->bin_count;
    bar_w = bounds.w / (float)bar_count;

    for (i = 0u; i < bar_count; ++i) {
        float db = st->bins[i];
        float norm = (db + 96.0f) / 96.0f;
        float h;
        if (norm < 0.0f) norm = 0.0f;
        if (norm > 1.0f) norm = 1.0f;
        h = norm * bounds.h;
        lnv_canvas_fill_rect(
            canvas,
            lnv_rect(bounds.x + (float)i * bar_w,
                     bounds.y + (bounds.h - h),
                     bar_w > 2.0f ? bar_w - 1.0f : bar_w,
                     h),
            &bar);
    }
}

LnvResult lnv_spectrum_setup_and_sample(LnvAudioOutput *out,
                                        LnvUi *ui,
                                        LnvNode canvas_node,
                                        SpectrumViewState *state,
                                        LnvAudioTap *out_tap)
{
    LnvAudioTapDesc td = lnv_audio_tap_desc_default();
    LnvAudioTap tap = {0u};
    LnvResult r;

    if (!out || !ui || !state || !out_tap) return LNV_ERR_INVALID_ARGUMENT;

    memset(state, 0, sizeof(*state));
    td.bus = lnv_audio_output_master_bus(out);
    td.fft_size = 2048u;

    r = lnv_audio_tap_create(out, &td, &tap);
    if (r != LNV_OK) return r;

    r = lnv_audio_tap_read_spectrum(out, tap, state->bins, 1025u, &state->bin_count);
    if (r != LNV_OK) {
        lnv_audio_tap_destroy(out, tap);
        return r;
    }

    r = lnv_ui_canvas_set_draw(ui, canvas_node, draw_spectrum_bars, state);
    if (r != LNV_OK) {
        lnv_audio_tap_destroy(out, tap);
        return r;
    }

    *out_tap = tap;
    return LNV_OK;
}
