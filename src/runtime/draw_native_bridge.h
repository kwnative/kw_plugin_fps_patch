/* SPDX-FileCopyrightText: 2026 N.Leiten
 * SPDX-License-Identifier: LicenseRef-KW-Game-Plugin */
#ifndef KW_FPS_DRAW_NATIVE_BRIDGE_H
#define KW_FPS_DRAW_NATIVE_BRIDGE_H
#include "draw_native_plan.h"
#include "draw_render_core.h"

/* One process-lifetime bridge. Hooked functions cannot be unloaded while the
 * engine is running. This is internal to the plugin, not a published SDK. */
struct fps_draw_bridge_config {
    uintptr_t particle_target, tracks_target, camera_target, draw_target;
    uintptr_t position_continue, matrix_continue, clock_continue;
    const volatile uint32_t *clock_step;
    uint32_t *clock_accumulator;
    fps_draw_spline_fn spline;
    fps_draw_matrix_blend_fn blend;
};
BOOL fps_draw_bridge_configure(const struct fps_draw_bridge_config *config);
void fps_draw_bridge_targets(struct fps_draw_native_targets *targets, uintptr_t phase_hook);
BOOL fps_draw_bridge_can_begin(DWORD thread);
BOOL fps_draw_bridge_begin(DWORD thread, uint32_t frame, uint32_t logic_frame, float alpha,
                           uint32_t fraction_numerator, uint32_t fraction_denominator);
void fps_draw_bridge_end(void);
BOOL fps_draw_bridge_faulted(void);
uint64_t fps_draw_bridge_estimate(void);
void fps_draw_bridge_sample(uint64_t elapsed_ticks);
#ifdef KWFPS_NATIVE_RUNTIME_TESTING
void fps_draw_bridge_test_post_draw(void (*callback)(void));
unsigned fps_draw_bridge_test_faults(void);
void fps_draw_bridge_test_menu_draw(void);
typedef void (*fps_draw_test_position_sink)(uintptr_t object, uint32_t client_frame, uint32_t logic_frame,
                                            uint32_t alpha_bits, uint32_t pass_kind,
                                            const float *native_position, const float *presented_position);
void fps_draw_bridge_test_position_trace(fps_draw_test_position_sink sink, uint32_t from_logic_frame);
typedef void (*fps_draw_test_clock_sink)(uint32_t extra, uint32_t frames, uint32_t step, uint32_t delta,
                                        uint32_t debt, uint32_t accumulator);
void fps_draw_bridge_test_clock_trace(fps_draw_test_clock_sink sink);
void fps_draw_bridge_use_default_config(void);
uintptr_t fps_draw_bridge_test_tilt_target(uintptr_t native_target);
void fps_draw_bridge_test_tilt_counts(uint32_t *stored, uint32_t *reused, uint32_t *missed);
void fps_draw_bridge_test_camera_enable(void);
void fps_draw_bridge_test_native_targets(uintptr_t position_entry, uintptr_t matrix_entry, void (*before_draw)(void));
BOOL fps_draw_bridge_test_native_begin(DWORD thread, uint32_t client_frame, uint32_t logic_frame, float alpha);
void fps_draw_bridge_test_native_end(void);
#endif
#endif
