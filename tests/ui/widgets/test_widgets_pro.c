/*
 * Lunivect UI Pro tests - TextArea & semantic text geometry queries (T5-UI-05, RFC-0023).
 * SPDX-License-Identifier: MIT
 */
#include "lnv_test.h"
#include "lunivect/ui_pro.h"
#include "ui_internal.h"

#include <stdlib.h>
#include <string.h>

typedef struct ProAllocStats_ {
    int64_t live_allocs;
    size_t total_alloc_bytes;
    int64_t fail_after; /* < 0: disabled; 0: fail next alloc; > 0: countdown */
} ProAllocStats_;

static void *pro_alloc_(void *user, size_t size, size_t align)
{
    ProAllocStats_ *s = (ProAllocStats_ *)user;
    LNV_UNUSED(align);
    if (s->fail_after == 0) return NULL;
    if (s->fail_after > 0) --s->fail_after;
    s->live_allocs++;
    s->total_alloc_bytes += size;
    return malloc(size == 0u ? 1u : size);
}

static void *pro_realloc_(void *user, void *ptr, size_t old_size, size_t new_size, size_t align)
{
    ProAllocStats_ *s = (ProAllocStats_ *)user;
    LNV_UNUSED(old_size);
    LNV_UNUSED(align);
    if (s->fail_after == 0) return NULL;
    if (s->fail_after > 0) --s->fail_after;
    s->total_alloc_bytes += new_size;
    return realloc(ptr, new_size == 0u ? 1u : new_size);
}

static void pro_free_(void *user, void *ptr, size_t size, size_t align)
{
    ProAllocStats_ *s = (ProAllocStats_ *)user;
    LNV_UNUSED(size);
    LNV_UNUSED(align);
    if (ptr != NULL) {
        s->live_allocs--;
        free(ptr);
    }
}

typedef struct ProFx_ {
    ProAllocStats_ stats;
    LnvAllocator alloc;
    LnvContext *ctx;
    LnvUi *ui;
    LnvNode root;
} ProFx_;

static bool pro_fx_init_(ProFx_ *f)
{
    LnvUiDesc udesc = lnv_ui_desc_default();
    LnvContextDesc cdesc = lnv_context_desc_default();
    memset(f, 0, sizeof(*f));
    f->stats.fail_after = -1;
    f->alloc = lnv_allocator_init();
    f->alloc.user = &f->stats;
    f->alloc.alloc = pro_alloc_;
    f->alloc.realloc = pro_realloc_;
    f->alloc.free = pro_free_;
    cdesc.allocator = &f->alloc;
    if (lnv_context_create(&cdesc, &f->ctx) != LNV_OK) return false;
    if (lnv_ui_create(f->ctx, &udesc, &f->ui) != LNV_OK) {
        lnv_context_destroy(f->ctx);
        return false;
    }
    if (lnv_ui_register_builtin_widgets(
            f->ui, LNV_WIDGETS_LAYOUT | LNV_WIDGETS_BASIC | LNV_WIDGETS_PRO) != LNV_OK) {
        lnv_ui_destroy(f->ui);
        lnv_context_destroy(f->ctx);
        return false;
    }
    f->root = lnv_ui_root(f->ui);
    return f->root.id != 0u;
}

static void pro_fx_destroy_(ProFx_ *f)
{
    if (f->ui != NULL) lnv_ui_destroy(f->ui);
    if (f->ctx != NULL) lnv_context_destroy(f->ctx);
    f->ui = NULL;
    f->ctx = NULL;
}

static void test_pro_text_area_edit_undo_utf8(void)
{
    ProFx_ f;
    LnvNode ta = {0};
    char buf[128];
    size_t len = 0u, written = 0u;
    LnvTextRange rng = {0u, 0u};
    const char invalid_utf8[5] = {'a', (char)0xFFu, 'b', '\n', 'c'};

    LNV_REQUIRE(pro_fx_init_(&f));
    LNV_REQUIRE(lnv_node_create(f.ui, LNV_WIDGET_TEXT_AREA, &ta) == LNV_OK);
    LNV_REQUIRE(lnv_node_append(f.ui, f.root, ta) == LNV_OK);

    /* Set text + invalid UTF-8 sanitization (0xFF -> U+FFFD = EF BF BD). */
    LNV_CHECK_OK(lnv_text_area_set_text(f.ui, ta, invalid_utf8, sizeof(invalid_utf8)));
    LNV_CHECK_OK(lnv_text_area_verify_for_test_(f.ui, ta));
    LNV_CHECK_OK(lnv_text_area_byte_length(f.ui, ta, &len));
    LNV_CHECK(len == 7u);
    LNV_CHECK_OK(lnv_text_area_get_text(f.ui, ta, 0u, buf, sizeof(buf), &written));
    LNV_CHECK(written == 7u);
    LNV_CHECK(memcmp(buf, "a\xEF\xBF\xBD" "b\nc", 7u) == 0);

    /* Reject non-codepoint boundary selection (inside 3-byte U+FFFD). */
    rng.start_byte = 2u;
    rng.end_byte = 2u;
    LNV_CHECK(lnv_text_area_set_selection(f.ui, ta, rng) == LNV_ERR_INVALID_ARGUMENT);

    /* Valid replace_range + undo + redo. */
    rng.start_byte = 1u;
    rng.end_byte = 4u; /* replaces U+FFFD with "XYZ" */
    LNV_CHECK_OK(lnv_text_area_replace_range(f.ui, ta, rng, "XYZ", 3u));
    LNV_CHECK_OK(lnv_text_area_verify_for_test_(f.ui, ta));
    LNV_CHECK_OK(lnv_text_area_get_text(f.ui, ta, 0u, buf, sizeof(buf), &written));
    LNV_CHECK(strcmp(buf, "aXYZb\nc") == 0);

    LNV_CHECK_OK(lnv_text_area_get_selection(f.ui, ta, &rng));
    LNV_CHECK(rng.start_byte == 4u && rng.end_byte == 4u);

    LNV_CHECK_OK(lnv_text_area_undo(f.ui, ta));
    LNV_CHECK_OK(lnv_text_area_verify_for_test_(f.ui, ta));
    LNV_CHECK_OK(lnv_text_area_get_text(f.ui, ta, 0u, buf, sizeof(buf), &written));
    LNV_CHECK(memcmp(buf, "a\xEF\xBF\xBD" "b\nc", 7u) == 0);

    LNV_CHECK_OK(lnv_text_area_redo(f.ui, ta));
    LNV_CHECK_OK(lnv_text_area_verify_for_test_(f.ui, ta));
    LNV_CHECK_OK(lnv_text_area_get_text(f.ui, ta, 0u, buf, sizeof(buf), &written));
    LNV_CHECK(strcmp(buf, "aXYZb\nc") == 0);

    /* maxLength truncation on code-point boundary. */
    LNV_CHECK_OK(lnv_node_set_int(f.ui, ta, LNV_PROP_MAX_LENGTH, 4));
    LNV_CHECK_OK(lnv_text_area_set_text(f.ui, ta, "12\xE4\xB8\xAD" "345", 8u));
    LNV_CHECK_OK(lnv_text_area_get_text(f.ui, ta, 0u, buf, sizeof(buf), &written));
    LNV_CHECK(strcmp(buf, "12\xE4\xB8\xAD" "3") == 0);

    LNV_CHECK_OK(lnv_text_area_scroll_to_line(f.ui, ta, 0u));
    LNV_CHECK(lnv_text_area_scroll_to_line(f.ui, ta, 99u) == LNV_ERR_INVALID_ARGUMENT);

    pro_fx_destroy_(&f);
    LNV_CHECK(f.stats.live_allocs == 0);
}

static void test_pro_semantic_text_queries_and_password(void)
{
    ProFx_ f;
    LnvNode ta = {0}, tf = {0};
    LnvSemanticId ta_sid, tf_sid;
    uint32_t s = 0u, e = 0u, total = 0u, hit = 0u;
    LnvRect rects[4];
    LnvUiFrameInfo fi = lnv_ui_frame_info_default();

    LNV_REQUIRE(pro_fx_init_(&f));
    LNV_REQUIRE(lnv_node_create(f.ui, LNV_WIDGET_TEXT_AREA, &ta) == LNV_OK);
    LNV_REQUIRE(lnv_node_append(f.ui, f.root, ta) == LNV_OK);
    LNV_REQUIRE(lnv_node_create(f.ui, LNV_WIDGET_TEXT_FIELD, &tf) == LNV_OK);
    LNV_REQUIRE(lnv_node_append(f.ui, f.root, tf) == LNV_OK);
    LNV_CHECK_OK(lnv_node_set_bool(f.ui, tf, LNV_PROP_PASSWORD, true));
    LNV_CHECK_OK(lnv_node_set_string(f.ui, tf, LNV_PROP_TEXT, "secret123"));

    ta_sid = lnv_semantic_id_node(ta);
    tf_sid = lnv_semantic_id_node(tf);

    /* Empty TextArea at offset 0 -> [0, 0). */
    LNV_CHECK_OK(lnv_ui_semantic_text_unit_range(f.ui, ta_sid, 0u, 0u, &s, &e));
    LNV_CHECK(s == 0u && e == 0u);

    /* Multi-line TextArea unit queries + layout rects + hit test. */
    LNV_CHECK_OK(lnv_text_area_set_text(f.ui, ta, "alpha\nbeta", 10u));
    fi.width = 400.0f;
    fi.height = 300.0f;
    fi.content_scale = 1.0f;
    LNV_CHECK_OK(lnv_ui_begin_frame(f.ui, &fi));
    LNV_CHECK_OK(lnv_ui_update(f.ui));

    LNV_CHECK_OK(lnv_ui_semantic_text_unit_range(f.ui, ta_sid, 1u, 2u, &s, &e));
    LNV_CHECK(s == 0u && e == 6u);
    LNV_CHECK_OK(lnv_ui_semantic_text_unit_range(f.ui, ta_sid, 1u, 10u, &s, &e));
    LNV_CHECK(s == 6u && e == 10u);

    LNV_CHECK_OK(lnv_ui_semantic_text_rects(f.ui, ta_sid, 0u, 10u, rects, 4u, &total));
    LNV_CHECK(total >= 1u);
    LNV_CHECK_OK(lnv_ui_semantic_text_rects(f.ui, ta_sid, 2u, 2u, rects, 4u, &total));
    LNV_CHECK(total == 0u);

    /* Out-of-bounds hit test returns LNV_ERR_INVALID_ARGUMENT. */
    LNV_CHECK(lnv_ui_semantic_text_hit_test(f.ui, ta_sid, lnv_vec2(-10.0f, -10.0f), &hit) ==
              LNV_ERR_INVALID_ARGUMENT);

    /* Password field invariants: masked value_text exposes no boundaries (0..0), rects <= 1, hit_test -> 0. */
    LNV_CHECK_OK(lnv_ui_semantic_text_unit_range(f.ui, tf_sid, 0u, 0u, &s, &e));
    LNV_CHECK(s == 0u && e == 0u);
    LNV_CHECK_OK(lnv_ui_semantic_text_unit_range(f.ui, tf_sid, 1u, 0u, &s, &e));
    LNV_CHECK(s == 0u && e == 0u);
    LNV_CHECK_OK(lnv_ui_semantic_text_rects(f.ui, tf_sid, 0u, 0u, rects, 4u, &total));
    LNV_CHECK(total <= 1u);
    {
        LnvSemanticInfo info = lnv_semantic_info_init();
        LNV_CHECK_OK(lnv_ui_semantic_info(f.ui, tf_sid, &info));
        if (info.bounds_dip.w > 2.0f && info.bounds_dip.h > 2.0f) {
            LNV_CHECK_OK(lnv_ui_semantic_text_hit_test(
                f.ui, tf_sid,
                lnv_vec2(info.bounds_dip.x + info.bounds_dip.w * 0.5f,
                         info.bounds_dip.y + info.bounds_dip.h * 0.5f),
                &hit));
            LNV_CHECK(hit == 0u);
        }
    }

    pro_fx_destroy_(&f);
    LNV_CHECK(f.stats.live_allocs == 0);
}

static void test_pro_text_area_undo_over_budget_clears_history(void)
{
    ProFx_ f;
    LnvNode ta = {0};
    char buf[1024];
    size_t len = 0u, written = 0u;
    LnvTextRange rng = {0u, 0u};
    char big[256];
    LNV_REQUIRE(pro_fx_init_(&f));

    LNV_REQUIRE(lnv_node_create(f.ui, LNV_WIDGET_TEXT_AREA, &ta) == LNV_OK);
    LNV_CHECK_OK(lnv_node_append(f.ui, f.root, ta));
    LNV_CHECK_OK(lnv_text_area_set_undo_budget_for_test_(f.ui, ta, 64u));

    /* Push one undoable edit within budget. */
    LNV_CHECK_OK(lnv_text_area_set_text(f.ui, ta, "alpha", 5u));
    rng.start_byte = 5u;
    rng.end_byte = 5u;
    LNV_CHECK_OK(lnv_text_area_replace_range(f.ui, ta, rng, "beta", 4u));

    /* Large insert exceeding undo budget (256 + 2 > 64) must clear undo history. */
    memset(big, 'x', sizeof(big));
    rng.start_byte = 0u;
    rng.end_byte = 9u;
    LNV_CHECK_OK(lnv_text_area_replace_range(f.ui, ta, rng, big, sizeof(big)));

    /* Over-budget delete exceeding undo budget: must succeed and clear history. */
    rng.start_byte = 0u;
    rng.end_byte = 200u;
    LNV_CHECK_OK(lnv_text_area_replace_range(f.ui, ta, rng, "", 0u));

    /* Undo must be a clean no-op leaving document unchanged (no OOB / crash under ASan). */
    LNV_CHECK_OK(lnv_text_area_undo(f.ui, ta));
    LNV_CHECK_OK(lnv_text_area_verify_for_test_(f.ui, ta));
    LNV_CHECK_OK(lnv_text_area_byte_length(f.ui, ta, &len));
    LNV_CHECK(len == 56u);
    LNV_CHECK_OK(lnv_text_area_get_text(f.ui, ta, 0u, buf, sizeof(buf), &written));
    LNV_CHECK(written == 56u && buf[0] == 'x');

    pro_fx_destroy_(&f);
    LNV_CHECK(f.stats.live_allocs == 0);
}

typedef struct TaOomEvCount_ {
    uint32_t change_count;
    uint32_t sel_count;
} TaOomEvCount_;

static void ta_oom_on_event_(LnvUi *ui, LnvUiEvent *ev, void *user)
{
    TaOomEvCount_ *c = (TaOomEvCount_ *)user;
    LNV_UNUSED(ui);
    if (ev->type == LNV_UI_EVENT_CHANGE) ++c->change_count;
    if (ev->type == LNV_UI_EVENT_SELECTION_CHANGE) ++c->sel_count;
}

static void test_pro_text_area_oom_atomic_rollback(void)
{
    ProFx_ f;
    LnvNode ta = {0};
    TaOomEvCount_ evc = {0u, 0u};
    LnvTextRange rng = {0u, 0u};
    char buf[64];
    size_t len = 0u, written = 0u;
    int64_t fail_step;
    bool saw_oom = false;

    LNV_REQUIRE(pro_fx_init_(&f));
    LNV_REQUIRE(lnv_node_create(f.ui, LNV_WIDGET_TEXT_AREA, &ta) == LNV_OK);
    LNV_CHECK_OK(lnv_node_append(f.ui, f.root, ta));
    LNV_CHECK_OK(lnv_node_on(f.ui, ta, LNV_UI_EVENT_CHANGE, LNV_ROUTING_BUBBLE, ta_oom_on_event_, &evc, NULL));
    LNV_CHECK_OK(lnv_node_on(f.ui, ta, LNV_UI_EVENT_SELECTION_CHANGE, LNV_ROUTING_BUBBLE, ta_oom_on_event_, &evc, NULL));

    /* Sweep fail_after from 0..4 so both sanitize/undo/gap-buffer OOMs are exercised. */
    for (fail_step = 0; fail_step <= 4; ++fail_step) {
        char payload[128];
        LnvResult r;
        LNV_CHECK_OK(lnv_text_area_set_text(f.ui, ta, "base", 4u));
        rng.start_byte = 4u;
        rng.end_byte = 4u;
        LNV_CHECK_OK(lnv_text_area_replace_range(f.ui, ta, rng, "12", 2u));
        rng.start_byte = 1u;
        rng.end_byte = 3u;
        LNV_CHECK_OK(lnv_text_area_set_selection(f.ui, ta, rng));

        evc.change_count = 0u;
        evc.sel_count = 0u;
        memset(payload, 'A', sizeof(payload));
        f.stats.fail_after = fail_step;
        r = lnv_text_area_replace_range(f.ui, ta, rng, payload, sizeof(payload));
        f.stats.fail_after = -1;

        if (r == LNV_ERR_OUT_OF_MEMORY) {
            saw_oom = true;
            /* Document, selection, and undo stack must be completely untouched, with zero events. */
            LNV_CHECK(evc.change_count == 0u && evc.sel_count == 0u);
            LNV_CHECK_OK(lnv_text_area_verify_for_test_(f.ui, ta));
            LNV_CHECK_OK(lnv_text_area_byte_length(f.ui, ta, &len));
            LNV_CHECK(len == 6u);
            LNV_CHECK_OK(lnv_text_area_get_text(f.ui, ta, 0u, buf, sizeof(buf), &written));
            LNV_CHECK(written == 6u && strcmp(buf, "base12") == 0);
            LNV_CHECK_OK(lnv_text_area_get_selection(f.ui, ta, &rng));
            LNV_CHECK(rng.start_byte == 1u && rng.end_byte == 3u);
            /* Undo from the pre-OOM edit ("base12" -> "base") must still work! */
            LNV_CHECK_OK(lnv_text_area_undo(f.ui, ta));
            LNV_CHECK_OK(lnv_text_area_get_text(f.ui, ta, 0u, buf, sizeof(buf), &written));
            LNV_CHECK(written == 4u && strcmp(buf, "base") == 0);
        }
    }
    LNV_CHECK(saw_oom);

    pro_fx_destroy_(&f);
    LNV_CHECK(f.stats.live_allocs == 0);
}

static void test_pro_text_area_gap_buffer_16mib(void)
{
    ProFx_ f;
    LnvNode ta = {0};
    const size_t doc_size = 16u << 20;
    char *doc = (char *)malloc(doc_size);
    size_t i, mid, len = 0u;
    size_t alloc_before, alloc_after, alloc_delta;

    LNV_REQUIRE(doc != NULL);
    for (i = 0u; i < doc_size; ++i) {
        doc[i] = ((i & 63u) == 63u) ? '\n' : 'a';
    }

    LNV_REQUIRE(pro_fx_init_(&f));
    LNV_REQUIRE(lnv_node_create(f.ui, LNV_WIDGET_TEXT_AREA, &ta) == LNV_OK);
    LNV_CHECK_OK(lnv_node_append(f.ui, f.root, ta));
    LNV_CHECK_OK(lnv_text_area_set_text(f.ui, ta, doc, doc_size));
    free(doc);

    /* Measure total allocated bytes for 100 single-char inserts in the middle of 16 MiB doc. */
    mid = doc_size / 2u;
    alloc_before = f.stats.total_alloc_bytes;
    for (i = 0u; i < 100u; ++i) {
        LnvTextRange rng = {(uint32_t)(mid + i), (uint32_t)(mid + i)};
        LNV_CHECK_OK(lnv_text_area_replace_range(f.ui, ta, rng, "Z", 1u));
    }
    alloc_after = f.stats.total_alloc_bytes;
    alloc_delta = alloc_after - alloc_before;
    LNV_CHECK(alloc_delta < (1u << 20));

    LNV_CHECK_OK(lnv_text_area_byte_length(f.ui, ta, &len));
    LNV_CHECK(len == doc_size + 100u);
    LNV_CHECK_OK(lnv_text_area_verify_for_test_(f.ui, ta));

    pro_fx_destroy_(&f);
    LNV_CHECK(f.stats.live_allocs == 0);
}

typedef struct CbTestModel_ {
    LnvListModel base;
    uint32_t count;
} CbTestModel_;

static uint32_t cb_model_count_(const LnvListModel *m)
{
    return ((const CbTestModel_ *)m)->count;
}

static const LnvListModelVtbl k_cb_model_vtbl_ = {
    (uint32_t)sizeof(LnvListModelVtbl),
    cb_model_count_,
    NULL, NULL, NULL, NULL, NULL
};

static LnvResult cb_format_item_(void *user, const LnvListModel *m, uint32_t index, LnvStrBuf *out)
{
    LNV_UNUSED(user);
    LNV_UNUSED(m);
    if (index == 0u) return lnv_strbuf_append_cstr(out, "ModelZero");
    return lnv_strbuf_append_cstr(out, "ModelOther");
}

static void pro_step_frame_(LnvUi *ui, float w, float h, int64_t time_ns)
{
    LnvUiFrameInfo fi = lnv_ui_frame_info_default();
    fi.width = w;
    fi.height = h;
    fi.content_scale = 1.0f;
    fi.time_ns = time_ns;
    LNV_CHECK_OK(lnv_ui_begin_frame(ui, &fi));
    LNV_CHECK_OK(lnv_ui_update(ui));
}

static void test_pro_combo_box_items_model_popup(void)
{
    ProFx_ f;
    LnvNode cb = {0};
    const char *items[3] = {"Apple", "Banana", "Cherry"};
    const char *bad_items[1] = {"\xFF"};
    LnvSemanticInfo info = lnv_semantic_info_init();
    bool is_open = false;
    int32_t sel = -1;
    LnvEvent kev;
    CbTestModel_ model;

    LNV_REQUIRE(pro_fx_init_(&f));
    LNV_REQUIRE(lnv_node_create(f.ui, LNV_WIDGET_COMBO_BOX, &cb) == LNV_OK);
    LNV_CHECK_OK(lnv_node_append(f.ui, f.root, cb));

    LNV_CHECK(lnv_combo_box_set_items(f.ui, cb, bad_items, 1u) == LNV_ERR_INVALID_DATA);
    LNV_CHECK_OK(lnv_combo_box_set_items(f.ui, cb, items, 3u));

    LNV_CHECK_OK(lnv_combo_box_set_open(f.ui, cb, true));
    is_open = lnv_node_get_bool(f.ui, cb, LNV_PROP_OPEN);
    LNV_CHECK(is_open);
    LNV_CHECK_OK(lnv_ui_semantic_info(f.ui, lnv_semantic_id_node(cb), &info));
    LNV_CHECK((info.base.states & LNV_SEM_STATE_EXPANDED) != 0u);

    /* Focus ComboBox and navigate with Down + Esc (restores pre-open -1). */
    pro_step_frame_(f.ui, 800.0f, 600.0f, 1000000LL);
    LNV_CHECK_OK(lnv_node_focus(f.ui, cb, LNV_FOCUS_TAB));
    memset(&kev, 0, sizeof(kev));
    kev.type = LNV_EVENT_KEY_DOWN;
    kev.u.key.key = LNV_KEY_DOWN;
    LNV_CHECK_OK(lnv_ui_push_event(f.ui, &kev));
    pro_step_frame_(f.ui, 800.0f, 600.0f, 2000000LL);
    sel = lnv_node_get_int(f.ui, cb, LNV_PROP_SELECTED_INDEX);
    LNV_CHECK(sel == 0);

    kev.u.key.key = LNV_KEY_ESCAPE;
    LNV_CHECK_OK(lnv_ui_push_event(f.ui, &kev));
    pro_step_frame_(f.ui, 800.0f, 600.0f, 3000000LL);
    is_open = lnv_node_get_bool(f.ui, cb, LNV_PROP_OPEN);
    LNV_CHECK(!is_open);
    sel = lnv_node_get_int(f.ui, cb, LNV_PROP_SELECTED_INDEX);
    LNV_CHECK(sel == -1);

    /* Model binding replaces items cleanly. */
    model.base.vtbl = &k_cb_model_vtbl_;
    model.count = 2u;
    LNV_CHECK_OK(lnv_combo_box_set_model(f.ui, cb, &model.base, cb_format_item_, NULL));
    LNV_CHECK_OK(lnv_combo_box_set_items(f.ui, cb, NULL, 0u));

    pro_fx_destroy_(&f);
    LNV_CHECK(f.stats.live_allocs == 0);
}

static void test_pro_toast_queue_eviction_and_live(void)
{
    ProFx_ f;
    LnvNode toast = {0};
    LnvToastDesc d;
    uint64_t id1 = 0u, id2 = 0u, id3 = 0u;

    LNV_REQUIRE(pro_fx_init_(&f));
    LNV_REQUIRE(lnv_node_create(f.ui, LNV_WIDGET_TOAST, &toast) == LNV_OK);
    LNV_CHECK_OK(lnv_node_append(f.ui, f.root, toast));
    LNV_CHECK_OK(lnv_node_set_int(f.ui, toast, LNV_PROP_MAX_VISIBLE, 2));

    d = lnv_toast_desc_default();
    d.severity = LNV_TOAST_INFO;
    d.message_utf8 = "Info 1";
    LNV_CHECK_OK(lnv_toast_host_push(f.ui, toast, &d, &id1));

    d.severity = LNV_TOAST_ERROR;
    d.message_utf8 = "Error 2";
    LNV_CHECK_OK(lnv_toast_host_push(f.ui, toast, &d, &id2));

    /* Pushing 3rd toast with maxVisible=2 must evict non-error id1, keeping error id2. */
    d.severity = LNV_TOAST_SUCCESS;
    d.message_utf8 = "Success 3";
    d.live_region = LNV_LIVE_OFF;
    LNV_CHECK_OK(lnv_toast_host_push(f.ui, toast, &d, &id3));

    LNV_CHECK(lnv_toast_host_dismiss(f.ui, toast, id1) == LNV_ERR_NOT_FOUND);
    LNV_CHECK_OK(lnv_toast_host_dismiss(f.ui, toast, id2));
    LNV_CHECK(lnv_toast_host_dismiss(f.ui, toast, id2) == LNV_ERR_NOT_FOUND);
    LNV_CHECK_OK(lnv_toast_host_clear(f.ui, toast));

    pro_fx_destroy_(&f);
    LNV_CHECK(f.stats.live_allocs == 0);
}

LNV_TEST_SUITE(ui_widgets_pro) = {
    {"ui.pro.text_area_edit_undo_utf8", test_pro_text_area_edit_undo_utf8},
    {"ui.pro.semantic_text_queries_and_password", test_pro_semantic_text_queries_and_password},
    {"ui.pro.text_area_undo_over_budget_clears_history", test_pro_text_area_undo_over_budget_clears_history},
    {"ui.pro.text_area_oom_atomic_rollback", test_pro_text_area_oom_atomic_rollback},
    {"ui.pro.text_area_gap_buffer_16mib", test_pro_text_area_gap_buffer_16mib},
    {"ui.pro.combo_box_items_model_popup", test_pro_combo_box_items_model_popup},
    {"ui.pro.toast_queue_eviction_and_live", test_pro_toast_queue_eviction_and_live},
};
LNV_TEST_SUITE_COUNT(ui_widgets_pro);
