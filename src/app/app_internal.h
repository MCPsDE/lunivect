/*
 * Lunivect App - internal helpers shared between src/app and unit tests (not installed).
 * SPDX-License-Identifier: MIT
 */
#ifndef LUNIVECT_SRC_APP_INTERNAL_H
#define LUNIVECT_SRC_APP_INTERNAL_H

#include "lunivect/app.h"

LNV_EXTERN_C_BEGIN

/* Resolved floating-window placement from a DockSpace hint (x/y = RFC-0026 virtual desktop
 * coordinates, w/h = DIP) and a display list (RFC-0023 §2.7 erratum, KI-403). */
typedef struct LnvAppFloatingPlacement_ {
    int32_t desktop_x;
    int32_t desktop_y;
    int32_t width_dip;
    int32_t height_dip;
    float target_content_scale;
    float target_coord_scale;
    bool clamped_to_display;
} LnvAppFloatingPlacement_;

/**
 * Pure placement resolver (no OS/windowing calls): validates and clamps floating-window
 * coordinates against `displays[0..display_count-1]` so an off-screen or removed-display hint is
 * pulled back into the nearest display's usable area with a clickable titlebar, while preserving
 * exact virtual desktop coordinates for on-screen (including negative-origin, mixed-DPI, and
 * cross-display straddling) windows.
 */
void lnv_app_resolve_floating_placement_(LnvRect hint, float fallback_scale, uint32_t max_texture_2d,
                                         const LnvDisplayInfoEx *displays, uint32_t display_count,
                                         LnvAppFloatingPlacement_ *out);

LNV_EXTERN_C_END

#endif /* LUNIVECT_SRC_APP_INTERNAL_H */
