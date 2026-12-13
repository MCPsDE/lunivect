#include "lunivect/ui.h"
#include <stdio.h>
#include <stdint.h>

typedef struct TrackCatalogModel {
    LnvListModel base;
    uint32_t row_count;
    uint64_t next_token;
} TrackCatalogModel;

static uint32_t track_model_count(const LnvListModel *model)
{
    const TrackCatalogModel *m = (const TrackCatalogModel *)model;
    return m ? m->row_count : 0u;
}

static uint64_t track_model_item_key(const LnvListModel *model, uint32_t index)
{
    LNV_UNUSED(model);
    return (uint64_t)index + 1u;
}

static LnvResult track_model_subscribe(LnvListModel *model,
                                       LnvListModelChangedFn fn,
                                       void *user,
                                       uint64_t *out_token)
{
    TrackCatalogModel *m = (TrackCatalogModel *)model;
    LNV_UNUSED(fn);
    LNV_UNUSED(user);
    if (!m || !out_token) return LNV_ERR_INVALID_ARGUMENT;
    m->next_token += 1u;
    *out_token = m->next_token;
    return LNV_OK;
}

static void track_model_unsubscribe(LnvListModel *model, uint64_t token)
{
    LNV_UNUSED(model);
    LNV_UNUSED(token);
}

static const LnvListModelVtbl k_track_model_vtbl = {
    .size = (uint32_t)sizeof(LnvListModelVtbl),
    .count = track_model_count,
    .item_key = track_model_item_key,
    .subscribe = track_model_subscribe,
    .unsubscribe = track_model_unsubscribe,
};

static LnvResult track_create_item(LnvUi *ui, uint32_t view_type, void *user, LnvNode *out_node)
{
    LNV_UNUSED(view_type);
    LNV_UNUSED(user);
    return lnv_node_create(ui, LNV_WIDGET_TEXT, out_node);
}

static void track_bind_item(LnvUi *ui,
                            LnvNode item_node,
                            const LnvListModel *model,
                            uint32_t index,
                            void *user)
{
    char label[64];
    LnvResult r;
    LNV_UNUSED(model);
    LNV_UNUSED(user);
    snprintf(label, sizeof(label), "Track #%u", index + 1u);
    r = lnv_node_set_string(ui, item_node, LNV_PROP_TEXT, label);
    if (r != LNV_OK) {
        fprintf(stderr, "lnv_node_set_string failed: %d\n", (int)r);
    }
}

void track_catalog_model_init(TrackCatalogModel *model)
{
    if (!model) return;
    model->base.vtbl = &k_track_model_vtbl;
    model->row_count = 1000u;
    model->next_token = 0u;
}

LnvResult track_catalog_attach(LnvUi *ui, LnvNode track_list_node, TrackCatalogModel *model)
{
    LnvListViewDelegate d = lnv_list_view_delegate_default();
    LnvResult r;

    if (!ui || !model) return LNV_ERR_INVALID_ARGUMENT;

    d.create_item = track_create_item;
    d.bind_item = track_bind_item;
    d.user = NULL;

    r = lnv_list_view_set_delegate(ui, track_list_node, &d);
    if (r != LNV_OK) return r;

    return lnv_list_view_set_model(ui, track_list_node, &model->base);
}
