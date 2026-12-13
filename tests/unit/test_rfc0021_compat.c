/*
 * Lunivect - RFC-0021 backward-compatibility check when current sizeof(T) > LNV_*_SIZE_1_0.
 * Simulates a 1.1+ build whose struct grew beyond the frozen 1.0 baseline by overriding
 * LNV_ALLOCATOR_SIZE_1_0 to a value strictly smaller than sizeof(LnvAllocator) before
 * including lunivect/core.h, then calling inline lnv_alloc / lnv_realloc / lnv_free with
 * an allocator carrying size == LNV_ALLOCATOR_SIZE_1_0.
 * If the inline wrappers ever compared against sizeof(LnvAllocator), this test fails.
 * SPDX-License-Identifier: MIT
 */
#define LNV_TEST_ALLOW_SIZE_1_0_OVERRIDE_ 1
#define LNV_ALLOCATOR_SIZE_1_0 16u
#include "lunivect/core.h"

#include <stdlib.h>

LNV_STATIC_ASSERT(LNV_ALLOCATOR_SIZE_1_0 < sizeof(LnvAllocator),
                  "test requires LNV_ALLOCATOR_SIZE_1_0 < sizeof(LnvAllocator)");

typedef struct CompatAllocCounters_ {
    int alloc_calls;
    int realloc_calls;
    int free_calls;
} CompatAllocCounters_;

static void *compat_alloc_(void *user, size_t size, size_t align)
{
    CompatAllocCounters_ *c = (CompatAllocCounters_ *)user;
    (void)align;
    c->alloc_calls++;
    return malloc(size);
}

static void *compat_realloc_(void *user, void *ptr, size_t old_size, size_t new_size, size_t align)
{
    CompatAllocCounters_ *c = (CompatAllocCounters_ *)user;
    (void)old_size;
    (void)align;
    c->realloc_calls++;
    return realloc(ptr, new_size);
}

static void compat_free_(void *user, void *ptr, size_t size, size_t align)
{
    CompatAllocCounters_ *c = (CompatAllocCounters_ *)user;
    (void)size;
    (void)align;
    c->free_calls++;
    free(ptr);
}

int lnv_test_rfc0021_smaller_baseline_compat_c(void);
int lnv_test_rfc0021_smaller_baseline_compat_c(void)
{
    CompatAllocCounters_ c = {0, 0, 0};
    LnvAllocator a = lnv_allocator_init();
    void *p;
    a.size = LNV_ALLOCATOR_SIZE_1_0; /* strictly smaller than sizeof(LnvAllocator) */
    a.alloc = compat_alloc_;
    a.realloc = compat_realloc_;
    a.free = compat_free_;
    a.user = &c;

    p = lnv_alloc(&a, 64u, 16u);
    if (p == NULL) return 1;
    p = lnv_realloc(&a, p, 64u, 128u, 16u);
    if (p == NULL) return 2;
    lnv_free(&a, p, 128u, 16u);

    if (c.alloc_calls != 1 || c.realloc_calls != 1 || c.free_calls != 1) return 3;
    return 0;
}
