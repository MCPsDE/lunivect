/*
 * Lunivect UI Pro - RichText 65536-span style deduplication & layout benchmark (T5-UI-05, #296).
 * SPDX-License-Identifier: MIT
 */
#include "lunivect/core.h"
#include "lunivect/ui_pro.h"
#include "test_synth_font.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(int argc, char **argv)
{
    uint32_t span_count = 65536u;
    uint32_t rounds = 5u;
    int argi;
    LnvContextDesc cdesc = lnv_context_desc_default();
    LnvUiDesc udesc = lnv_ui_desc_default();
    LnvContext *ctx = NULL;
    LnvTextEngine *te = NULL;
    LnvFontCollection *fc = NULL;
    uint8_t *ttf = NULL;
    size_t ttf_size = 0u;
    LnvUi *ui = NULL;
    LnvNode root = {0}, rt = {0};
    LnvRichTextSpan *spans = NULL;
    uint32_t i;
    double total_ms = 0.0;
    int rc = 1;

    for (argi = 1; argi < argc; ++argi) {
        if (strcmp(argv[argi], "--spans") == 0 && argi + 1 < argc) {
            span_count = (uint32_t)strtoul(argv[++argi], NULL, 10);
            if (span_count == 0u || span_count > LNV_RICH_TEXT_MAX_SPANS) span_count = LNV_RICH_TEXT_MAX_SPANS;
        } else if (strcmp(argv[argi], "--rounds") == 0 && argi + 1 < argc) {
            rounds = (uint32_t)strtoul(argv[++argi], NULL, 10);
            if (rounds == 0u) rounds = 1u;
        }
    }

    spans = (LnvRichTextSpan *)calloc((size_t)span_count, sizeof(LnvRichTextSpan));
    if (spans == NULL) return 1;
    for (i = 0u; i < span_count; ++i) {
        spans[i].text_utf8 = "a";
        spans[i].text_len = 1u;
        spans[i].style = LNV_RICH_TEXT_CUSTOM_COLOR;
        spans[i].color = lnv_color8((uint8_t)(i & 0xFFu), (uint8_t)((i >> 8) & 0xFFu), 128u, 255u);
        spans[i].font_scale = 1.0f;
    }

    if (lnv_context_create(&cdesc, &ctx) != LNV_OK) goto out;
    if (lnv_text_engine_create(ctx, NULL, &te) != LNV_OK) goto out;
    ttf = lnv_build_synth_multiscript_ttf("LnvBenchSans", &ttf_size);
    if (ttf == NULL || ttf_size == 0u) goto out;
    {
        LnvFontSource src;
        LnvFontCollectionDesc fcd;
        memset(&src, 0, sizeof(src));
        memset(&fcd, 0, sizeof(fcd));
        src.data = ttf;
        src.data_size = ttf_size;
        fcd.size = (uint32_t)sizeof(fcd);
        fcd.sources = &src;
        fcd.source_count = 1u;
        fcd.flags = LNV_FONT_COLLECTION_NO_SYSTEM;
        if (lnv_font_collection_create(te, &fcd, &fc) != LNV_OK) goto out;
    }

    udesc.text = te;
    udesc.fonts = fc;
    if (lnv_ui_create(ctx, &udesc, &ui) != LNV_OK) goto out;
    if (lnv_ui_register_builtin_widgets(ui, LNV_WIDGETS_LAYOUT | LNV_WIDGETS_PRO) != LNV_OK) goto out;

    root = lnv_ui_root(ui);
    if (lnv_node_create(ui, LNV_WIDGET_RICH_TEXT, &rt) != LNV_OK) goto out;
    if (lnv_node_append(ui, root, rt) != LNV_OK) goto out;

    for (i = 0u; i < rounds; ++i) {
        LnvUiFrameInfo fi = lnv_ui_frame_info_default();
        uint64_t t0, t1;
        fi.width = 800.0f;
        fi.height = 600.0f;
        fi.content_scale = 1.0f;
        fi.time_ns = (int64_t)(i + 1u) * 16 * LNV_NS_PER_MS;
        t0 = lnv_time_now_ns();
        if (lnv_rich_text_set_spans(ui, rt, spans, span_count) != LNV_OK) goto out;
        if (lnv_ui_begin_frame(ui, &fi) != LNV_OK) goto out;
        if (lnv_ui_update(ui) != LNV_OK) goto out;
        t1 = lnv_time_now_ns();
        total_ms += (double)(t1 - t0) / 1000000.0;
    }

    printf("bench_rich_text: spans=%u rounds=%u avg_ms=%.3f\n",
           (unsigned)span_count, (unsigned)rounds, total_ms / (double)rounds);
    rc = 0;

out:
    if (ui != NULL) lnv_ui_destroy(ui);
    if (fc != NULL) lnv_font_collection_release(fc);
    free(ttf);
    if (te != NULL) lnv_text_engine_destroy(te);
    if (ctx != NULL) lnv_context_destroy(ctx);
    free(spans);
    return rc;
}
