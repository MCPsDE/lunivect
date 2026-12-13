/*
 * Benchmark: Media subtitle query latency — normal O(log N + K) vs #157 worst-case O(N)
 * when an early long-lived cue spans the entire track (T4S-PERF-01, PR #157 review follow-up).
 * SPDX-License-Identifier: MIT
 */
#include "lunivect/core.h"
#include "lunivect/media.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int cmp_double_(const void *a, const void *b)
{
    double da = *(const double *)a;
    double db = *(const double *)b;
    return (da < db) ? -1 : (da > db ? 1 : 0);
}

static char *build_srt_(uint32_t cue_count, bool with_spanning_prefix, size_t *out_len)
{
    size_t cap = (size_t)(cue_count + 2u) * 80u + 256u;
    char *buf = (char *)malloc(cap);
    size_t pos = 0u;
    uint32_t idx = 1u;
    uint32_t i;

    if (buf == NULL) return NULL;
    if (with_spanning_prefix) {
        uint32_t end_sec = cue_count + 10u;
        int n = snprintf(buf + pos, cap - pos,
                         "%u\n00:00:00,000 --> %02u:%02u:%02u,000\nPersistent overlay cue\n\n",
                         idx++, end_sec / 3600u, (end_sec / 60u) % 60u, end_sec % 60u);
        if (n > 0) pos += (size_t)n;
    }
    for (i = 0u; i < cue_count; ++i) {
        uint32_t s0 = i;
        uint32_t s1 = i + 1u;
        int n = snprintf(buf + pos, cap - pos,
                         "%u\n%02u:%02u:%02u,000 --> %02u:%02u:%02u,000\nCue %u\n\n",
                         idx++,
                         s0 / 3600u, (s0 / 60u) % 60u, s0 % 60u,
                         s1 / 3600u, (s1 / 60u) % 60u, s1 % 60u,
                         i);
        if (n > 0) pos += (size_t)n;
    }
    *out_len = pos;
    return buf;
}

static int run_case_(LnvContext *ctx, const char *label, uint32_t cue_count, bool spanning,
                     uint32_t queries, double *out_p50_us, double *out_p95_us, double *out_p99_us)
{
    size_t srt_len = 0u;
    char *srt = build_srt_(cue_count, spanning, &srt_len);
    LnvMediaSubtitleTrack *track = NULL;
    double *samples = NULL;
    LnvMediaSubtitleCue cues[8];
    uint32_t count = 0u;
    uint32_t i;
    LnvResult r;

    if (srt == NULL) return 1;
    r = lnv_media_subtitle_open_memory(ctx, srt, srt_len, LNV_MEDIA_SUBTITLE_SRT, &track);
    free(srt);
    if (r != LNV_OK) {
        fprintf(stderr, "bench-subtitle-query: open '%s' failed: %s\n", label, lnv_result_name(r));
        return 1;
    }

    samples = (double *)malloc((size_t)queries * sizeof(double));
    if (samples == NULL) {
        lnv_media_subtitle_destroy(track);
        return 1;
    }

    /* Warm up cache. */
    for (i = 0u; i < 64u; ++i) {
        int64_t t_ns = (int64_t)(cue_count - 1u) * LNV_NS_PER_SEC + 500000000LL;
        (void)lnv_media_subtitle_query(track, t_ns, cues, 8u, &count);
    }

    /* Query timestamps in the last 20% of the track so the spanning prefix forces full backward scan. */
    for (i = 0u; i < queries; ++i) {
        uint32_t base_sec = (cue_count * 4u) / 5u;
        uint32_t span = (cue_count > base_sec) ? (cue_count - base_sec) : 1u;
        int64_t t_ns = (int64_t)(base_sec + (i % span)) * LNV_NS_PER_SEC + 500000000LL;
        int64_t t0 = lnv_time_now_ns();
        r = lnv_media_subtitle_query(track, t_ns, cues, 8u, &count);
        int64_t t1 = lnv_time_now_ns();
        if (r != LNV_OK) {
            fprintf(stderr, "bench-subtitle-query: query failed\n");
            free(samples);
            lnv_media_subtitle_destroy(track);
            return 1;
        }
        if ((spanning && count < 2u) || (!spanning && count < 1u)) {
            fprintf(stderr, "bench-subtitle-query: unexpected active count %u for '%s'\n",
                    (unsigned)count, label);
            free(samples);
            lnv_media_subtitle_destroy(track);
            return 1;
        }
        samples[i] = (double)(t1 - t0) / 1000.0;
    }

    qsort(samples, (size_t)queries, sizeof(double), cmp_double_);
    *out_p50_us = samples[queries / 2u];
    *out_p95_us = samples[(queries * 95u) / 100u];
    *out_p99_us = samples[(queries * 99u) / 100u];

    free(samples);
    lnv_media_subtitle_destroy(track);
    return 0;
}

int main(int argc, char **argv)
{
    uint32_t cue_count = 5000u;
    uint32_t queries = 2000u;
    int i;
    LnvContext *ctx = NULL;
    double n_p50 = 0.0, n_p95 = 0.0, n_p99 = 0.0;
    double w_p50 = 0.0, w_p95 = 0.0, w_p99 = 0.0;

    for (i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--cues") == 0 && i + 1 < argc) {
            cue_count = (uint32_t)strtoul(argv[++i], NULL, 10);
        } else if (strcmp(argv[i], "--queries") == 0 && i + 1 < argc) {
            queries = (uint32_t)strtoul(argv[++i], NULL, 10);
        }
    }
    if (cue_count < 10u) cue_count = 10u;
    if (queries < 10u) queries = 10u;

    if (lnv_context_create(NULL, &ctx) != LNV_OK) return 1;
    if (run_case_(ctx, "normal", cue_count, false, queries, &n_p50, &n_p95, &n_p99) != 0 ||
        run_case_(ctx, "spanning_prefix", cue_count, true, queries, &w_p50, &w_p95, &w_p99) != 0) {
        lnv_context_destroy(ctx);
        return 1;
    }

    printf("bench-subtitle-query (cues=%u, queries=%u):\n", (unsigned)cue_count, (unsigned)queries);
    printf("  normal          : P50=%.3f us  P95=%.3f us  P99=%.3f us\n", n_p50, n_p95, n_p99);
    printf("  spanning_prefix : P50=%.3f us  P95=%.3f us  P99=%.3f us\n", w_p50, w_p95, w_p99);
    lnv_context_destroy(ctx);
    return 0;
}
