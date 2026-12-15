/*
 * lnvl-ls - Line index and LSP 3.17 positionEncoding (utf-8 / utf-16) conversion
 * (T4-LSP-01, ADR-0017 §2.3).
 * SPDX-License-Identifier: MIT
 */
#ifndef LNVL_LS_POS_H
#define LNVL_LS_POS_H

#include "lunivect/core.h"

#include <stddef.h>
#include <stdint.h>

LNV_EXTERN_C_BEGIN

typedef enum LnvlPosEncoding {
    LNVL_POS_UTF16 = 0,
    LNVL_POS_UTF8  = 1
} LnvlPosEncoding;

typedef struct LnvlLspPos {
    uint32_t line;      /* 0-based */
    uint32_t character; /* 0-based UTF-8 byte offset or UTF-16 code-unit offset */
} LnvlLspPos;

typedef struct LnvlLspRange {
    LnvlLspPos start;
    LnvlLspPos end;
} LnvlLspRange;

typedef struct LnvlLineIndex {
    const LnvAllocator *alloc;
    uint32_t           *starts; /* line_count entries: byte offset of each line start */
    uint32_t            count;
    uint32_t            cap;
} LnvlLineIndex;

void      lnvl_line_index_init(LnvlLineIndex *idx, const LnvAllocator *alloc);
void      lnvl_line_index_destroy(LnvlLineIndex *idx);
LnvResult lnvl_line_index_build(LnvlLineIndex *idx, const char *src, size_t len);

/* Convert a byte offset in [0..len] into an LSP (line, character) position. */
LnvlLspPos lnvl_line_index_offset_to_pos(const LnvlLineIndex *idx, const char *src, size_t len,
                                         LnvlPosEncoding enc, uint32_t byte_off);

/* Convert an LSP (line, character) position into a clamped UTF-8 codepoint-boundary byte offset. */
uint32_t lnvl_line_index_pos_to_offset(const LnvlLineIndex *idx, const char *src, size_t len,
                                       LnvlPosEncoding enc, LnvlLspPos pos);

/* Incremental monotonic cursor advance (avoids O(N^2) UTF-16 rescanning on long single lines, KI-125).
 * When io_bytes_scanned is non-NULL, adds the number of UTF-8 bytes decoded for UTF-16 conversion. */
LnvlLspPos lnvl_line_index_advance_pos(const LnvlLineIndex *idx, const char *src, size_t len,
                                       LnvlPosEncoding enc, uint32_t *io_off, LnvlLspPos *io_pos,
                                       bool *io_valid, uint32_t target_off, uint64_t *io_bytes_scanned);

/* Deterministic test counter for UTF-16 decoded bytes (KI-125, zero wall-clock assertions). */
void     lnvl_lsp_pos_reset_scan_counter_(void);
void     lnvl_lsp_pos_add_scan_bytes_(uint64_t bytes);
uint64_t lnvl_lsp_pos_utf16_bytes_scanned_(void);

LNV_EXTERN_C_END

#endif /* LNVL_LS_POS_H */
