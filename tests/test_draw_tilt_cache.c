/* SPDX-FileCopyrightText: 2026 N.Leiten
 * SPDX-License-Identifier: LicenseRef-KW-Game-Plugin */
#include "../src/runtime/draw_tilt_cache.h"
#include <assert.h>
#include <stdio.h>

int main(void)
{
    static struct fps_draw_tilt_cache cache;
    float source[4] = { 1.0f, -2.0f, 3.0f, 4.0f }, out[4] = {0};
    fps_draw_tilt_store(&cache, 0x1000, 0x2000, 7, source);
    assert(!fps_draw_tilt_load(&cache, 0x1000, 0x2000, 7, out));
    fps_draw_tilt_new_epoch(&cache);
    fps_draw_tilt_store(&cache, 0x1000, 0x2000, 7, source);
    assert(fps_draw_tilt_load(&cache, 0x1000, 0x2000, 7, out) && !memcmp(source, out, sizeof(out)));
    assert(!fps_draw_tilt_load(&cache, 0x1000, 0x2001, 7, out));
    assert(!fps_draw_tilt_load(&cache, 0x1000, 0x2000, 8, out));
    assert(!fps_draw_tilt_load(&cache, 0, 0x2000, 7, out));
    uintptr_t collision = 0x1010;
    while (fps_draw_tilt_index(collision) != fps_draw_tilt_index(0x1000)) collision += 16;
    fps_draw_tilt_store(&cache, collision, 0x3000, 7, source);
    assert(!fps_draw_tilt_load(&cache, 0x1000, 0x2000, 7, out));
    assert(fps_draw_tilt_load(&cache, collision, 0x3000, 7, out));
    fps_draw_tilt_new_epoch(&cache);
    assert(!fps_draw_tilt_load(&cache, 0x1000, 0x2000, 7, out));
    fps_draw_tilt_store(&cache, 0x1000, 0x2000, 7, source);
    cache.epoch = UINT32_MAX;
    fps_draw_tilt_new_epoch(&cache);
    assert(cache.epoch == 1 && !fps_draw_tilt_load(&cache, 0x1000, 0x2000, 7, out));
    puts("PASS tilt cache: draw epoch, identity, frame and wrap checks");
    return 0;
}
