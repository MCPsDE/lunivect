/*
 * Lunivect UI Pro tests - TextArea & semantic text geometry queries (T5-UI-05, RFC-0023).
 * SPDX-License-Identifier: MIT
 */
#include "lnv_test.h"
#include "lunivect/ui_pro.h"

#include <stdlib.h>
#include <string.h>

typedef struct ProAllocStats_ {
    int64_t live_allocs;
} ProAllocStats_;

static void *pro_alloc_(void *user, size_t size, size_t align)
{
    ProAllocStats_ *s = (ProAllocStats_ *)user;
    LNV_UNUSED(align);
    s->live_allocs++;
    return malloc(size == 0u ? 1u : size);
}

static void *pro_realloc_(void *user, void *ptr, size_t old_size, size_t new_size, size_t align)
{
    LNV_UNUSED(user);
    LNV_UNUSED(old_size);
    LNV_UNUSED(align);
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
    LNV_CHECK_OK(lnv_text_area_get_text(f.ui, ta, 0u, buf, sizeof(buf), &written));
    LNV_CHECK(strcmp(buf, "aXYZb\nc") == 0);

    LNV_CHECK_OK(lnv_text_area_get_selection(f.ui, ta, &rng));
    LNV_CHECK(rng.start_byte == 4u && rng.end_byte == 4u);

    LNV_CHECK_OK(lnv_text_area_undo(f.ui, ta));
    LNV_CHECK_OK(lnv_text_area_get_text(f.ui, ta, 0u, buf, sizeof(buf), &written));
    LNV_CHECK(memcmp(buf, "a\xEF\xBF\xBD" "b\nc", 7u) == 0);

    LNV_CHECK_OK(lnv_text_area_redo(f.ui, ta));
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

LNV_TEST_SUITE(ui_widgets_pro) = {
    {"ui.pro.text_area_edit_undo_utf8", test_pro_text_area_edit_undo_utf8},
    {"ui.pro.semantic_text_queries_and_password", test_pro_semantic_text_queries_and_password},
};
LNV_TEST_SUITE_COUNT(ui_widgets_pro);
