/*
 * Lunivect Core - thread/CPU internals exposed to unit tests. Not installed.
 * SPDX-License-Identifier: MIT
 */
#ifndef LUNIVECT_SRC_CORE_THREAD_INTERNAL_H
#define LUNIVECT_SRC_CORE_THREAD_INTERNAL_H

#include "lunivect/core/thread.h"

LNV_EXTERN_C_BEGIN

/* Parse cgroup v2 cpu.max ("<quota> <period>" or "max <period>").
 * Returns ceil(quota / period) >= 1 (clamped to 4096), or 0 when unlimited / invalid. */
uint32_t lnv_cpu_parse_cgroup_v2_max_(const char *text);

/* Parse cgroup v1 cpu.cfs_quota_us and cpu.cfs_period_us.
 * Returns ceil(quota / period) >= 1 (clamped to 4096), or 0 when unlimited ("-1") / invalid. */
uint32_t lnv_cpu_parse_cgroup_v1_quota_(const char *quota_text, const char *period_text);

/* Parse /proc/self/cgroup lines into relative v2 ("0::/...") and v1 cpu ("N:...,cpu,...:/...") paths.
 * Writes NUL-terminated paths (empty string when absent). Returns true if either path was found. */
bool lnv_cpu_parse_proc_self_cgroup_(const char *text, char *out_v2_rel, size_t v2_cap,
                                     char *out_v1_rel, size_t v1_cap);

LNV_EXTERN_C_END

#endif /* LUNIVECT_SRC_CORE_THREAD_INTERNAL_H */
