#include "lunivect/audio.h"
#include "lunivect/ui.h"
#include <string.h>

#define TRY_GOTO(expr)              \
    do {                            \
        r = (expr);                 \
        if (r != LNV_OK) goto fail; \
    } while (0)

typedef struct SpectrumCanvasState {
    float bins[1025];
    uint32_t bin_count;
} SpectrumCanvasState;

static void draw_spectrum_bars(LnvUi *ui, LnvNode node, LnvCanvas *canvas, LnvRect bounds, void *user)
{
    const SpectrumCanvasState *st = (const SpectrumCanvasState *)user;
    LnvPaint bg = lnv_paint_solid(lnv_color8(15u, 23u, 42u, 255u));
    LnvPaint bar = lnv_paint_solid(lnv_color8(56u, 189u, 248u, 255u));
    uint32_t bars = 64u;
    uint32_t i;
    float bar_w;

    LNV_UNUSED(ui);
    LNV_UNUSED(node);

    lnv_canvas_fill_rect(canvas, bounds, &bg);
    if (!st || st->bin_count == 0u || bounds.w <= 0.0f || bounds.h <= 0.0f) return;

    if (st->bin_count < bars) bars = st->bin_count;
    bar_w = bounds.w / (float)bars;

    for (i = 0u; i < bars; ++i) {
        uint32_t idx = (uint32_t)(((uint64_t)i * st->bin_count) / bars);
        float db = st->bins[idx];
        float norm = (db + 96.0f) / 96.0f;
        float h;
        if (norm < 0.0f) norm = 0.0f;
        if (norm > 1.0f) norm = 1.0f;
        h = norm * bounds.h;
        lnv_canvas_fill_rect(canvas,
                             lnv_rect(bounds.x + (float)i * bar_w,
                                      bounds.y + (bounds.h - h),
                                      bar_w > 2.0f ? bar_w - 1.0f : bar_w,
                                      h),
                             &bar);
    }
}

LnvResult spectrum_analyzer_attach(LnvAudioOutput *out,
                                   LnvUi *ui,
                                   LnvNode canvas_node,
                                   SpectrumCanvasState *state,
                                   LnvAudioTap *out_tap)
{
    LnvAudioTapDesc td = lnv_audio_tap_desc_default();
    LnvAudioTap tap = {0u};
    LnvResult r = LNV_OK;

    if (!out || !ui || !state) return LNV_ERR_INVALID_ARGUMENT;

    memset(state, 0, sizeof(*state));
    td.bus = lnv_audio_output_master_bus(out);
    td.fft_size = 2048u;
    TRY_GOTO(lnv_audio_tap_create(out, &td, &tap));

    TRY_GOTO(lnv_audio_tap_read_spectrum(out, tap, state->bins, 1025u, &state->bin_count));
    TRY_GOTO(lnv_ui_canvas_set_draw(ui, canvas_node, draw_spectrum_bars, state));

    if (out_tap) {
        *out_tap = tap;
        tap.id = 0u;
    }

fail:
    if (tap.id != 0u) lnv_audio_tap_destroy(out, tap);
    return r;
}
