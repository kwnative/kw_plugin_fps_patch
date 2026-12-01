/* SPDX-FileCopyrightText: 2026 N.Leiten
 * SPDX-License-Identifier: LicenseRef-KW-Game-Plugin */
#ifndef KW_FPS_DRAW_SCRATCH_H
#define KW_FPS_DRAW_SCRATCH_H
#include <stdint.h>

/* Indices handed out during one draw must not be reused until that draw has
 * returned. UINT32_MAX denotes exhaustion; callers use a safe fallback. */
struct fps_draw_scratch { uint32_t used, capacity, exhausted; };

static inline void fps_draw_scratch_reset(struct fps_draw_scratch *scratch)
{
    if (scratch) scratch->used = 0;
}

static inline uint32_t fps_draw_scratch_take(struct fps_draw_scratch *scratch)
{
    if (!scratch) return UINT32_MAX;
    if (scratch->used >= scratch->capacity || scratch->used == UINT32_MAX) {
        if (scratch->exhausted != UINT32_MAX) ++scratch->exhausted;
        return UINT32_MAX;
    }
    return scratch->used++;
}
#endif
