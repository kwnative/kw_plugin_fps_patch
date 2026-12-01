/* SPDX-FileCopyrightText: 2026 N.Leiten
 * SPDX-License-Identifier: LicenseRef-KW-Game-Plugin */
#ifndef KW_FPS_DRAW_RENDER_CORE_H
#define KW_FPS_DRAW_RENDER_CORE_H
#include "draw_interpolation.h"
#include "draw_scratch.h"

/* These buffers live for the process lifetime; references returned during an
 * extra draw remain distinct until it completes. Exhaustion uses native cache. */
enum { FPS_DRAW_POSITION_CAPACITY = 16384, FPS_DRAW_MATRIX_CAPACITY = 4096 };
struct fps_draw_render_core {
    struct fps_draw_scratch positions, matrices;
    float position_storage[FPS_DRAW_POSITION_CAPACITY][3];
    float matrix_storage[FPS_DRAW_MATRIX_CAPACITY][12];
    fps_draw_spline_fn spline;
    fps_draw_matrix_blend_fn blend;
    uint32_t frame, logic_frame, frame_valid, active, fault;
    float alpha;
};

void fps_draw_render_init(struct fps_draw_render_core *core, fps_draw_spline_fn spline, fps_draw_matrix_blend_fn blend);
int fps_draw_render_begin(struct fps_draw_render_core *core, uint32_t frame, uint32_t logic_frame, int frame_valid, float alpha);
void fps_draw_render_end(struct fps_draw_render_core *core);
const void *fps_draw_render_position(struct fps_draw_render_core *core, const void *object);
const void *fps_draw_render_matrix(struct fps_draw_render_core *core, const void *object);
#endif
