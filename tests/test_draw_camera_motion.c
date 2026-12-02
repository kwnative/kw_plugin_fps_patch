/* SPDX-FileCopyrightText: 2026 N.Leiten
 * SPDX-License-Identifier: LicenseRef-KW-Game-Plugin */
#include "../src/runtime/draw_camera_motion.h"
#include "../src/runtime/draw_budget.h"
#include <assert.h>
#include <float.h>
#include <stdio.h>

int main(void)
{
    struct fps_camera_cadence cadence = {0};
    assert(fps_camera_cadence_parts(&cadence, 5) == 5);
    for (unsigned i = 0; i < 8; ++i) fps_camera_cadence_sample(&cadence, i & 1u);
    assert(fps_camera_cadence_parts(&cadence, 5) == 2);
    for (unsigned i = 0; i < 8; ++i) fps_camera_cadence_sample(&cadence, 4);
    assert(fps_camera_cadence_parts(&cadence, 5) == 5);
    assert(fps_camera_cadence_parts(&cadence, 2) == 2);
    for (unsigned i = 0; i < 8; ++i) fps_camera_cadence_sample(&cadence, 0);
    assert(fps_camera_cadence_parts(&cadence, 5) == 1);
    /* Changing the interpolation count after missed draws preserves motion. */
    struct fps_camera_scroll changing = {0};
    float move[2] = {10, 0}, step[2], travelled = 0;
    assert(fps_camera_scroll_begin(&changing, 1, move, 5, 0, step));
    travelled += step[0];
    assert(fps_camera_scroll_take(&changing, 1, 0, step));
    travelled += step[0];
    assert(fps_camera_scroll_begin(&changing, 1, move, 2, 0, step));
    travelled += step[0];
    assert(fps_camera_scroll_take(&changing, 1, 1, step));
    travelled += step[0];
    assert(fabsf(travelled - 20) < 0.0001f);
    for (unsigned parts = 1; parts <= 5; ++parts) {
        struct fps_camera_scroll scroll = {0};
        struct fps_camera_zoom zoom = {0};
        float delta[2] = {10, -5}, out[2], total[2], z;
        assert(fps_camera_scroll_begin(&scroll, 1, delta, parts, 0, out));
        total[0] = out[0]; total[1] = out[1];
        while (fps_camera_scroll_take(&scroll, 1, 0, out)) { total[0] += out[0]; total[1] += out[1]; }
        assert(fabsf(total[0] - 10) < 0.0001f && fabsf(total[1] + 5) < 0.0001f);
        assert(fps_camera_zoom_begin(&zoom, 1, 100, -10, parts, &z));
        while (fps_camera_zoom_take(&zoom, 1, z, 0, &z)) {}
        assert(fabsf(z - 90) < 0.0001f);
    }
    struct fps_camera_scroll scroll = {0};
    struct fps_camera_zoom zoom = {0};
    float d[2] = {12, 6}, out[2], z;
    assert(fps_camera_scroll_begin(&scroll, 1, d, 4, 0, out) && out[0] == 3);
    assert(fps_camera_scroll_begin(&scroll, 1, d, 4, 0, out) && out[0] == 12);
    assert(fps_camera_scroll_take(&scroll, 1, 1, out) && out[0] == 9);
    assert(!fps_camera_scroll_take(&scroll, 2, 1, out));
    assert(fps_camera_zoom_begin(&zoom, 1, 100, -12, 4, &z) && z == 97);
    assert(!fps_camera_zoom_take(&zoom, 1, 98, 0, &z) && !zoom.pending);
    assert(!fps_camera_zoom_begin(&zoom, 1, NAN, 1, 4, &z));
    assert(!fps_camera_zoom_begin(&zoom, 1, FLT_MAX, FLT_MAX, 1, &z));
    float huge[2] = {FLT_MAX, 0};
    assert(fps_camera_scroll_begin(&scroll, 1, huge, 2, 0, out));
    assert(!fps_camera_scroll_begin(&scroll, 1, huge, 1, 0, out) && !scroll.pending);
    fps_camera_scroll_cancel(&scroll);
    assert(fps_camera_scroll_begin(&scroll, 1, d, 4, 0, out) && out[0] == 3);
    assert(fps_camera_scroll_begin(&scroll, 1, d, 4, 1, out) && out[0] == 3);
    assert(fps_camera_scroll_take(&scroll, 1, 1, out) && out[0] == 18);
    fps_camera_scroll_cancel(&scroll); fps_camera_zoom_cancel(&zoom);
    for (uint32_t rate = 45; rate <= 150; ++rate) {
        struct fps_draw_cadence cadence;
        float applied = 0, intended = 0, current_zoom = 100;
        assert(fps_draw_cadence_reset(&cadence, rate));
        for (unsigned frame = 0; frame < 120; ++frame) {
            unsigned parts = fps_draw_cadence_next(&cadence) + 1u;
            float input[2] = {frame & 1u ? -0.25f : 1.25f, 0};
            assert(fps_camera_scroll_begin(&scroll, 1, input, parts, 0, out));
            applied += out[0]; intended += input[0];
            if (frame % 3u == 0) {
                assert(fps_camera_scroll_begin(&scroll, 1, input, parts, 1, out));
                applied += out[0]; intended += input[0];
            }
            assert(fps_camera_zoom_begin(&zoom, 1, current_zoom, -0.25f, parts, &current_zoom));
            for (unsigned draw = 1; draw < parts; ++draw) {
                if ((frame + draw) % 3u == 0) continue;
                if (fps_camera_scroll_take(&scroll, 1, 0, out)) applied += out[0];
                (void)fps_camera_zoom_take(&zoom, 1, current_zoom, 0, &current_zoom);
            }
            assert(fabsf(applied + scroll.step[0] * (float)scroll.pending - intended) < 0.01f);
        }
        if (fps_camera_scroll_take(&scroll, 1, 1, out)) applied += out[0];
        (void)fps_camera_zoom_take(&zoom, 1, current_zoom, 1, &current_zoom);
        assert(fabsf(applied - intended) < 0.01f && fabsf(current_zoom - 70.0f) < 0.01f);
        fps_camera_scroll_cancel(&scroll); fps_camera_zoom_cancel(&zoom);
    }
    puts("PASS camera motion conservation, interruption and invalid-input handling");
    return 0;
}
