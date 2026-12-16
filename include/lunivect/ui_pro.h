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

/* ==== ComboBox (RFC-0023 §2.2) =============================================================== */

/**
 * Bind a `LnvListModel` data source to a ComboBox (replaces any previous model or item array).
 * @thread ui-thread
 * @ownership Borrows `ui`, `model`, and `user` (`model` and `user` must outlive binding).
 * @return LNV_OK, LNV_ERR_INVALID_ARGUMENT, LNV_ERR_STALE_HANDLE, LNV_ERR_OUT_OF_MEMORY,
 *         or LNV_ERR_WRONG_THREAD.
 * @stability experimental
 */
LNV_API LnvResult lnv_combo_box_set_model(LnvUi *ui, LnvNode node, LnvListModel *model,
                                          LnvResult (*format_item)(void *user, const LnvListModel *model,
                                                                   uint32_t index, LnvStrBuf *out),
                                          void *user);

/**
 * Replace ComboBox items with a deep copy of `utf8_items[0..count-1]` (replaces any bound model).
 * Passing `(ui, node, NULL, 0)` clears all items.
 * @thread ui-thread
 * @ownership Borrows `ui` and `utf8_items` (copied into ui-owned storage).
 * @return LNV_OK, LNV_ERR_INVALID_ARGUMENT, LNV_ERR_INVALID_DATA, LNV_ERR_STALE_HANDLE,
 *         LNV_ERR_LIMIT_EXCEEDED, LNV_ERR_OUT_OF_MEMORY, or LNV_ERR_WRONG_THREAD.
 * @stability experimental
 */
LNV_API LnvResult lnv_combo_box_set_items(LnvUi *ui, LnvNode node,
                                          const char *const *utf8_items, uint32_t count);

/**
 * Open or close the ComboBox dropdown popup list.
 * @thread ui-thread
 * @ownership Borrows `ui`.
 * @return LNV_OK, LNV_ERR_INVALID_ARGUMENT, LNV_ERR_STALE_HANDLE, LNV_ERR_OUT_OF_MEMORY,
 *         or LNV_ERR_WRONG_THREAD.
 * @stability experimental
 */
LNV_API LnvResult lnv_combo_box_set_open(LnvUi *ui, LnvNode node, bool open);

/* ==== Toast (RFC-0023 §2.3) ================================================================== */

typedef uint32_t LnvToastSeverity;
#define LNV_TOAST_INFO    0u
#define LNV_TOAST_SUCCESS 1u
#define LNV_TOAST_WARNING 2u
#define LNV_TOAST_ERROR   3u

/* Sentinel: choose LNV_LIVE_ASSERTIVE for error severity, LNV_LIVE_POLITE otherwise. */
#define LNV_TOAST_LIVE_AUTO UINT32_MAX

typedef struct LnvToastDesc {
    uint32_t size;
    LnvToastSeverity severity;
    const char *title_utf8;    /* optional */
    const char *message_utf8;  /* required */
    const char *action_label;  /* optional action button label */
    uint32_t duration_ms;      /* 0 = persistent until dismissed */
    bool dismissible;
    LnvLiveRegion live_region; /* default LNV_TOAST_LIVE_AUTO; LNV_LIVE_OFF (0u) = silent */
} LnvToastDesc;

LNV_INLINE LnvToastDesc lnv_toast_desc_default(void)
{
    LnvToastDesc d;
    d.size = (uint32_t)sizeof(LnvToastDesc);
    d.severity = LNV_TOAST_INFO;
    d.title_utf8 = NULL;
    d.message_utf8 = NULL;
    d.action_label = NULL;
    d.duration_ms = 4000u;
    d.dismissible = true;
    d.live_region = LNV_TOAST_LIVE_AUTO;
    return d;
}

/**
 * Push a toast notification into a Toast host node and optionally return its unique ID.
 * @thread ui-thread
 * @ownership Borrows `ui` and `desc` strings (copied into ui-owned storage); writes `*out_toast_id` if non-NULL.
 * @return LNV_OK, LNV_ERR_INVALID_ARGUMENT, LNV_ERR_INVALID_DATA, LNV_ERR_STALE_HANDLE,
 *         LNV_ERR_OUT_OF_MEMORY, or LNV_ERR_WRONG_THREAD.
 * @stability experimental
 */
LNV_API LnvResult lnv_toast_host_push(LnvUi *ui, LnvNode host, const LnvToastDesc *desc,
                                      uint64_t *out_toast_id);

/**
 * Dismiss a specific active or queued toast notification by ID.
 * @thread ui-thread
 * @ownership Borrows `ui`.
 * @return LNV_OK, LNV_ERR_INVALID_ARGUMENT, LNV_ERR_STALE_HANDLE, LNV_ERR_NOT_FOUND,
 *         or LNV_ERR_WRONG_THREAD.
 * @stability experimental
 */
LNV_API LnvResult lnv_toast_host_dismiss(LnvUi *ui, LnvNode host, uint64_t toast_id);

/**
 * Dismiss and clear all active and queued toast notifications in `host`.
 * @thread ui-thread
 * @ownership Borrows `ui`.
 * @return LNV_OK, LNV_ERR_INVALID_ARGUMENT, LNV_ERR_STALE_HANDLE, or LNV_ERR_WRONG_THREAD.
 * @stability experimental
 */
LNV_API LnvResult lnv_toast_host_clear(LnvUi *ui, LnvNode host);

/* ==== SpinBox (RFC-0023 §8.1) ================================================================ */

/**
 * Set the SpinBox numeric value (clamped to `[min, max]`; NaN falls back to `min`).
 * Updates state and synced Float property without dispatching `onChange` (matches Slider).
 * @thread ui-thread
 * @ownership Borrows `ui`.
 * @return LNV_OK, LNV_ERR_INVALID_ARGUMENT, LNV_ERR_STALE_HANDLE, or LNV_ERR_WRONG_THREAD.
 * @stability experimental
 */
LNV_API LnvResult lnv_spin_box_set_value(LnvUi *ui, LnvNode node, double value);

/**
 * Read the current SpinBox double-precision value.
 * @thread ui-thread
 * @ownership Borrows `ui`; writes `*out_value`.
 * @return LNV_OK, LNV_ERR_INVALID_ARGUMENT, LNV_ERR_STALE_HANDLE, or LNV_ERR_WRONG_THREAD.
 * @stability experimental
 */
LNV_API LnvResult lnv_spin_box_get_value(const LnvUi *ui, LnvNode node, double *out_value);

/**
 * Configure SpinBox range, step, and display decimal places (`0..15`).
 * Requires `isfinite(min_val)`, `isfinite(max_val)`, `min_val <= max_val`, `isfinite(step)`,
 * `step > 0.0`, and `0 <= decimals <= 15`; otherwise returns `LNV_ERR_INVALID_ARGUMENT` without
 * mutating state. Re-clamps current value to `[min_val, max_val]` without dispatching `onChange`.
 * @thread ui-thread
 * @ownership Borrows `ui`.
 * @return LNV_OK, LNV_ERR_INVALID_ARGUMENT, LNV_ERR_STALE_HANDLE, or LNV_ERR_WRONG_THREAD.
 * @stability experimental
 */
LNV_API LnvResult lnv_spin_box_set_range(LnvUi *ui, LnvNode node,
                                         double min_val, double max_val,
                                         double step, int32_t decimals);

/* ==== Read-Only RichText (RFC-0023 §8.2) ===================================================== */

#define LNV_RICH_TEXT_MAX_SPANS 65536u
#define LNV_RICH_TEXT_MAX_BYTES LNV_UI_MAX_STRING_BYTES

typedef uint32_t LnvRichTextStyleFlags;
#define LNV_RICH_TEXT_BOLD          0x1u
#define LNV_RICH_TEXT_ITALIC        0x2u
#define LNV_RICH_TEXT_UNDERLINE     0x4u
#define LNV_RICH_TEXT_STRIKETHROUGH 0x8u
#define LNV_RICH_TEXT_CUSTOM_COLOR  0x10u

typedef struct LnvRichTextSpan {
    const char *text_utf8;          /* valid UTF-8; NULL allowed only when text_len == 0 */
    uint32_t text_len;              /* byte length (0 -> empty span) */
    LnvRichTextStyleFlags style;
    LnvColor8 color;                /* used when LNV_RICH_TEXT_CUSTOM_COLOR is set */
    float font_scale;               /* NaN or <= 0.0f -> 1.0f; clamped to [0.1f, 16.0f] */
    uint64_t link_id;               /* 0 = plain text; non-zero = focusable/clickable link */
} LnvRichTextSpan;

typedef void (*LnvRichTextLinkFn)(void *user, LnvUi *ui, LnvNode node, uint64_t link_id);

/**
 * Replace the RichText node's content with a deep copy of `spans[0..count-1]`.
 * Validates UTF-8 and enforces span/byte limits atomically before mutating state.
 * Passing `(ui, node, NULL, 0)` clears the content.
 * @thread ui-thread
 * @ownership Copies all span text and metadata into ui-owned storage; caller retains ownership of `spans`.
 * @return LNV_OK, LNV_ERR_INVALID_ARGUMENT, LNV_ERR_INVALID_DATA, LNV_ERR_STALE_HANDLE,
 *         LNV_ERR_LIMIT_EXCEEDED, LNV_ERR_OUT_OF_MEMORY, or LNV_ERR_WRONG_THREAD.
 * @stability experimental
 */
LNV_API LnvResult lnv_rich_text_set_spans(LnvUi *ui, LnvNode node,
                                          const LnvRichTextSpan *spans, uint32_t count);

/**
 * Set or clear the callback invoked when a link span (`link_id != 0`) is clicked or activated via Enter.
 * Callback obeys UI reentry rules (may destroy node or mutate spans).
 * @thread ui-thread
 * @ownership Borrows `ui` and `user` (`user` must outlive callback registration or be cleared with `fn=NULL`).
 * @return LNV_OK, LNV_ERR_INVALID_ARGUMENT, LNV_ERR_STALE_HANDLE, or LNV_ERR_WRONG_THREAD.
 * @stability experimental
 */
LNV_API LnvResult lnv_rich_text_set_link_callback(LnvUi *ui, LnvNode node,
                                                  LnvRichTextLinkFn fn, void *user);

/**
 * Copy concatenated plain UTF-8 text into caller buffer (NUL-terminated when `buf_cap > 0`).
 * When `out_buf` is NULL or `buf_cap < required + 1`, writes required byte count (excluding NUL)
 * into `*out_len` and returns `LNV_ERR_LIMIT_EXCEEDED`.
 * @thread ui-thread
 * @ownership Borrows `ui`; writes into caller-owned `out_buf` and `*out_len`.
 * @return LNV_OK, LNV_ERR_INVALID_ARGUMENT, LNV_ERR_STALE_HANDLE, LNV_ERR_LIMIT_EXCEEDED,
 *         or LNV_ERR_WRONG_THREAD.
 * @stability experimental
 */
LNV_API LnvResult lnv_rich_text_get_plain_text(const LnvUi *ui, LnvNode node,
                                               char *out_buf, size_t buf_cap, size_t *out_len);

LNV_EXTERN_C_END

#endif /* LUNIVECT_UI_PRO_H */
