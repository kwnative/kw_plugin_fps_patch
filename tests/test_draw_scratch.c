/* SPDX-FileCopyrightText: 2026 N.Leiten
 * SPDX-License-Identifier: LicenseRef-KW-Game-Plugin */
#include "../src/runtime/draw_scratch.h"
#include <assert.h>
#include <stdio.h>

int main(void)
{
    struct fps_draw_scratch s = {0, 3, 0};
    assert(fps_draw_scratch_take(&s) == 0);
    assert(fps_draw_scratch_take(&s) == 1);
    assert(fps_draw_scratch_take(&s) == 2);
    assert(fps_draw_scratch_take(&s) == UINT32_MAX && s.exhausted == 1);
    assert(fps_draw_scratch_take(&s) == UINT32_MAX && s.exhausted == 2);
    fps_draw_scratch_reset(&s);
    assert(fps_draw_scratch_take(&s) == 0 && s.exhausted == 2);
    s.used = s.capacity = s.exhausted = UINT32_MAX;
    assert(fps_draw_scratch_take(&s) == UINT32_MAX && s.exhausted == UINT32_MAX);
    assert(fps_draw_scratch_take(NULL) == UINT32_MAX);
    puts("PASS per-draw scratch indices never wrap or overwrite live results");
    return 0;
}
