/*
 * Lunivect tests - lnv_format_f64 / lnv_parse_f64 while the process exits.
 * SPDX-License-Identifier: MIT
 *
 * exit() runs the atexit handlers while other threads keep running. The C locale used by the
 * number functions used to be freed by such a handler, under a thread still formatting with it
 * (use after free, and an unsynchronized write that ThreadSanitizer reports). This program starts
 * a formatting thread and exits under it; it must exit cleanly in every build.
 */
#include "lunivect/core.h"

#include <stdio.h>
#include <stdlib.h>

static LnvAtomicU32 g_rounds_;

static void numfmt_worker_(void *user)
{
    char buf[64];
    double v = 0.0;
    LNV_UNUSED(user);
    for (;;) {
        if (lnv_format_f64(1.5, 17, buf, sizeof(buf), NULL) != LNV_OK ||
            lnv_parse_f64("2.25", 4u, &v, NULL) != LNV_OK) {
            continue;
        }
        (void)lnv_atomic_fetch_add_u32(&g_rounds_, 1u, LNV_ORDER_RELEASE);
    }
}

int main(void)
{
    char buf[64];
    LnvThread *t = NULL;
    /* The first call creates the locale (and used to register the freeing handler). */
    if (lnv_format_f64(0.5, 17, buf, sizeof(buf), NULL) != LNV_OK) return 1;
    if (lnv_thread_create(NULL, numfmt_worker_, NULL, "numfmt-exit", &t) != LNV_OK) return 1;
    while (lnv_atomic_load_u32(&g_rounds_, LNV_ORDER_ACQUIRE) < 1000u) lnv_cpu_relax();
    printf("numfmt_exit: exiting with the formatting thread running\n");
    fflush(stdout);
    exit(0);   /* not joined on purpose */
}
