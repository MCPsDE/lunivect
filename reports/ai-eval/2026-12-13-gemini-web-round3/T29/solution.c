#include "lunivect/audio.h"
#include "lunivect/ui.h"
#include <string.h>

typedef struct SpectrumAnalyzerState {
    LnvAudioOutput *output;
    LnvAudioTap tap;
    float bins[1025];
    uint32_t bin_count;
} SpectrumAnalyzerState;

static void draw_spectrum_bars(LnvUi *ui,
                               LnvNode node,
                               LnvCanvas *canvas,
                               LnvRect bounds,
                               void *user)
{
    const SpectrumAnalyzerState *st = (const SpectrumAnalyzerState *)user;
    LnvPaint bg = lnv_paint_solid(lnv_color8(18u, 24u, 38u, 255u));
    LnvPaint fg = lnv_paint_solid(lnv_color8(56u, 189u, 248u, 255u));
    uint32_t bars = 64u;
    uint32_t i;
    float slot_w;
    float bar_w;
    LNV_UNUSED(ui);
    LNV_UNUSED(node);

    lnv_canvas_fill_rect(canvas, bounds, &bg);
    if (!st || st->bin_count == 0u || bounds.w <= 0.0f || bounds.h <= 0.0f) {
        return;
    }

    if (st->bin_count < bars) {
        bars = st->bin_count;
    }
    slot_w = bounds.w / (float)bars;
    bar_w = (slot_w > 2.0f) ? (slot_w - 2.0f) : slot_w;

    for (i = 0u; i < bars; ++i) {
        uint32_t bin_idx = (i * st->bin_count) / bars;
        float norm = (st->bins[bin_idx] + 96.0f) / 96.0f;
        float bar_h;
        float x;
        float y;
        if (norm < 0.0f) norm = 0.0f;
        if (norm > 1.0f) norm = 1.0f;
        bar_h = norm * bounds.h;
        x = bounds.x + (float)i * slot_w;
        y = bounds.y + (bounds.h - bar_h);
        lnv_canvas_fill_rect(canvas, lnv_rect(x, y, bar_w, bar_h), &fg);
    }
}

LnvResult spectrum_analyzer_setup(LnvAudioOutput *out,
                                  LnvUi *ui,
                                  LnvNode canvas_node,
                                  SpectrumAnalyzerState *state)
{
    LnvAudioTapDesc td = lnv_audio_tap_desc_default();
    LnvResult r;

    if (!out || !ui || !state) return LNV_ERR_INVALID_ARGUMENT;
    memset(state, 0, sizeof(*state));
    state->output = out;

    td.bus = lnv_audio_output_master_bus(out);
    td.fft_size = 2048u;
    r = lnv_audio_tap_create(out, &td, &state->tap);
    if (r != LNV_OK) return r;

    r = lnv_ui_canvas_set_draw(ui, canvas_node, draw_spectrum_bars, state);
    if (r != LNV_OK) {
        lnv_audio_tap_destroy(out, state->tap);
        state->tap.id = 0u;
        return r;
    }
    return LNV_OK;
}

LnvResult spectrum_analyzer_poll(SpectrumAnalyzerState *state)
{
    if (!state || !state->output || state->tap.id == 0u) {
        return LNV_ERR_INVALID_ARGUMENT;
    }
    return lnv_audio_tap_read_spectrum(state->output,
                                       state->tap,
                                       state->bins,
                                       1025u,
                                       &state->bin_count);
}

void spectrum_analyzer_teardown(SpectrumAnalyzerState *state)
{
    if (!state) return;
    if (state->output && state->tap.id != 0u) {
        lnv_audio_tap_destroy(state->output, state->tap);
        state->tap.id = 0u;
    }
}
