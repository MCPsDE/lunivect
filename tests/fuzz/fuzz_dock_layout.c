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

static bool fuzz_ds_init_(void)
{
    static const char *const k_panels[4] = {"editor", "outline", "console", "search"};
    LnvContextDesc cdesc = lnv_context_desc_default();
    LnvUiDesc udesc = lnv_ui_desc_default();
    LnvNode root = {0};
    uint32_t i;

    if (g_fuzz_ds_ui != NULL) return true;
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

    r = lnv_dock_space_load_layout(g_fuzz_ds_ui, g_fuzz_ds_dock, (const char *)data, size);
    if (lnv_dock_space_verify_for_test_(g_fuzz_ds_ui, g_fuzz_ds_dock) != LNV_OK) abort();

    if (lnv_dock_space_save_layout(g_fuzz_ds_ui, g_fuzz_ds_dock, &after) != LNV_OK) abort();
    if (r != LNV_OK) {
        /* Atomic rollback invariant: failed load MUST NOT mutate existing workspace layout. */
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
        if (lnv_dock_space_save_layout(g_fuzz_ds_ui, g_fuzz_ds_dock, &after2) != LNV_OK) abort();
        if (after.len != after2.len ||
            (after.len > 0u && memcmp(lnv_strbuf_cstr(&after), lnv_strbuf_cstr(&after2), after.len) != 0)) {
            abort();
        }
    }

    lnv_strbuf_destroy(&after2);
    lnv_strbuf_destroy(&after);
    lnv_strbuf_destroy(&before);
    return 0;
}
