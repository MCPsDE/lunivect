/*
 * Lunivect Platform - the host backend (Embedded mode, RFC-0002). No operating-system calls: the
 * host owns its windows and pushes events with lnv_platform_push_event; clipboard, cursor and input
 * method requests go to the host through LnvPlatformHostServices.
 * SPDX-License-Identifier: MIT
 */
#include "platform_internal.h"

#include <string.h>

static void lnv_host_destroy(LnvPlatform *p) { LNV_UNUSED(p); }

static void lnv_host_caps(const LnvPlatform *p, LnvPlatformCaps *out)
{
    out->event_time = LNV_EVENT_TIME_HOST;
    out->windows = true;
    out->clipboard = p->host.set_clipboard_text != NULL && p->host.get_clipboard_text != NULL;
    out->cursors = p->host.set_cursor != NULL;
    out->text_input = p->host.set_text_input != NULL;
}

static void lnv_host_caps_ex(const LnvPlatform *p, LnvPlatformCapsEx *out)
{
    LNV_UNUSED(p);
    LNV_UNUSED(out);
    /* Host backend owns native windows externally: OS window position/icon/topmost/modal are false. */
}

static void lnv_host_pump(LnvPlatform *p, int64_t timeout_ns)
{
    if (lnv_platform_queue_empty_(p)) lnv_platform_wait_wake_(p, timeout_ns);
}

static void lnv_host_wake(LnvPlatform *p) { lnv_platform_signal_wake_(p); }

static LnvResult lnv_host_window_create(LnvPlatform *p, LnvPlatformWindow *w, const LnvPlatformWindowDesc *desc)
{
    if (!lnv_native_surface_is_valid(&desc->host_surface)) {
        return lnv_platform_fail_(p, LNV_ERR_INVALID_ARGUMENT,
                                  "lnv_platform_window_create: the host backend wraps the host's window: set host_surface");
    }
    if ((desc->flags & LNV_PLATFORM_WINDOW_ALWAYS_ON_TOP) != 0u) {
        return lnv_platform_fail_(p, LNV_ERR_UNSUPPORTED,
                                  "lnv_platform_window_create: LNV_PLATFORM_WINDOW_ALWAYS_ON_TOP is unsupported on the host backend");
    }
    if (desc->parent != NULL || (desc->flags & LNV_PLATFORM_WINDOW_MODAL) != 0u) {
        return lnv_platform_fail_(p, LNV_ERR_UNSUPPORTED,
                                  "lnv_platform_window_create: parent/modal window ownership is unsupported on the host backend");
    }
    if (desc->min_width > 0 || desc->min_height > 0 || desc->max_width > 0 || desc->max_height > 0) {
        return lnv_platform_fail_(p, LNV_ERR_UNSUPPORTED,
                                  "lnv_platform_window_create: min/max window size constraints are unsupported on the host backend");
    }
    w->surface = desc->host_surface;
    w->scale = desc->host_scale > 0.0f ? desc->host_scale : 1.0f;
    w->pixel_width = (int32_t)((float)w->width * w->scale + 0.5f);
    w->pixel_height = (int32_t)((float)w->height * w->scale + 0.5f);
    return LNV_OK;
}

static void lnv_host_window_destroy(LnvPlatform *p, LnvPlatformWindow *w)
{
    LNV_UNUSED(p);
    LNV_UNUSED(w);
}

static LnvResult lnv_host_set_title(LnvPlatform *p, LnvPlatformWindow *w, const char *title)
{
    LNV_UNUSED(p);
    LNV_UNUSED(w);
    LNV_UNUSED(title);
    return LNV_OK;   /* remembered by the common layer; the host shows its own title */
}

static LnvResult lnv_host_set_text_input(LnvPlatform *p, LnvPlatformWindow *w, bool enabled, LnvRect caret)
{
    if (p->host.set_text_input == NULL) {
        return lnv_platform_fail_(p, LNV_ERR_UNSUPPORTED, "lnv_platform_window_set_text_input: the host provides no set_text_input");
    }
    return p->host.set_text_input(p->host.user, w->id, enabled, caret);
}

static LnvResult lnv_host_update_text_input_area(LnvPlatform *p, LnvPlatformWindow *w, LnvRect caret)
{
    if (p->host.set_text_input == NULL) return LNV_ERR_UNSUPPORTED;
    return p->host.set_text_input(p->host.user, w->id, true, caret);
}

static LnvResult lnv_host_set_cursor(LnvPlatform *p, LnvPlatformWindow *w, LnvSystemCursor cursor)
{
    if (p->host.set_cursor == NULL) {
        return lnv_platform_fail_(p, LNV_ERR_UNSUPPORTED, "lnv_platform_window_set_cursor: the host provides no set_cursor");
    }
    w->cursor = cursor;
    return p->host.set_cursor(p->host.user, w->id, cursor);
}

static LnvResult lnv_host_clipboard_set(LnvPlatform *p, const char *utf8)
{
    if (p->host.set_clipboard_text == NULL) {
        return lnv_platform_fail_(p, LNV_ERR_UNSUPPORTED, "lnv_platform_clipboard_set_text: the host provides no clipboard");
    }
    return p->host.set_clipboard_text(p->host.user, utf8);
}

static LnvResult lnv_host_clipboard_get(LnvPlatform *p, LnvStrBuf *out)
{
    if (p->host.get_clipboard_text == NULL) {
        return lnv_platform_fail_(p, LNV_ERR_UNSUPPORTED, "lnv_platform_clipboard_get_text: the host provides no clipboard");
    }
    return p->host.get_clipboard_text(p->host.user, out);
}

static const LnvPlatformBackendIface lnv_host_iface_ = {
    "host",
    lnv_host_destroy,
    lnv_host_caps,
    lnv_host_pump,
    lnv_host_wake,
    lnv_host_window_create,
    lnv_host_window_destroy,
    lnv_host_set_title,
    NULL,   /* window_set_size: the host sizes its windows and reports RESIZED */
    NULL,   /* window_show */
    NULL,   /* window_set_fullscreen */
    lnv_host_set_text_input,
    lnv_host_set_cursor,
    lnv_host_clipboard_set,
    lnv_host_clipboard_get,
    NULL,   /* show_file_dialog */
    NULL,   /* display_count */
    NULL,   /* display_info */
    NULL,   /* system_theme */
    NULL,   /* window_set_hit_test */
    NULL,   /* open_url */
    NULL,   /* window_minimize */
    NULL,   /* window_maximize */
    NULL,   /* window_restore */
    NULL,   /* window_is_maximized */
    NULL,   /* window_set_a11y_get_object */
    lnv_host_caps_ex,
    NULL,   /* window_get_position */
    NULL,   /* window_set_position */
    NULL,   /* window_set_min_size */
    NULL,   /* window_set_max_size */
    NULL,   /* window_set_icon */
    NULL,   /* window_set_always_on_top */
    NULL,   /* window_is_always_on_top */
    NULL,   /* window_set_parent */
    NULL,   /* window_set_modal */
    NULL,   /* window_display_id */
    NULL,   /* window_coord_frame */
    NULL,   /* display_info_ex */
    lnv_host_update_text_input_area,
    NULL,   /* now_ns: host uses lnv_time_now_ns() */
    NULL,   /* window_get_borders_dip */
};

LnvResult lnv_platform_host_init_(LnvPlatform *p)
{
    p->be = &lnv_host_iface_;
    return LNV_OK;
}
