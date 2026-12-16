/*
 * Lunivect UI Pro - Phase 5 built-in professional widgets (T5-UI-05..07, RFC-0023).
 * SPDX-License-Identifier: MIT
 *
 * @stability experimental
 */
#ifndef LUNIVECT_UI_PRO_H
#define LUNIVECT_UI_PRO_H

#include "lunivect/ui.h"
#include "lunivect/ui_widgets.h"

#include <stddef.h>
#include <stdint.h>

LNV_EXTERN_C_BEGIN

/* ==== TextArea (RFC-0023 §2.1) =============================================================== */

#define LNV_TEXT_AREA_MAX_BYTES (64u << 20) /* 64 MiB hard cap */
#define LNV_TEXT_AREA_MAX_LINES 1000000u    /* 1,000,000 logical lines hard cap */

typedef struct LnvTextRange {
    uint32_t start_byte; /* UTF-8 code-point boundary, start_byte <= end_byte <= total_len */
    uint32_t end_byte;   /* start_byte == end_byte represents a collapsed caret */
} LnvTextRange;

/**
 * Replace the entire TextArea document with `utf8[0..len-1]`.
 * Invalid UTF-8 bytes are sanitized to U+FFFD; truncates at code-point boundaries if maxLength > 0.
 * @thread ui-thread
 * @ownership Borrows `ui` and `utf8` (copied into internal line storage).
 * @return LNV_OK, LNV_ERR_INVALID_ARGUMENT, LNV_ERR_STALE_HANDLE, LNV_ERR_LIMIT_EXCEEDED,
 *         LNV_ERR_OUT_OF_MEMORY, or LNV_ERR_WRONG_THREAD.
 * @stability experimental
 */
LNV_API LnvResult lnv_text_area_set_text(LnvUi *ui, LnvNode node, const char *utf8, size_t len);

/**
 * Query the current UTF-8 byte length of the TextArea document.
 * @thread ui-thread
 * @ownership Borrows `ui`; writes `*out_len`.
 * @return LNV_OK, LNV_ERR_INVALID_ARGUMENT, LNV_ERR_STALE_HANDLE, or LNV_ERR_WRONG_THREAD.
 * @stability experimental
 */
LNV_API LnvResult lnv_text_area_byte_length(const LnvUi *ui, LnvNode node, size_t *out_len);

/**
 * Copy UTF-8 bytes starting at `byte_offset` into `out_buf` (NUL-terminated when `buf_cap > 0`).
 * @thread ui-thread
 * @ownership Borrows `ui`; writes into caller-owned `out_buf` and `*out_written`.
 * @return LNV_OK, LNV_ERR_INVALID_ARGUMENT, LNV_ERR_STALE_HANDLE, or LNV_ERR_WRONG_THREAD.
 * @stability experimental
 */
LNV_API LnvResult lnv_text_area_get_text(const LnvUi *ui, LnvNode node, size_t byte_offset,
                                         char *out_buf, size_t buf_cap, size_t *out_written);

/**
 * Get the current selection/caret UTF-8 byte range.
 * @thread ui-thread
 * @ownership Borrows `ui`; writes `*out_range`.
 * @return LNV_OK, LNV_ERR_INVALID_ARGUMENT, LNV_ERR_STALE_HANDLE, or LNV_ERR_WRONG_THREAD.
 * @stability experimental
 */
LNV_API LnvResult lnv_text_area_get_selection(const LnvUi *ui, LnvNode node, LnvTextRange *out_range);

/**
 * Set the current selection/caret UTF-8 byte range (must lie on valid code-point boundaries).
 * @thread ui-thread
 * @ownership Borrows `ui`.
 * @return LNV_OK, LNV_ERR_INVALID_ARGUMENT, LNV_ERR_STALE_HANDLE, or LNV_ERR_WRONG_THREAD.
 * @stability experimental
 */
LNV_API LnvResult lnv_text_area_set_selection(LnvUi *ui, LnvNode node, LnvTextRange range);

/**
 * Replace the UTF-8 byte range `range` with `utf8[0..len-1]` as a single undoable edit.
 * @thread ui-thread
 * @ownership Borrows `ui` and `utf8` (copied into internal line storage).
 * @return LNV_OK, LNV_ERR_INVALID_ARGUMENT, LNV_ERR_STALE_HANDLE, LNV_ERR_LIMIT_EXCEEDED,
 *         LNV_ERR_OUT_OF_MEMORY, or LNV_ERR_WRONG_THREAD.
 * @stability experimental
 */
LNV_API LnvResult lnv_text_area_replace_range(LnvUi *ui, LnvNode node, LnvTextRange range,
                                              const char *utf8, size_t len);

/**
 * Scroll the TextArea viewport so logical `line_index` is visible.
 * @thread ui-thread
 * @ownership Borrows `ui`.
 * @return LNV_OK, LNV_ERR_INVALID_ARGUMENT, LNV_ERR_STALE_HANDLE, or LNV_ERR_WRONG_THREAD.
 * @stability experimental
 */
LNV_API LnvResult lnv_text_area_scroll_to_line(LnvUi *ui, LnvNode node, uint32_t line_index);

/**
 * Undo the most recent edit in the TextArea undo stack.
 * @thread ui-thread
 * @ownership Borrows `ui`.
 * @return LNV_OK, LNV_ERR_INVALID_ARGUMENT, LNV_ERR_STALE_HANDLE, or LNV_ERR_WRONG_THREAD.
 * @stability experimental
 */
LNV_API LnvResult lnv_text_area_undo(LnvUi *ui, LnvNode node);

/**
 * Redo the most recently undone edit in the TextArea undo stack.
 * @thread ui-thread
 * @ownership Borrows `ui`.
 * @return LNV_OK, LNV_ERR_INVALID_ARGUMENT, LNV_ERR_STALE_HANDLE, or LNV_ERR_WRONG_THREAD.
 * @stability experimental
 */
LNV_API LnvResult lnv_text_area_redo(LnvUi *ui, LnvNode node);

LNV_EXTERN_C_END

#endif /* LUNIVECT_UI_PRO_H */
