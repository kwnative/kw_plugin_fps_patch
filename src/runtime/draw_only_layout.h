/* SPDX-FileCopyrightText: 2026 N.Leiten
 * SPDX-License-Identifier: LicenseRef-KW-Game-Plugin */
#ifndef KW_FPS_DRAW_ONLY_LAYOUT_H
#define KW_FPS_DRAW_ONLY_LAYOUT_H
#include <kwengine/timing/game_layout.h>
#include <kwf/plugin.h>

/* Resolved RVAs only. This discovers sites; it does not install hooks or make
 * any assertion that invoking an extra draw is safe. */
struct fps_draw_only_layout {
    u32 phase, logic_global, display_global, display_draw, display_draw_slot;
    u32 camera_call, camera_target;
    u32 position_entry, position_spline;
    u32 matrix_cache, matrix_blend;
    u32 particle_call, particle_target, clock_advance;
    /* Native call before the clock advance; behavior resembles the older
     * engine's terrain-track update and requires visual verification. */
    u32 terrain_tracks_call, terrain_tracks_target;
};
struct fps_draw_camera_layout { u32 scroll_target, scroll_slot, zoom_site, zoom_pitch, camera_rebuild; };

BOOL fps_draw_only_resolve(const GameLayout *game, struct fps_draw_only_layout *out);
/* Additional fail-closed discovery for the native-presentation experiment. */
BOOL fps_draw_only_resolve_matrix_entry(const GameLayout *game, const struct fps_draw_only_layout *layout, u32 *out);
/* Research-only discovery of the vehicle-tilt call, without installing it. */
BOOL fps_draw_only_resolve_tilt(const GameLayout *game, u32 *call_rva, u32 *target_rva);
BOOL fps_draw_only_resolve_camera(const GameLayout *game, struct fps_draw_camera_layout *out);
BOOL fps_draw_only_resolve_camera_for_plugin(const GameLayout *game, const struct kwf_context *context,
                                             struct fps_draw_camera_layout *out);
#ifdef KWFPS_LAYOUT_TESTING
BOOL fps_draw_only_resolve_camera_encoded(const GameLayout *game, u32 encoded_base, struct fps_draw_camera_layout *out);
BOOL fps_draw_only_resolve_camera_encoded_for_plugin(const GameLayout *game, u32 encoded_base, const struct kwf_context *context,
                                                     struct fps_draw_camera_layout *out);
/* Offline mapped images retain their original absolute operands. */
BOOL fps_draw_only_resolve_encoded(const GameLayout *game, u32 encoded_base, struct fps_draw_only_layout *out);
BOOL fps_draw_only_resolve_matrix_entry_encoded(const GameLayout *game, u32 encoded_base,
                                                const struct fps_draw_only_layout *layout, u32 *out);
#endif
#endif
