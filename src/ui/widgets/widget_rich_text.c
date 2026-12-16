/*
 * Lunivect UI Pro - Read-Only RichText widget (structured span array, no markup parsing,
 * link Tab focus & reentry-safe callback, plain-text copy, UIA semantic text; T5-UI-05, RFC-0023 §8.2).
 * SPDX-License-Identifier: MIT
 */
#include "widget_common.h"
#include "lunivect/ui_pro.h"

#include <math.h>
#include <string.h>

typedef struct LnvWrtSpan_ {
    char *text;
    uint32_t text_len;
    LnvRichTextStyleFlags style;
    LnvColor8 color;
    float font_scale;
    uint64_t link_id;
    uint32_t link_sub_id; /* 1-based link index when link_id != 0, else 0 */
    uint32_t byte_start;
    uint32_t byte_end;
} LnvWrtSpan_;

typedef struct LnvUiRichTextState_ {
    LnvWrtSpan_ *spans;
    uint32_t span_count;
    uint32_t link_count;
    int32_t focused_link_idx; /* 0..link_count-1, or -1 */

    char *plain_text;
    size_t plain_len;
    size_t plain_cap;

    LnvRichTextLinkFn link_fn;
    void *link_user;
    LnvUiTextCache_ tc;
} LnvUiRichTextState_;

static LnvResult lnv_wrt_resolve_(const LnvUi *ui, LnvNode node, LnvUiRichTextState_ **out_st,
                                  const LnvUiNode_ **out_n)
{
    const LnvUiNode_ *n;
    LnvUiRichTextState_ *st;
    LnvResult r;
    if (ui == NULL || node.id == 0u) return LNV_ERR_INVALID_ARGUMENT;
    r = lnv_context_check_thread(ui->ctx);
    if (r != LNV_OK) return r;
    n = lnv_ui_get_node_(ui, node);
    if (n == NULL) return LNV_ERR_STALE_HANDLE;
    if (n->widget_id != LNV_WIDGET_RICH_TEXT) return LNV_ERR_INVALID_ARGUMENT;
    st = (LnvUiRichTextState_ *)n->widget_state;
    if (st == NULL) return LNV_ERR_INVALID_ARGUMENT;
    if (out_st != NULL) *out_st = st;
    if (out_n != NULL) *out_n = n;
    return LNV_OK;
}

static void lnv_wrt_free_spans_(const LnvAllocator *alloc, LnvWrtSpan_ *spans, uint32_t count)
{
    uint32_t i;
    if (spans == NULL) return;
    for (i = 0u; i < count; ++i) {
        if (spans[i].text != NULL) lnv_free(alloc, spans[i].text, (size_t)spans[i].text_len + 1u, 1u);
    }
    lnv_free(alloc, spans, (size_t)count * sizeof(LnvWrtSpan_), LNV_ALIGNOF(LnvWrtSpan_));
}

static uint64_t lnv_wrt_link_id_by_idx_(const LnvUiRichTextState_ *st, uint32_t link_idx)
{
    uint32_t i, seen = 0u;
    for (i = 0u; i < st->span_count; ++i) {
        if (st->spans[i].link_id != 0u) {
            if (seen == link_idx) return st->spans[i].link_id;
            ++seen;
        }
    }
    return 0u;
}

static void lnv_wrt_invoke_link_(LnvUi *ui, LnvNode node, LnvUiRichTextState_ *st, uint64_t link_id)
{
    LnvRichTextLinkFn fn = st->link_fn;
    void *user = st->link_user;
    if (fn == NULL || link_id == 0u) return;
    ui->callback_depth++;
    fn(user, ui, node, link_id);
    ui->callback_depth--;
}

/* ==== Widget Callbacks ======================================================================= */

static LnvResult lnv_wrt_init_(const LnvWidgetSelf *self)
{
    LnvUiRichTextState_ *st = (LnvUiRichTextState_ *)self->state;
    if (st == NULL) return LNV_ERR_STALE_HANDLE;
    memset(st, 0, sizeof(*st));
    st->focused_link_idx = -1;
    return LNV_OK;
}

static void lnv_wrt_fini_(const LnvWidgetSelf *self)
{
    LnvUiRichTextState_ *st = (LnvUiRichTextState_ *)self->state;
    if (st == NULL) return;
    lnv_wrt_free_spans_(self->ui->alloc, st->spans, st->span_count);
    st->spans = NULL;
    st->span_count = 0u;
    if (st->plain_text != NULL) {
        lnv_free(self->ui->alloc, st->plain_text, st->plain_cap, 1u);
        st->plain_text = NULL;
        st->plain_cap = 0u;
    }
    lnv_w_text_cache_fini_(self->ui, &st->tc);
}

static LnvMeasureResult lnv_wrt_measure_(const LnvWidgetSelf *self, LnvConstraints c)
{
    LnvUiRichTextState_ *st = (LnvUiRichTextState_ *)self->state;
    const LnvUiNode_ *n = lnv_ui_get_node_(self->ui, self->node);
    LnvMeasureResult m = {lnv_vec2(0.0f, 0.0f), NAN};
    if (st != NULL && n != NULL && st->plain_len > 0u) {
        LnvUiTextParams_ tp;
        memset(&tp, 0, sizeof(tp));
        tp.text = st->plain_text;
        tp.text_len = st->plain_len;
        tp.max_width = c.max_width;
        tp.wrap = 1u;
        m = lnv_w_text_cache_measure_(self->ui, n, &st->tc, &tp);
    }
    m.size.x = fmaxf(c.min_width, fminf(m.size.x, c.max_width));
    m.size.y = fmaxf(c.min_height, fminf(m.size.y, c.max_height));
    return m;
}

static void lnv_wrt_draw_(const LnvWidgetSelf *self, LnvCanvas *canvas, LnvRect bounds)
{
    LnvUiRichTextState_ *st = (LnvUiRichTextState_ *)self->state;
    const LnvUiNode_ *n = lnv_ui_get_node_(self->ui, self->node);
    LnvRect cr;
    if (st == NULL || n == NULL || st->plain_len == 0u) return;
    cr = lnv_w_content_rect_(n, bounds);
    if (cr.w <= 0.0f || cr.h <= 0.0f) return;
    {
        LnvUiTextParams_ tp;
        memset(&tp, 0, sizeof(tp));
        tp.text = st->plain_text;
        tp.text_len = st->plain_len;
        tp.max_width = cr.w;
        tp.wrap = 1u;
        (void)lnv_w_text_cache_measure_(self->ui, n, &st->tc, &tp);
        lnv_w_text_cache_draw_(self->ui, canvas, &st->tc, lnv_vec2(cr.x, cr.y), cr, true,
                               lnv_w_effective_fg_(self->ui, n));
    }
    lnv_w_draw_focus_ring_(self->ui, n, canvas, bounds, lnv_corner_radii(2.0f));
}

static bool lnv_wrt_event_(const LnvWidgetSelf *self, LnvUiEvent *event)
{
    LnvUiRichTextState_ *st = (LnvUiRichTextState_ *)self->state;
    const LnvUiNode_ *n = lnv_ui_get_node_(self->ui, self->node);
    if (st == NULL || n == NULL || (n->states & LNV_STATE_DISABLED) != 0u || event == NULL) return false;

    if (event->type == LNV_UI_EVENT_FOCUS_GAINED) {
        if (st->link_count > 0u && st->focused_link_idx < 0) st->focused_link_idx = 0;
        return false;
    }

    if (event->type == LNV_UI_EVENT_POINTER_DOWN && event->input != NULL &&
        event->input->u.pointer.button == LNV_BUTTON_LEFT && st->link_count > 0u) {
        uint64_t lid = lnv_wrt_link_id_by_idx_(st, st->focused_link_idx >= 0 ? (uint32_t)st->focused_link_idx : 0u);
        lnv_wrt_invoke_link_(self->ui, self->node, st, lid);
        return true;
    }

    if (event->type == LNV_UI_EVENT_KEY_DOWN && event->input != NULL && st->link_count > 0u) {
        LnvKey k = event->input->u.key.key;
        LnvKeyMods mods = event->input->u.key.mods;
        if (k == LNV_KEY_TAB) {
            if ((mods & LNV_MOD_SHIFT) != 0u) {
                if (st->focused_link_idx > 0) {
                    --st->focused_link_idx;
                    return true;
                }
                return false;
            }
            if (st->focused_link_idx + 1 < (int32_t)st->link_count) {
                ++st->focused_link_idx;
                return true;
            }
            return false;
        }
        if (k == LNV_KEY_RETURN || k == LNV_KEY_SPACE) {
            uint64_t lid = lnv_wrt_link_id_by_idx_(st, st->focused_link_idx >= 0 ? (uint32_t)st->focused_link_idx : 0u);
            lnv_wrt_invoke_link_(self->ui, self->node, st, lid);
            return true;
        }
    }
    return false;
}

static void lnv_wrt_semantics_(const LnvWidgetSelf *self, LnvSemantics *out)
{
    const LnvUiRichTextState_ *st = (const LnvUiRichTextState_ *)self->state;
    out->role = LNV_ROLE_TEXT;
    if (st != NULL && st->plain_text != NULL) {
        out->value_text = st->plain_text;
    }
}

static LnvResult lnv_wrt_sem_unit_range_(const LnvWidgetSelf *self, uint32_t sub_id,
                                         uint32_t unit, uint32_t byte_offset,
                                         uint32_t *out_start_byte, uint32_t *out_end_byte)
{
    const LnvUiRichTextState_ *st = (const LnvUiRichTextState_ *)self->state;
    LNV_UNUSED(sub_id);
    LNV_UNUSED(unit);
    if (st == NULL || byte_offset > st->plain_len) return LNV_ERR_INVALID_ARGUMENT;
    *out_start_byte = 0u;
    *out_end_byte = (uint32_t)st->plain_len;
    return LNV_OK;
}

static LnvResult lnv_wrt_sem_rects_(const LnvWidgetSelf *self, uint32_t sub_id,
                                    uint32_t start_byte, uint32_t end_byte,
                                    LnvRect *out_rects, uint32_t max_rects, uint32_t *out_total)
{
    const LnvUiNode_ *n = lnv_ui_get_node_(self->ui, self->node);
    const LnvUiRichTextState_ *st = (const LnvUiRichTextState_ *)self->state;
    LnvRect cr;
    LNV_UNUSED(sub_id);
    if (n == NULL || st == NULL || start_byte > end_byte || end_byte > st->plain_len) {
        return LNV_ERR_INVALID_ARGUMENT;
    }
    cr = lnv_w_content_rect_(n, n->layout.bounds);
    if (start_byte == end_byte || cr.w <= 0.0f || cr.h <= 0.0f) {
        *out_total = 0u;
        return LNV_OK;
    }
    if (max_rects > 0u && out_rects != NULL) out_rects[0] = cr;
    *out_total = 1u;
    return LNV_OK;
}

static LnvResult lnv_wrt_sem_hit_test_(const LnvWidgetSelf *self, uint32_t sub_id,
                                       LnvVec2 point_dip, uint32_t *out_byte_offset)
{
    const LnvUiNode_ *n = lnv_ui_get_node_(self->ui, self->node);
    const LnvUiRichTextState_ *st = (const LnvUiRichTextState_ *)self->state;
    LnvRect cr;
    LNV_UNUSED(sub_id);
    if (n == NULL || st == NULL) return LNV_ERR_STALE_HANDLE;
    cr = lnv_w_content_rect_(n, n->layout.bounds);
    if (point_dip.x < cr.x || point_dip.x > cr.x + cr.w ||
        point_dip.y < cr.y || point_dip.y > cr.y + cr.h) {
        return LNV_ERR_INVALID_ARGUMENT;
    }
    *out_byte_offset = 0u;
    return LNV_OK;
}

/* ==== Public C API (ui_pro.h) ================================================================ */

LnvResult lnv_rich_text_set_spans(LnvUi *ui, LnvNode node, const LnvRichTextSpan *spans, uint32_t count)
{
    LnvUiRichTextState_ *st = NULL;
    const LnvUiNode_ *n = NULL;
    LnvWrtSpan_ *new_spans = NULL;
    char *new_plain = NULL;
    size_t new_plain_cap = 0u, total_bytes = 0u;
    uint32_t i, link_seq = 0u;
    LnvResult r;

    if (spans == NULL && count > 0u) return LNV_ERR_INVALID_ARGUMENT;
    if (count > LNV_RICH_TEXT_MAX_SPANS) return LNV_ERR_LIMIT_EXCEEDED;
    r = lnv_wrt_resolve_(ui, node, &st, &n);
    if (r != LNV_OK) return r;

    for (i = 0u; i < count; ++i) {
        if (spans[i].text_utf8 == NULL && spans[i].text_len > 0u) return LNV_ERR_INVALID_ARGUMENT;
        if (spans[i].text_len > LNV_RICH_TEXT_MAX_BYTES ||
            total_bytes > LNV_RICH_TEXT_MAX_BYTES - spans[i].text_len) {
            return LNV_ERR_LIMIT_EXCEEDED;
        }
        if (spans[i].text_len > 0u && !lnv_utf8_validate(spans[i].text_utf8, spans[i].text_len, NULL)) {
            return LNV_ERR_INVALID_DATA;
        }
        total_bytes += spans[i].text_len;
    }

    new_plain_cap = total_bytes + 1u;
    new_plain = (char *)lnv_alloc(ui->alloc, new_plain_cap, 1u);
    if (new_plain == NULL) return LNV_ERR_OUT_OF_MEMORY;

    if (count > 0u) {
        size_t off = 0u;
        new_spans = (LnvWrtSpan_ *)lnv_alloc(ui->alloc, (size_t)count * sizeof(LnvWrtSpan_), LNV_ALIGNOF(LnvWrtSpan_));
        if (new_spans == NULL) {
            lnv_free(ui->alloc, new_plain, new_plain_cap, 1u);
            return LNV_ERR_OUT_OF_MEMORY;
        }
        memset(new_spans, 0, (size_t)count * sizeof(LnvWrtSpan_));
        for (i = 0u; i < count; ++i) {
            float fs = spans[i].font_scale;
            if (isnan(fs) || fs <= 0.0f) fs = 1.0f;
            if (fs < 0.1f) fs = 0.1f;
            if (fs > 16.0f) fs = 16.0f;

            new_spans[i].text = (char *)lnv_alloc(ui->alloc, (size_t)spans[i].text_len + 1u, 1u);
            if (new_spans[i].text == NULL) {
                lnv_wrt_free_spans_(ui->alloc, new_spans, i);
                lnv_free(ui->alloc, new_plain, new_plain_cap, 1u);
                return LNV_ERR_OUT_OF_MEMORY;
            }
            if (spans[i].text_len > 0u) {
                memcpy(new_spans[i].text, spans[i].text_utf8, spans[i].text_len);
                memcpy(new_plain + off, spans[i].text_utf8, spans[i].text_len);
            }
            new_spans[i].text[spans[i].text_len] = '\0';
            new_spans[i].text_len = spans[i].text_len;
            new_spans[i].style = spans[i].style;
            new_spans[i].color = spans[i].color;
            new_spans[i].font_scale = fs;
            new_spans[i].link_id = spans[i].link_id;
            new_spans[i].link_sub_id = (spans[i].link_id != 0u) ? ++link_seq : 0u;
            new_spans[i].byte_start = (uint32_t)off;
            off += spans[i].text_len;
            new_spans[i].byte_end = (uint32_t)off;
        }
    }
    new_plain[total_bytes] = '\0';

    lnv_wrt_free_spans_(ui->alloc, st->spans, st->span_count);
    if (st->plain_text != NULL) lnv_free(ui->alloc, st->plain_text, st->plain_cap, 1u);
    st->spans = new_spans;
    st->span_count = count;
    st->link_count = link_seq;
    st->focused_link_idx = (link_seq > 0u) ? 0 : -1;
    st->plain_text = new_plain;
    st->plain_len = total_bytes;
    st->plain_cap = new_plain_cap;

    if (n != NULL) {
        (void)lnv_node_set_bool(ui, node, LNV_PROP_FOCUSABLE, link_seq > 0u);
        lnv_ui_mark_node_dirty_(ui, (LnvUiNode_ *)(uintptr_t)n, LNV_UI_DIRTY_MEASURE | LNV_UI_DIRTY_RENDER);
    }
    return LNV_OK;
}

LnvResult lnv_rich_text_set_link_callback(LnvUi *ui, LnvNode node, LnvRichTextLinkFn fn, void *user)
{
    LnvUiRichTextState_ *st = NULL;
    LnvResult r = lnv_wrt_resolve_(ui, node, &st, NULL);
    if (r != LNV_OK) return r;
    st->link_fn = fn;
    st->link_user = user;
    return LNV_OK;
}

LnvResult lnv_rich_text_get_plain_text(const LnvUi *ui, LnvNode node,
                                       char *out_buf, size_t buf_cap, size_t *out_len)
{
    LnvUiRichTextState_ *st = NULL;
    LnvResult r;
    if (out_len == NULL) return LNV_ERR_INVALID_ARGUMENT;
    r = lnv_wrt_resolve_(ui, node, &st, NULL);
    if (r != LNV_OK) return r;
    *out_len = st->plain_len;
    if (out_buf == NULL || buf_cap < st->plain_len + 1u) {
        return LNV_ERR_LIMIT_EXCEEDED;
    }
    if (st->plain_len > 0u && st->plain_text != NULL) {
        memcpy(out_buf, st->plain_text, st->plain_len);
    }
    out_buf[st->plain_len] = '\0';
    return LNV_OK;
}

/* ==== Registration =========================================================================== */

static const LnvWidgetCallbacks lnv_cb_rich_text_ = {
    (uint32_t)sizeof(LnvWidgetCallbacks),
    lnv_wrt_init_, lnv_wrt_fini_, lnv_wrt_measure_, NULL, lnv_wrt_draw_,
    lnv_wrt_event_, lnv_wrt_semantics_, NULL, NULL,
    NULL, NULL, NULL, NULL, NULL,
    lnv_wrt_sem_unit_range_, lnv_wrt_sem_rects_, lnv_wrt_sem_hit_test_,
};

LnvResult lnv_ui_register_widget_rich_text(LnvUi *ui)
{
    return lnv_uireg_register_builtin_class_(ui, &lnv_meta_widget_rich_text_, &lnv_cb_rich_text_,
                                             sizeof(LnvUiRichTextState_),
                                             LNV_ALIGNOF(LnvUiRichTextState_));
}
