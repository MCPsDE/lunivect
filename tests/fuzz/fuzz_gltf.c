/*
 * Lunivect libFuzzer target: glTF 2.0 (.gltf/.glb) parser & validator (T6-S3D-01, ADR-0022).
 * SPDX-License-Identifier: MIT
 */
#include "lunivect/ext/model_import.h"
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif
extern LnvResult lnv_mi_fuzz_validate_gltf_(const void *data, size_t byte_len);
#ifdef __cplusplus
}
#endif

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    if (data == NULL || size == 0u || size > 4u * 1024u * 1024u) return 0;
    (void)lnv_mi_fuzz_validate_gltf_(data, size);
    return 0;
}
