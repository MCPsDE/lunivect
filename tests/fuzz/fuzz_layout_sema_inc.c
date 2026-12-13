/*
 * Differential libFuzzer target for the incremental Layout semantic diagnostics cache
 * (T4-LSP-01 followup, PR #171).
 * SPDX-License-Identifier: MIT
 *
 * Applies a fuzz-driven sequence of up to 24 random edits (crossing the 8-store retention
 * eviction threshold multiple times) to curated or raw .lnvl documents and asserts on EVERY
 * step that:
 *   1. lnvl_sema_analyze_incremental() matches full lnvl_parse() + lnvl_sema_analyze()
 *      diagnostic-for-diagnostic (count, error/warning counts, code, severity, byte offset/len,
 *      recomputed start/end line/col, message, hint, and QuickFix metadata);
 *   2. Zero memory leaks (LnvTrackingAllocator live_bytes == 0 after teardown).
 */
#include "lnvl_sema.h"
#include "lunivect/core/alloc.h"

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

static const char *const k_templates[] = {
    /* 0: multi-branch UI tree with bindings, IDs, and nested containers */
    "--! lnvl 1\n"
    "{ Column;\n"
    "  id = \"root\";\n"
    "  width = 480; padding = 16; gap = 8;\n"
    "  { Row; id = \"hdr\"; gap = 6;\n"
    "    { Text; id = \"title\"; text = \"Hello\"; fontSize = 18; };\n"
    "    { Button; id = \"okBtn\"; text = \"OK\"; onClick = \"onOk\"; };\n"
    "  };\n"
    "  { Panel; id = \"body\";\n"
    "    { TextField; id = \"inp\"; text = bind { \"form.name\", mode = \"twoway\" }; };\n"
    "    { Switch; id = \"sw\"; checked = bind \"form.flag\"; };\n"
    "  };\n"
    "}\n",
    /* 1: document with lint warnings, duplicate IDs, and invalid properties */
    "--! lnvl 1\n"
    "{ Column;\n"
    "  id = \"dup\";\n"
    "  width = 0;\n"
    "  { Row; id = \"dup\"; gap = -4;\n"
    "    { Text; bogusProp = 123; text = bind \"fmt('{0}', a.b)\"; };\n"
    "    { Panel; when = bind \"flag\"; { Button; text = \"Go\"; }; };\n"
    "  };\n"
    "}\n",
    /* 2: Repeat + Grid + attached properties + ScrollView */
    "--! lnvl 1\n"
    "{ ScrollView; width = \"100%\"; height = \"100%\";\n"
    "  { Grid; columns = \"120dp, 1*\"; rows = \"auto, auto\";\n"
    "    { Text; [\"Grid.row\"] = 0; [\"Grid.column\"] = 0; text = \"Name\"; };\n"
    "    { TextField; [\"Grid.row\"] = 0; [\"Grid.column\"] = 1; text = bind \"u.name\"; };\n"
    "    { Repeat; [\"Grid.row\"] = 1; items = bind \"items\"; key = \"id\";\n"
    "      { Row; { Text; text = bind \"item.title\"; }; };\n"
    "    };\n"
    "  };\n"
    "}\n",
    /* 3: Library with Component, param, Slot, and StyleSheet */
    "--! lnvl 1\n"
    "{ Library;\n"
    "  { StyleSheet;\n"
    "    rules = {\n"
    "      [\"Button.primary\"] = { background = \"#3b82f6\"; };\n"
    "    };\n"
    "  };\n"
    "  { Component; name = \"Card\";\n"
    "    params = { title = { type = \"string\", default = \"Card\" }; };\n"
    "    { Panel; padding = 12;\n"
    "      { Text; text = param \"title\"; };\n"
    "      { Slot; };\n"
    "    };\n"
    "  };\n"
    "}\n",
    /* 4: Theme document */
    "--! lnvl 1\n"
    "{ Theme;\n"
    "  name = \"FuzzTheme\";\n"
    "  base = \"dark\";\n"
    "  tokens = { [\"color.accent\"] = \"#38bdf8\"; };\n"
    "  rules = { [\"Button.primary\"] = { background = token \"color.accent\"; }; };\n"
    "}\n",
    /* 5: Large sibling list (exercises per-child subtree cache hits & evictions) */
    "--! lnvl 1\n"
    "{ Column; width = 400;\n"
    "  { Text; id = \"t0\"; text = \"line 0\"; };\n"
    "  { Text; id = \"t1\"; text = \"line 1\"; };\n"
    "  { Text; id = \"t2\"; text = \"line 2\"; };\n"
    "  { Text; id = \"t3\"; text = \"line 3\"; };\n"
    "  { Text; id = \"t4\"; text = \"line 4\"; };\n"
    "  { Text; id = \"t5\"; text = \"line 5\"; };\n"
    "  { Text; id = \"t6\"; text = \"line 6\"; };\n"
    "  { Text; id = \"t7\"; text = \"line 7\"; };\n"
    "}\n",
    /* 6: Document with syntax error ready to recover */
    "--! lnvl 1\n"
    "{ Column;\n"
    "  { Row; gap = ; { Text; text = \"A\"; }; };\n"
    "  { Row; gap = 8; { Text; text = \"B\"; }; };\n"
    "}\n",
};

static const char *const k_snippets[] = {
    "\n",
    " ",
    ";",
    "{ Text; text = \"x\"; };\n",
    "id = \"dup\"; ",
    "id = \"u1\"; ",
    "width = 0; ",
    "width = 120; ",
    "gap = -5; ",
    "gap = 8; ",
    "bogus = 1; ",
    "when = bind \"ok\"; ",
    "text = bind \"fmt('{0}', a.b)\"; ",
    "[\"Grid.row\"] = 1; ",
    "-- comment\n",
    "/* block */ ",
    "{ Panel; };\n",
    "{ UnknownWidget; };\n",
    "gap = ; ",
    "\"unterminated",
    "text = param \"title\"; ",
    "background = token \"color.accent\"; ",
    "source = \"res://../escape.png\"; ",
    "class = \"primary\"; ",
    "text = \"中文🙂\"; ",
    "{",
    "}",
    "a",
    "0",
};

static void assert_diags_identical_(const LnvlSemaDiagList *inc, const LnvlSemaDiagList *full)
{
    uint32_t i;
    if ((inc == NULL) != (full == NULL)) abort();
    if (inc == NULL) return;
    if (inc->count != full->count ||
        inc->error_count != full->error_count ||
        inc->warning_count != full->warning_count) {
        abort();
    }
    for (i = 0u; i < inc->count; i++) {
        const LnvlSemaDiag *a = &inc->items[i];
        const LnvlSemaDiag *b = &full->items[i];
        if (a->severity != b->severity ||
            a->offset != b->offset ||
            a->length != b->length ||
            a->start_line != b->start_line ||
            a->start_col != b->start_col ||
            a->end_line != b->end_line ||
            a->end_col != b->end_col ||
            a->has_fix != b->has_fix ||
            a->fix_offset != b->fix_offset ||
            a->fix_length != b->fix_length ||
            strcmp(a->code, b->code) != 0 ||
            strcmp(a->file, b->file) != 0 ||
            strcmp(a->message, b->message) != 0 ||
            strcmp(a->hint, b->hint) != 0 ||
            strcmp(a->fix_replacement, b->fix_replacement) != 0) {
            abort();
        }
    }
}

static void check_step_equiv_(const LnvAllocator *al, const LnvlCst *cst,
                              const LnvlSemaOptions *opts, LnvlSemaDiagCache *cache)
{
    LnvlSemaDiagList *inc_diags = NULL;
    LnvlSemaDiagList *full_diags = NULL;
    LnvlSemaDoc *full_doc = NULL;
    LnvlCst *full_cst = NULL;
    LnvlStr src = lnvl_cst_source(cst);
    LnvResult r_inc;
    LnvResult r_full;

    r_inc = lnvl_sema_analyze_incremental(al, cst, opts, cache, &inc_diags);
    if (lnvl_parse(al, src.data, (size_t)src.len, LNVL_PARSE_DEFAULT, &full_cst) != LNV_OK || full_cst == NULL) {
        lnvl_sema_diag_list_destroy(inc_diags);
        return;
    }
    r_full = lnvl_sema_analyze(al, full_cst, opts, &full_doc, &full_diags);

    if (r_inc != LNV_ERR_OUT_OF_MEMORY && r_full != LNV_ERR_OUT_OF_MEMORY) {
        if ((r_inc == LNV_OK) != (r_full == LNV_OK)) {
            abort();
        }
        assert_diags_identical_(inc_diags, full_diags);
    }

    lnvl_sema_diag_list_destroy(inc_diags);
    lnvl_sema_diag_list_destroy(full_diags);
    lnvl_sema_doc_destroy(full_doc);
    lnvl_cst_destroy(full_cst);
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    enum { MAX_DOC_BYTES = 32768u, MAX_STEPS = 24u };
    LnvTrackingAllocator trk;
    const LnvAllocator *al;
    LnvlCst *cst = NULL;
    LnvlSemaDiagCache *cache = NULL;
    LnvlSemaOptions opts;
    const char *init_src;
    size_t init_len;
    size_t pos;
    uint32_t step;

    if (size < 2u || size > 65536u) return 0;

    if (lnv_tracking_allocator_init(&trk, NULL) != LNV_OK) return 0;
    al = &trk.iface;

    /* Select either one of the curated templates (0..6) or raw fuzz bytes (7). */
    {
        uint8_t sel = (uint8_t)(data[0] & 7u);
        if (sel < (uint8_t)(sizeof(k_templates) / sizeof(k_templates[0]))) {
            init_src = k_templates[sel];
            init_len = strlen(init_src);
            pos = 1u;
        } else {
            size_t split = (size_t)data[1] + 1u;
            if (split > size - 2u) split = size - 2u;
            if (split > MAX_DOC_BYTES) split = MAX_DOC_BYTES;
            init_src = (const char *)(data + 2u);
            init_len = split;
            pos = 2u + split;
        }
    }

    if (lnvl_parse(al, init_src, init_len, LNVL_PARSE_DEFAULT, &cst) != LNV_OK || cst == NULL) {
        lnv_tracking_allocator_destroy(&trk);
        return 0;
    }
    cache = lnvl_sema_diag_cache_create(al);
    if (cache == NULL) {
        lnvl_cst_destroy(cst);
        lnv_tracking_allocator_destroy(&trk);
        return 0;
    }

    memset(&opts, 0, sizeof(opts));
    opts.source_name = "fuzz_sema_inc.lnvl";
    opts.disable_lint = (data[0] & 0x80u) != 0u;

    /* Step 0: initial cold analysis equivalence. */
    check_step_equiv_(al, cst, &opts, cache);

    /* Steps 1..MAX_STEPS: apply fuzz-driven incremental edits and verify exact equivalence every step. */
    for (step = 0u; step < MAX_STEPS && pos + 4u <= size; step++) {
        uint8_t op = data[pos++];
        uint16_t raw_off = (uint16_t)((uint16_t)data[pos] | ((uint16_t)data[pos + 1u] << 8u));
        uint8_t arg = data[pos + 2u];
        LnvlStr cur = lnvl_cst_source(cst);
        LnvlTextEdit ed;
        LnvlCst *next_cst = NULL;
        pos += 3u;

        if ((op & 3u) == 3u) {
            /* Toggle disable_lint without changing text to exercise option sensitivity. */
            opts.disable_lint = !opts.disable_lint;
            check_step_equiv_(al, cst, &opts, cache);
            continue;
        }

        ed.offset = (cur.len > 0u) ? ((uint32_t)raw_off % (cur.len + 1u)) : 0u;
        if ((op & 3u) == 0u) {
            /* Insert a curated snippet. */
            const char *snip = k_snippets[arg % (sizeof(k_snippets) / sizeof(k_snippets[0]))];
            size_t slen = strlen(snip);
            if ((size_t)cur.len + slen > MAX_DOC_BYTES) continue;
            ed.old_len = 0u;
            ed.new_text = snip;
            ed.new_len = (uint32_t)slen;
        } else if ((op & 3u) == 1u) {
            /* Delete 1..32 bytes. */
            uint32_t avail = cur.len - ed.offset;
            uint32_t del = (uint32_t)(arg & 31u) + 1u;
            if (avail == 0u) continue;
            if (del > avail) del = avail;
            ed.old_len = del;
            ed.new_text = "";
            ed.new_len = 0u;
        } else {
            /* Replace 1..16 bytes with a curated snippet. */
            const char *snip = k_snippets[arg % (sizeof(k_snippets) / sizeof(k_snippets[0]))];
            size_t slen = strlen(snip);
            uint32_t avail = cur.len - ed.offset;
            uint32_t del = (uint32_t)((op >> 2u) & 15u) + 1u;
            if (del > avail) del = avail;
            if ((size_t)cur.len - del + slen > MAX_DOC_BYTES) continue;
            ed.old_len = del;
            ed.new_text = snip;
            ed.new_len = (uint32_t)slen;
        }

        if (lnvl_parse_incremental(cst, &ed, LNVL_PARSE_DEFAULT, &next_cst, NULL) == LNV_OK && next_cst != NULL) {
            lnvl_cst_destroy(cst);
            cst = next_cst;
            check_step_equiv_(al, cst, &opts, cache);
        }
    }

    lnvl_cst_destroy(cst);
    lnvl_sema_diag_cache_destroy(cache);
    {
        LnvAllocStats st;
        lnv_tracking_allocator_stats(&trk, &st);
        if (st.live_bytes != 0u) abort();
    }
    lnv_tracking_allocator_destroy(&trk);
    return 0;
}
