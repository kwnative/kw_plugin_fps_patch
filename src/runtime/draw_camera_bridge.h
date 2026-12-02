/* SPDX-FileCopyrightText: 2026 N.Leiten
 * SPDX-License-Identifier: LicenseRef-KW-Game-Plugin */
#ifndef KW_FPS_DRAW_CAMERA_BRIDGE_H
#define KW_FPS_DRAW_CAMERA_BRIDGE_H
#include <windows.h>
#include <stdint.h>
typedef unsigned (*fps_camera_parts_fn)(void);
struct fps_camera_diagnostics {
    uint32_t scroll_split, zoom_split, native_scroll_drain, native_zoom_drain;
    uint32_t cancelled_pending, extra_calls, extra_pending, extra_wrong_thread;
};
BOOL fps_camera_bridge_configure(uintptr_t scroll, uintptr_t pitch, uintptr_t rebuild, uintptr_t view_global,
                                 uintptr_t zoom_continue, const volatile uint32_t *pass_start, fps_camera_parts_fn parts);
uintptr_t fps_camera_bridge_scroll_target(void);
uintptr_t fps_camera_bridge_zoom_target(void);
void fps_camera_bridge_before_native(void);
void fps_camera_bridge_before_extra(void);
void fps_camera_bridge_cancel(void);
void fps_camera_bridge_counts(uint32_t *scroll_calls, uint32_t *zoom_calls, uint32_t *extra_steps);
uint32_t fps_camera_bridge_zoom_entries(void);
void fps_camera_bridge_diagnostics(struct fps_camera_diagnostics *out);
#endif
