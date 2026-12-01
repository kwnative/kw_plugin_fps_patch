/* SPDX-FileCopyrightText: 2026 N.Leiten
 * SPDX-License-Identifier: LicenseRef-KW-Game-Plugin */
#include "draw_render_core.h"
#include <string.h>

void fps_draw_render_init(struct fps_draw_render_core *core, fps_draw_spline_fn spline, fps_draw_matrix_blend_fn blend)
{
    if (!core) return;
    memset(core, 0, sizeof(*core));
    core->positions.capacity = FPS_DRAW_POSITION_CAPACITY;
    core->matrices.capacity = FPS_DRAW_MATRIX_CAPACITY;
    core->spline = spline; core->blend = blend;
}

int fps_draw_render_begin(struct fps_draw_render_core *core, uint32_t frame, uint32_t logic_frame, int frame_valid, float alpha)
{
    if (!core || core->active || core->fault || !core->spline || !core->blend || !(alpha >= 0.0f && alpha <= 1.0f)) return 0;
    fps_draw_scratch_reset(&core->positions); fps_draw_scratch_reset(&core->matrices);
    core->frame = frame; core->logic_frame = logic_frame; core->frame_valid = frame_valid != 0;
    core->alpha = alpha; core->active = 1;
    return 1;
}

void fps_draw_render_end(struct fps_draw_render_core *core)
{
    if (core) core->active = 0;
}

const void *fps_draw_render_position(struct fps_draw_render_core *core, const void *object)
{
    struct fps_draw_position_plan plan;
    if (!core || !core->active || core->fault || !fps_draw_position_plan(object, core->frame_valid, core->frame, &plan)) return NULL;
    if (plan.kind != FPS_POSITION_SPLINE) return plan.fallback;
    uint32_t slot = fps_draw_scratch_take(&core->positions);
    if (slot == UINT32_MAX) return plan.fallback;
    return fps_draw_interpolate_position(&plan, core->alpha, core->position_storage[slot], core->spline);
}

const void *fps_draw_render_matrix(struct fps_draw_render_core *core, const void *object)
{
    struct fps_draw_matrix_plan plan;
    if (!core || !core->active || core->fault || !fps_draw_matrix_plan(object, core->logic_frame, &plan)) return NULL;
    if (!plan.interpolate) return plan.fallback;
    const float *position = fps_draw_render_position(core, object);
    if (!position) return plan.fallback;
    uint32_t slot = fps_draw_scratch_take(&core->matrices);
    if (slot == UINT32_MAX) return plan.fallback;
    unsigned char old_matrix[48], old_position[12];
    unsigned char *data = (unsigned char *)(uintptr_t)object;
    memcpy(old_matrix, data + 0xf4u, sizeof(old_matrix));
    memcpy(old_position, data + 0x124u, sizeof(old_position));
    const void *result = fps_draw_interpolate_matrix(&plan, core->alpha, position, core->matrix_storage[slot], core->blend);
    if (memcmp(old_matrix, data + 0xf4u, sizeof(old_matrix)) || memcmp(old_position, data + 0x124u, sizeof(old_position))) {
        memcpy(data + 0xf4u, old_matrix, sizeof(old_matrix));
        memcpy(data + 0x124u, old_position, sizeof(old_position));
        core->fault = 1;
        return plan.fallback;
    }
    return result;
}
