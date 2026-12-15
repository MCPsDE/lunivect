/*
 * Lunivect GPU - internal C bridge for D3D12 Memory Allocator (ADR-0019 §3.3).
 * SPDX-License-Identifier: MIT
 *
 * Not installed. Included only by src/gpu/d3d12/.
 */
#ifndef LUNIVECT_SRC_GPU_D3D12_ALLOC_H
#define LUNIVECT_SRC_GPU_D3D12_ALLOC_H

#include "lunivect/core/alloc.h"

#include <d3d12.h>
#include <dxgi1_4.h>
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct LnvD12Allocator_ LnvD12Allocator_;
typedef struct LnvD12Allocation_ LnvD12Allocation_;

typedef struct LnvD12AllocStats_ {
    uint64_t block_count;
    uint64_t allocation_count;
    uint64_t block_bytes;
    uint64_t allocation_bytes;
} LnvD12AllocStats_;

HRESULT lnv_d12_ma_create_(ID3D12Device *device, IDXGIAdapter *adapter, const LnvAllocator *cpu_allocator,
                           LnvD12Allocator_ **out_alloc);
void lnv_d12_ma_destroy_(LnvD12Allocator_ *alloc);

HRESULT lnv_d12_ma_create_resource_(LnvD12Allocator_ *alloc, D3D12_HEAP_TYPE heap_type,
                                    const D3D12_RESOURCE_DESC *res_desc, D3D12_RESOURCE_STATES initial_state,
                                    const D3D12_CLEAR_VALUE *clear_value, bool committed,
                                    LnvD12Allocation_ **out_allocation, ID3D12Resource **out_resource);
void lnv_d12_ma_free_resource_(LnvD12Allocation_ *allocation, ID3D12Resource *resource);
bool lnv_d12_ma_is_placed_(const LnvD12Allocation_ *allocation);
void lnv_d12_ma_get_stats_(LnvD12Allocator_ *alloc, LnvD12AllocStats_ *out_stats);

#ifdef __cplusplus
}
#endif

#endif /* LUNIVECT_SRC_GPU_D3D12_ALLOC_H */
