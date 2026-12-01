/* SPDX-FileCopyrightText: 2026 N.Leiten
 * SPDX-License-Identifier: LicenseRef-KW-Game-Plugin */
#include "../src/runtime/draw_simulation_guard.h"
#include <assert.h>
#include <stdio.h>

int main(void)
{
    struct fps_draw_simulation_guard s = {0};
    uint32_t frame = 0, now = 0;
    assert(fps_draw_simulation_guard_sample(&s, frame, now, 67, 115, 1));
    for (unsigned i = 0; i < 29; ++i) {
        ++frame; now += 90;
        assert(fps_draw_simulation_guard_sample(&s, frame, now, 67, 115, 1));
        assert(fps_draw_simulation_guard_sample(&s, frame, now + 1, 67, 115, 1)); /* duplicate callback */
    }
    ++frame; now += 90;
    assert(!fps_draw_simulation_guard_sample(&s, frame, now, 67, 115, 1) && s.blocked);
    for (unsigned i = 0; i < 29; ++i) {
        ++frame; now += 67;
        assert(!fps_draw_simulation_guard_sample(&s, frame, now, 67, 115, 1));
    }
    ++frame; now += 67;
    assert(fps_draw_simulation_guard_sample(&s, frame, now, 67, 115, 1) && !s.blocked);
    for (unsigned i = 0; i < 30; ++i) {
        ++frame; now += i == 10 ? 300 : 67; /* one hitch is not sustained load */
        assert(fps_draw_simulation_guard_sample(&s, frame, now, 67, 115, 1));
    }
    now += 1000; ++frame;
    assert(fps_draw_simulation_guard_sample(&s, frame, now, 67, 115, 1)); /* pause gap */
    assert(!fps_draw_simulation_guard_sample(&s, frame, now, 0, 115, 1) && !s.initialized);
    frame = UINT32_MAX - 1u; now = UINT32_MAX - 100u;
    assert(fps_draw_simulation_guard_sample(&s, frame, now, 67, 115, 1));
    frame += 2; now += 134; /* both frame and timer wrap */
    assert(fps_draw_simulation_guard_sample(&s, frame, now, 67, 115, 1) && s.cycles == 2);
    struct fps_draw_simulation_guard loose = {0}, tight = {0};
    assert(fps_draw_simulation_guard_sample(&loose, 0, 0, 67, 115, 1));
    assert(fps_draw_simulation_guard_sample(&tight, 0, 0, 67, 108, 1));
    for (uint32_t i = 1; i <= 30; ++i) {
        (void)fps_draw_simulation_guard_sample(&loose, i, 76 * i, 67, 115, 1);
        (void)fps_draw_simulation_guard_sample(&tight, i, 76 * i, 67, 108, 1);
    }
    assert(!loose.blocked && tight.blocked);
    assert(!fps_draw_simulation_guard_sample(&s, frame, now, 67, 99, 1) && !s.initialized);
    struct fps_draw_simulation_guard staged = {0};
    frame = now = 0;
    assert(fps_draw_simulation_guard_sample(&staged, frame, now, 67, 115, 2));
    for (unsigned i = 0; i < 60; ++i) {
        ++frame; now += 90;
        (void)fps_draw_simulation_guard_sample(&staged, frame, now, 67, 115, 2);
        if (i == 29) assert(staged.level == 1 && !staged.blocked);
    }
    assert(staged.level == 2 && staged.blocked);
    for (unsigned i = 0; i < 60; ++i) {
        ++frame; now += 67;
        (void)fps_draw_simulation_guard_sample(&staged, frame, now, 67, 115, 2);
        if (i == 29) assert(staged.level == 1 && !staged.blocked);
    }
    assert(staged.level == 0 && !staged.blocked);
    puts("PASS sustained simulation budget guard, recovery, duplicate frames and wraps");
    return 0;
}
