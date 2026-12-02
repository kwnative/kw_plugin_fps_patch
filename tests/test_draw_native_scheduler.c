/* SPDX-FileCopyrightText: 2026 N.Leiten
 * SPDX-License-Identifier: LicenseRef-KW-Game-Plugin */
#include "../src/runtime/draw_native_scheduler.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>

struct fake_clock { uint32_t now, increment, waits; };
static uint32_t fake_now(void *ctx) { return ((struct fake_clock *)ctx)->now; }
static void fake_wait(void *ctx, uint32_t milliseconds)
{
    struct fake_clock *clock = ctx;
    clock->now += milliseconds * clock->increment;
    ++clock->waits;
}
int main(void)
{
    struct fps_draw_native_scheduler scheduler;
    struct fps_draw_interval interval;
    struct fake_clock clock = {100, 1, 0};
    assert(!fps_draw_scheduler_init(&scheduler, 60, 0));
    assert(!fps_draw_scheduler_init(&scheduler, 151, 1000000));
    assert(fps_draw_scheduler_init(&scheduler, 60, 1000000));
    assert(!fps_draw_scheduler_interval(&scheduler, &interval, 0, 30, 15, 1.0f, 66.0f));
    assert(!fps_draw_scheduler_interval(&scheduler, &interval, 1, 60, 15, 1.0f, 66.0f));
    assert(!fps_draw_scheduler_interval(&scheduler, &interval, 1, 30, 15, NAN, 66.0f));
    assert(!fps_draw_scheduler_interval(&scheduler, &interval, 1, 30, 15, 1.0f, NAN));
    assert(fps_draw_scheduler_interval(&scheduler, &interval, 1, 30, 15, 1.0f, 66.0f));
    assert(fps_draw_scheduler_wait(&scheduler, &interval, 100, 4000, 5, fake_now, fake_wait, &clock) == FPS_DRAW_READY);
    assert(clock.now == 117 && clock.waits == 17);
    assert(fps_draw_scheduler_wait(&scheduler, &interval, 100, 4000, 5, fake_now, fake_wait, &clock) == FPS_DRAW_NO_SLOT);
    assert(fps_draw_scheduler_interval(&scheduler, &interval, 1, 30, 15, 1.0f, 66.0f));
    clock.now = 121; assert(fps_draw_scheduler_wait(&scheduler, &interval, 100, 4000, 5, fake_now, fake_wait, &clock) == FPS_DRAW_LATE);
    assert(fps_draw_scheduler_interval(&scheduler, &interval, 1, 30, 15, 1.0f, 66.0f));
    clock.now = 117; assert(fps_draw_scheduler_wait(&scheduler, &interval, 100, 15000, 5, fake_now, fake_wait, &clock) == FPS_DRAW_OVER_BUDGET);
    assert(fps_draw_scheduler_interval(&scheduler, &interval, 1, 30, 15, 1.0f, 66.0f));
    clock.now = 100; clock.waits = 0;
    assert(fps_draw_scheduler_wait(&scheduler, &interval, 100, 15000, 5, fake_now, fake_wait, &clock) == FPS_DRAW_OVER_BUDGET);
    assert(clock.now == 100 && clock.waits == 0); /* doomed slots must not delay the simulation */
    assert(fps_draw_scheduler_interval(&scheduler, &interval, 1, 30, 15, 1.0f, 66.0f));
    clock.now = 100; clock.increment = 12; clock.waits = 0;
    assert(fps_draw_scheduler_wait(&scheduler, &interval, 100, 4000, 5, fake_now, fake_wait, &clock) == FPS_DRAW_LATE);
    assert(clock.waits == 2); /* a late OS wake-up never causes a catch-up draw */
    assert(fps_draw_scheduler_interval(&scheduler, &interval, 1, 30, 15, 1.0f, 66.0f));
    clock.now = 100; clock.increment = 0; clock.waits = 0;
    assert(fps_draw_scheduler_wait(&scheduler, &interval, 100, 4000, 5, fake_now, fake_wait, &clock) == FPS_DRAW_BAD_TIMING);
    assert(clock.waits == 32); /* broken/frozen timer cannot block the engine indefinitely */
    assert(fps_draw_scheduler_interval(&scheduler, &interval, 1, 30, 15, 1.0f, 66.0f));
    clock.now = UINT32_MAX - 4u; clock.increment = 1; clock.waits = 0;
    assert(fps_draw_scheduler_wait(&scheduler, &interval, UINT32_MAX - 4u, 4000, 5, fake_now, fake_wait, &clock) == FPS_DRAW_READY);
    assert(clock.now == 12u && clock.waits == 17);
    assert(fps_draw_scheduler_init(&scheduler, 90, 1000000));
    assert(fps_draw_scheduler_interval(&scheduler, &interval, 1, 30, 15, 1.0f, 66.0f));
    clock.now = 100; clock.waits = 0;
    assert(fps_draw_scheduler_wait(&scheduler, &interval, 100, 2000, 2, fake_now, fake_wait, &clock) == FPS_DRAW_READY);
    assert(clock.now == 111);
    assert(fps_draw_scheduler_wait(&scheduler, &interval, 100, 2000, 2, fake_now, fake_wait, &clock) == FPS_DRAW_READY);
    assert(clock.now == 122);
    /* A costly interval is abandoned before waiting; the next native pass
     * starts fresh and can render normally once the scene becomes cheaper. */
    assert(fps_draw_scheduler_interval(&scheduler, &interval, 1, 30, 15, 1.0f, 66.0f));
    clock.now = 133; clock.waits = 0;
    assert(fps_draw_scheduler_wait(&scheduler, &interval, 133, 18000, 5, fake_now, fake_wait, &clock) == FPS_DRAW_OVER_BUDGET);
    assert(clock.now == 133 && clock.waits == 0);
    assert(fps_draw_scheduler_interval(&scheduler, &interval, 1, 30, 15, 1.0f, 66.0f));
    clock.now = 166; clock.waits = 0;
    assert(fps_draw_scheduler_wait(&scheduler, &interval, 166, 2000, 2, fake_now, fake_wait, &clock) == FPS_DRAW_READY);
    assert(clock.now == 177 && clock.waits == 11);
    /* A late first optional slot must not suppress later slots that can
     * still fit inside the same native interval. */
    assert(fps_draw_scheduler_init(&scheduler, 150, 1000000));
    assert(fps_draw_scheduler_interval(&scheduler, &interval, 1, 30, 15, 1.0f, 66.0f));
    clock.now = 111; clock.increment = 1; clock.waits = 0;
    assert(fps_draw_scheduler_wait(&scheduler, &interval, 100, 2000, 5, fake_now, fake_wait, &clock) == FPS_DRAW_READY);
    assert(clock.now == 114 && interval.next == 2 && clock.waits == 3);
    assert(fps_draw_scheduler_interval(&scheduler, &interval, 1, 30, 15, 1.0f, 66.0f));
    clock.now = 140; clock.waits = 0;
    assert(fps_draw_scheduler_wait(&scheduler, &interval, 100, 2000, 5, fake_now, fake_wait, &clock) == FPS_DRAW_LATE);
    assert(clock.waits == 0);
    puts("PASS native draw scheduler rates, timing, budget, NaN rejection and timer wrap");
    return 0;
}
