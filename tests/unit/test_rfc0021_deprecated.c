/*
 * Lunivect - RFC-0021 LNV_DISABLE_DEPRECATION_WARNINGS compile check (C17).
 * Under -Werror / /WX, calling an LNV_DEPRECATED function must compile cleanly
 * when LNV_DISABLE_DEPRECATION_WARNINGS is defined before lunivect/config.h.
 * SPDX-License-Identifier: MIT
 */
#define LNV_DISABLE_DEPRECATION_WARNINGS 1
#include "lunivect/config.h"

LNV_DEPRECATED("RFC-0021 C17 deprecation silence check")
static int lnv_test_rfc0021_dep_target_c_(void)
{
    return 42;
}

int lnv_test_rfc0021_call_deprecated_c(void);
int lnv_test_rfc0021_call_deprecated_c(void)
{
    return lnv_test_rfc0021_dep_target_c_();
}
