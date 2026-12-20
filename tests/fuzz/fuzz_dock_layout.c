/*
 * libFuzzer target for DockSpace versioned UTF-8 JSON layout deserialization,
 * atomic rollback, and save/load round-trip idempotence (T5-UI-07 Step 2, RFC-0023 §2.7).
 * SPDX-License-Identifier: MIT
 */
#include "lunivect/ui_pro.h"

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

extern LnvResult lnv_dock_space_verify_for_test_(const LnvUi *ui, LnvNode dock);

static LnvContext *g_fuzz_ds_ctx = NULL;
static LnvUi *g_fuzz_ds_ui = NULL;
static LnvNode g_fuzz_ds_dock = {0};

typedef struct FuzzFloatHost_ {
    uint64_t next_id;
    uint64_t live_ids[LNV_UI_MAX_VIEWPORTS];
    uint32_t live_count;
} FuzzFloatHost_;

static FuzzFloatHost_ g_fuzz_host = {0};

static LnvResult fuzz_ds_create_float_(void *user, const char *title_utf8, LnvRect placement_hint_dip,
                                       LnvViewportId viewport, uint64_t *out_host_win_id)
{
    FuzzFloatHost_ *h = (FuzzFloatHost_ *)user;
    LNV_UNUSED(title_utf8);
    LNV_UNUSED(placement_hint_dip);
    LNV_UNUSED(viewport);
    if (h->live_count >= LNV_UI_MAX_VIEWPORTS) return LNV_ERR_LIMIT_EXCEEDED;
    h->next_id++;
    h->live_ids[h->live_count++] = h->next_id;
    *out_host_win_id = h->next_id;
    return LNV_OK;
}

static void fuzz_ds_destroy_float_(void *user, uint64_t host_win_id)
{
    FuzzFloatHost_ *h = (FuzzFloatHost_ *)user;
    uint32_t i;
    for (i = 0u; i < h->live_count; ++i) {
        if (h->live_ids[i] == host_win_id) {
            h->live_ids[i] = h->live_ids[h->live_count - 1u];
            h->live_count--;
            return;
        }
    }
    abort(); /* double-destroy or unknown host_win_id */
}

static uint32_t fuzz_ds_count_floating_(void)
{
    static const char *const k_panels[4] = {"editor", "outline", "console", "search"};
    uint32_t i, fl = 0u;
    for (i = 0u; i < 4u; ++i) {
        bool is_fl = false;
        if (lnv_dock_space_is_floating(g_fuzz_ds_ui, g_fuzz_ds_dock, k_panels[i], &is_fl) != LNV_OK) abort();
        if (is_fl) fl++;
    }
    return fl;
}

static bool fuzz_ds_init_(void)
{
    static const char *const k_panels[4] = {"editor", "outline", "console", "search"};
    LnvContextDesc cdesc = lnv_context_desc_default();
    LnvUiDesc udesc = lnv_ui_desc_default();
    LnvUiHostServices host;
    LnvNode root = {0};
    uint32_t i;

    if (g_fuzz_ds_ui != NULL) return true;
    memset(&g_fuzz_host, 0, sizeof(g_fuzz_host));
    memset(&host, 0, sizeof(host));
    host.size = (uint32_t)sizeof(host);
    host.user = &g_fuzz_host;
    host.create_floating_window = fuzz_ds_create_float_;
    host.destroy_floating_window = fuzz_ds_destroy_float_;
    udesc.host = &host;
    if (lnv_context_create(&cdesc, &g_fuzz_ds_ctx) != LNV_OK) return false;
    if (lnv_ui_create(g_fuzz_ds_ctx, &udesc, &g_fuzz_ds_ui) != LNV_OK) {
        lnv_context_destroy(g_fuzz_ds_ctx);
        g_fuzz_ds_ctx = NULL;
        return false;
    }
    if (lnv_ui_register_builtin_widgets(g_fuzz_ds_ui,
                                        LNV_WIDGETS_BASIC | LNV_WIDGETS_LAYOUT | LNV_WIDGETS_PRO) != LNV_OK) {
        goto fail;
    }
    root = lnv_ui_root(g_fuzz_ds_ui);
    if (root.id == 0u ||
        lnv_node_create(g_fuzz_ds_ui, LNV_WIDGET_DOCK_SPACE, &g_fuzz_ds_dock) != LNV_OK ||
        lnv_node_append(g_fuzz_ds_ui, root, g_fuzz_ds_dock) != LNV_OK) {
        goto fail;
    }
    for (i = 0u; i < 4u; ++i) {
        LnvNode content = {0};
        LnvDockPanelDesc d = lnv_dock_panel_desc_default();
        if (lnv_node_create(g_fuzz_ds_ui, LNV_WIDGET_PANEL, &content) != LNV_OK) goto fail;
        d.panel_id = k_panels[i];
        d.content = content;
        if (lnv_dock_space_add_panel(g_fuzz_ds_ui, g_fuzz_ds_dock, &d, NULL,
                                     LNV_DOCK_DROP_CENTER, 0.5f) != LNV_OK) {
            lnv_node_destroy(g_fuzz_ds_ui, content);
            goto fail;
        }
    }
    return true;

fail:
    lnv_ui_destroy(g_fuzz_ds_ui);
    lnv_context_destroy(g_fuzz_ds_ctx);
    g_fuzz_ds_ui = NULL;
    g_fuzz_ds_ctx = NULL;
    g_fuzz_ds_dock.id = 0u;
    return false;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    LnvStrBuf before, after, after2;
    LnvResult r;
    const LnvAllocator *alloc = lnv_default_allocator();

    if (data == NULL || size > LNV_DOCK_MAX_JSON_BYTES + 64u) return 0;
    if (!fuzz_ds_init_()) abort();

    lnv_strbuf_init(&before, alloc);
    lnv_strbuf_init(&after, alloc);
    lnv_strbuf_init(&after2, alloc);

    if (lnv_dock_space_save_layout(g_fuzz_ds_ui, g_fuzz_ds_dock, &before) != LNV_OK) abort();

    {
        uint32_t pre_live = g_fuzz_host.live_count;
        r = lnv_dock_space_load_layout(g_fuzz_ds_ui, g_fuzz_ds_dock, (const char *)data, size);
        if (lnv_dock_space_verify_for_test_(g_fuzz_ds_ui, g_fuzz_ds_dock) != LNV_OK) abort();
        if (g_fuzz_host.live_count != fuzz_ds_count_floating_()) abort();

        if (lnv_dock_space_save_layout(g_fuzz_ds_ui, g_fuzz_ds_dock, &after) != LNV_OK) abort();
        if (r != LNV_OK) {
            /* Atomic rollback invariant: failed load MUST NOT mutate workspace layout or floating windows. */
            if (g_fuzz_host.live_count != pre_live) abort();
            if (before.len != after.len ||
                (before.len > 0u && memcmp(lnv_strbuf_cstr(&before), lnv_strbuf_cstr(&after), before.len) != 0)) {
                abort();
            }
        } else {
            /* Idempotence invariant: saving a successfully loaded layout and reloading it must match. */
            if (lnv_dock_space_load_layout(g_fuzz_ds_ui, g_fuzz_ds_dock,
                                           lnv_strbuf_cstr(&after), after.len) != LNV_OK) {
                abort();
            }
            if (lnv_dock_space_verify_for_test_(g_fuzz_ds_ui, g_fuzz_ds_dock) != LNV_OK) abort();
            if (g_fuzz_host.live_count != fuzz_ds_count_floating_()) abort();
            if (lnv_dock_space_save_layout(g_fuzz_ds_ui, g_fuzz_ds_dock, &after2) != LNV_OK) abort();
            if (after.len != after2.len ||
                (after.len > 0u && memcmp(lnv_strbuf_cstr(&after), lnv_strbuf_cstr(&after2), after.len) != 0)) {
                abort();
            }
        }
    }

    lnv_strbuf_destroy(&after2);
    lnv_strbuf_destroy(&after);
    lnv_strbuf_destroy(&before);
    return 0;
}
