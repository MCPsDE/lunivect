/*
 * Lunivect UI Pro - TextArea single-keystroke latency benchmark (T5-UI-05, RFC-0023 §2.1).
 * Measures per-keystroke insert latency at the middle of 1 MiB, 16 MiB, and 64 MiB documents.
 * SPDX-License-Identifier: MIT
 */
#include "lunivect/core.h"
#include "lunivect/ui_pro.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int cmp_double_(const void *a, const void *b)
{
    double da = *(const double *)a;
    double db = *(const double *)b;
    return da < db ? -1 : (da > db ? 1 : 0);
}

static int run_tier_(size_t doc_bytes, uint32_t rounds)
{
    LnvContextDesc cdesc = lnv_context_desc_default();
    LnvUiDesc udesc = lnv_ui_desc_default();
    LnvContext *ctx = NULL;
    LnvUi *ui = NULL;
    LnvNode root = {0}, ta = {0};
    char *doc = (char *)malloc(doc_bytes);
    double *samples_us = (double *)malloc((size_t)rounds * sizeof(double));
    size_t i, mid;
    int rc = 1;

    if (doc == NULL || samples_us == NULL) {
        free(doc);
        free(samples_us);
        fprintf(stderr, "bench_text_area: OOM allocating %zu bytes\n", doc_bytes);
        return 1;
    }
    for (i = 0u; i < doc_bytes; ++i) {
        doc[i] = ((i & 127u) == 127u) ? '\n' : 'a';
    }

    if (lnv_context_create(&cdesc, &ctx) != LNV_OK) goto out;
    if (lnv_ui_create(ctx, &udesc, &ui) != LNV_OK) goto out;
    if (lnv_ui_register_builtin_widgets(ui, LNV_WIDGETS_LAYOUT | LNV_WIDGETS_PRO) != LNV_OK) goto out;
    root = lnv_ui_root(ui);
    if (lnv_node_create(ui, LNV_WIDGET_TEXT_AREA, &ta) != LNV_OK) goto out;
    if (lnv_node_append(ui, root, ta) != LNV_OK) goto out;
    if (lnv_text_area_set_text(ui, ta, doc, doc_bytes) != LNV_OK) goto out;

    mid = doc_bytes / 2u;
    /* Warmup 4 keystrokes to position gap at mid. */
    for (i = 0u; i < 4u; ++i) {
        LnvTextRange rng = {(uint32_t)(mid + i), (uint32_t)(mid + i)};
        if (lnv_text_area_replace_range(ui, ta, rng, "w", 1u) != LNV_OK) goto out;
    }
    mid += 4u;

    for (i = 0u; i < rounds; ++i) {
        LnvTextRange rng = {(uint32_t)(mid + i), (uint32_t)(mid + i)};
        int64_t t0 = lnv_time_now_ns();
        LnvResult r = lnv_text_area_replace_range(ui, ta, rng, "k", 1u);
        int64_t t1 = lnv_time_now_ns();
        if (r != LNV_OK) goto out;
        samples_us[i] = (double)(t1 - t0) / 1000.0;
    }

    qsort(samples_us, rounds, sizeof(double), cmp_double_);
    {
        double p50 = samples_us[rounds / 2u];
        double p95 = samples_us[(size_t)((double)(rounds - 1u) * 0.95)];
        double mx = samples_us[rounds - 1u];
        printf("bench_text_area: doc=%zu MiB rounds=%u p50=%.2f us p95=%.2f us max=%.2f us\n",
               (doc_bytes + (1u << 19)) >> 20, rounds, p50, p95, mx);
    }
    rc = 0;

out:
    if (ui != NULL) lnv_ui_destroy(ui);
    if (ctx != NULL) lnv_context_destroy(ctx);
    free(samples_us);
    free(doc);
    return rc;
}

int main(int argc, char **argv)
{
    uint32_t rounds = 100u;
    int i;
    for (i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--rounds") == 0 && i + 1 < argc) {
            long v = strtol(argv[++i], NULL, 10);
            if (v > 0 && v <= 10000) rounds = (uint32_t)v;
        }
    }
    if (run_tier_(1u << 20, rounds) != 0) return 1;
    if (run_tier_(16u << 20, rounds) != 0) return 1;
    if (run_tier_((64u << 20) - 16384u, rounds) != 0) return 1;
    return 0;
}
