#include "lunivect/ui.h"
#include <stdio.h>
#include <string.h>

typedef struct TrackListModel {
    LnvListModel base;
    uint32_t row_count;
    LnvListModelChangedFn on_changed;
    void *changed_user;
    uint64_t next_token;
    uint64_t active_token;
} TrackListModel;

static uint32_t track_model_count(const LnvListModel *m)
{
    const TrackListModel *self = (const TrackListModel *)m;
    return self ? self->row_count : 0u;
}

static uint64_t track_model_item_key(const LnvListModel *m, uint32_t index)
{
    LNV_UNUSED(m);
    return (uint64_t)index + 1u;
}

static LnvResult track_model_subscribe(LnvListModel *m,
                                       LnvListModelChangedFn fn,
                                       void *user,
                                       uint64_t *out_token)
{
    TrackListModel *self = (TrackListModel *)m;
    if (!self || !fn || !out_token) return LNV_ERR_INVALID_ARGUMENT;
    self->on_changed = fn;
    self->changed_user = user;
    self->active_token = ++self->next_token;
    *out_token = self->active_token;
    return LNV_OK;
}

static void track_model_unsubscribe(LnvListModel *m, uint64_t token)
{
    TrackListModel *self = (TrackListModel *)m;
    if (!self) return;
    if (self->active_token == token) {
        self->on_changed = NULL;
        self->changed_user = NULL;
        self->active_token = 0u;
    }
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
    snprintf(label, sizeof(label), "Track #%u", (unsigned)(index + 1u));
    r = lnv_node_set_string(ui, item_node, LNV_PROP_TEXT, label);
    if (r != LNV_OK) {
        fprintf(stderr, "lnv_node_set_string failed: %d\n", (int)r);
    }
}

LnvResult track_list_model_init(TrackListModel *model)
{
    if (!model) return LNV_ERR_INVALID_ARGUMENT;
    memset(model, 0, sizeof(*model));
    model->base.vtbl = &k_track_model_vtbl;
    model->row_count = 1000u;
    return LNV_OK;
}

LnvResult track_list_attach(LnvUi *ui, LnvNode list_node, TrackListModel *model)
{
    LnvListViewDelegate delegate = lnv_list_view_delegate_default();
    LnvResult r;
    if (!ui || !model) return LNV_ERR_INVALID_ARGUMENT;

    delegate.create_item = track_create_item;
    delegate.bind_item = track_bind_item;
    delegate.user = NULL;

    r = lnv_list_view_set_delegate(ui, list_node, &delegate);
    if (r != LNV_OK) return r;
    return lnv_list_view_set_model(ui, list_node, &model->base);
}
