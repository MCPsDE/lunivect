#include "lunivect/layout.h"
#include <string.h>

#define TRY_GOTO(expr)              \
    do {                            \
        r = (expr);                 \
        if (r != LNV_OK) goto fail; \
    } while (0)

LnvResult notes_hot_reload_apply(LnvContext *ctx,
                                 LnvUi *ui,
                                 const char *v1_lnvl,
                                 const char *v2_lnvl,
                                 LnvLayoutInstance **out_inst)
{
    LnvLayoutDoc *doc1 = NULL;
    LnvLayoutDoc *doc2 = NULL;
    LnvLayoutInstance *inst = NULL;
    LnvLayoutInstantiateDesc idesc = lnv_layout_instantiate_desc_default();
    LnvResult r = LNV_OK;

    if (!ctx || !ui || !v1_lnvl || !v2_lnvl) return LNV_ERR_INVALID_ARGUMENT;

    TRY_GOTO(lnv_layout_load_text(ctx, v1_lnvl, strlen(v1_lnvl), NULL, &doc1, NULL));

    idesc.parent = lnv_ui_root(ui);
    TRY_GOTO(lnv_layout_instantiate(ui, doc1, &idesc, &inst));

    TRY_GOTO(lnv_layout_load_text(ctx, v2_lnvl, strlen(v2_lnvl), NULL, &doc2, NULL));
    TRY_GOTO(lnv_layout_apply_patch(inst, doc2, NULL));

    if (out_inst) {
        *out_inst = inst;
        inst = NULL;
    }

fail:
    if (inst) lnv_layout_instance_destroy(inst);
    if (doc2) lnv_layout_doc_release(doc2);
    if (doc1) lnv_layout_doc_release(doc1);
    return r;
}
