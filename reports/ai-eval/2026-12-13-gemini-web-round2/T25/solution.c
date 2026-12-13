#include "lunivect/layout.h"
#include <string.h>

#define TRY_GOTO(expr)              \
    do {                            \
        r = (expr);                 \
        if (r != LNV_OK) goto fail; \
    } while (0)

LnvResult lnv_notes_apply_hot_reload(LnvContext *ctx,
                                     LnvUi *ui,
                                     const char *v1_text,
                                     size_t v1_len,
                                     const char *v2_text,
                                     size_t v2_len)
{
    LnvLayoutDoc *doc1 = NULL;
    LnvLayoutDoc *doc2 = NULL;
    LnvLayoutInstance *inst = NULL;
    LnvLayoutInstantiateDesc idesc = lnv_layout_instantiate_desc_default();
    LnvResult r = LNV_OK;

    if (!ctx || !ui || !v1_text || !v2_text) return LNV_ERR_INVALID_ARGUMENT;

    TRY_GOTO(lnv_layout_load_text(ctx, v1_text, v1_len, NULL, &doc1, NULL));

    idesc.parent = lnv_ui_root(ui);
    TRY_GOTO(lnv_layout_instantiate(ui, doc1, &idesc, &inst));

    TRY_GOTO(lnv_layout_load_text(ctx, v2_text, v2_len, NULL, &doc2, NULL));
    TRY_GOTO(lnv_layout_apply_patch(inst, doc2, NULL));

fail:
    if (inst) lnv_layout_instance_destroy(inst);
    if (doc2) lnv_layout_doc_release(doc2);
    if (doc1) lnv_layout_doc_release(doc1);
    return r;
}
