/* SPDX-FileCopyrightText: 2026 N.Leiten
 * SPDX-License-Identifier: LicenseRef-KW-Game-Plugin */
#include "../src/runtime/draw_budget.h"
#include <assert.h>
#include <stdio.h>

int main(void)
{
    struct fps_draw_budget s;
    struct fps_draw_estimator estimate = {0};
    struct fps_draw_cadence cadence;
    struct fps_draw_interval interval;
    uint64_t due;
    const unsigned rates[] = {45, 60, 75, 90, 120, 144, 150};
    assert(!fps_draw_cadence_reset(NULL, 60));
    assert(!fps_draw_cadence_reset(&cadence, 151));
    assert(fps_draw_cadence_next(&cadence) == 0);
    assert(fps_draw_cadence_reset(&cadence, 90));
    assert(fps_draw_interval_begin(&interval, &cadence, 100, 133, 1000));
    assert(fps_draw_interval_due(&interval, &due) && due == 111);
    assert(!fps_draw_interval_take(&interval, 110, 1, 1));
    assert(fps_draw_interval_take(&interval, 111, 1, 1));
    assert(fps_draw_interval_due(&interval, &due) && due == 122);
    assert(!fps_draw_interval_take(&interval, 111, 1, 1));
    assert(fps_draw_interval_take(&interval, 122, 1, 1));
    assert(!fps_draw_interval_due(&interval, &due));
    assert(!fps_draw_interval_take(&interval, 123, 1, 1));
    assert(fps_draw_interval_begin(&interval, &cadence, 100, 133, 1000));
    assert(fps_draw_interval_take(&interval, 122, 1, 1)); /* expired first slot */
    assert(!fps_draw_interval_take(&interval, 122, 1, 1));
    assert(!fps_draw_interval_take(&interval, 121, 1, 1)); /* clock went backwards */
    assert(!fps_draw_interval_take(&interval, 123, 1, 1));
    assert(fps_draw_interval_begin(&interval, &cadence, 100, 133, 1000));
    assert(!fps_draw_interval_take(&interval, 111, UINT64_MAX, 1));
    assert(fps_draw_interval_take(&interval, 122, 1, 1));
    assert(!fps_draw_interval_begin(&interval, &cadence, 100, 100, 1000));
    assert(!fps_draw_interval_begin(&interval, &cadence, 100, 102, 1000));
    assert(!fps_draw_interval_due(&interval, &due));
    for (unsigned i = 0; i < sizeof(rates) / sizeof(rates[0]); ++i) {
        unsigned total = 0;
        assert(fps_draw_cadence_reset(&cadence, rates[i]));
        for (unsigned frame = 0; frame < 300; ++frame) {
            unsigned extra = fps_draw_cadence_next(&cadence);
            assert(extra <= 4);
            total += extra;
        }
        assert(total == (rates[i] - 30) * 10);
        assert(cadence.remainder == 0);
        assert(fps_draw_cadence_reset(&cadence, rates[i]));
        total = 0;
        for (unsigned frame = 0; frame < 300; ++frame) {
            uint64_t start = (uint64_t)frame * 33333u;
            assert(fps_draw_interval_begin(&interval, &cadence, start, start + 33333u, 1000000));
            while (fps_draw_interval_due(&interval, &due)) {
                assert(fps_draw_interval_take(&interval, due, 1, 1));
                ++total;
                assert(!fps_draw_interval_take(&interval, due, 1, 1));
            }
        }
        assert(total == (rates[i] - 30) * 10);
    }
    /* A skipped optional draw does not turn into a burst next interval. */
    assert(fps_draw_cadence_reset(&cadence, 45));
    assert(fps_draw_cadence_next(&cadence) == 0);
    assert(fps_draw_cadence_next(&cadence) == 1);
    assert(fps_draw_cadence_next(&cadence) == 0);
    fps_draw_estimator_sample(&estimate, 0); assert(!estimate.valid);
    fps_draw_estimator_sample(&estimate, 100); assert(estimate.valid && estimate.ticks == 100);
    fps_draw_estimator_sample(&estimate, 20); assert(estimate.ticks == 80);
    fps_draw_estimator_sample(&estimate, 120); assert(estimate.ticks == 120);
    /* A 92.492 ms inclusive draw occurred in an isolated trace at 10 MHz.
     * It must suppress an optional draw in the following 33.3 ms pass. */
    fps_draw_estimator_sample(&estimate, 924920);
    assert(fps_draw_budget_begin(&s, 0, 333333, 10000000, 60));
    assert(!fps_draw_budget_take(&s, 166667, estimate.ticks, 10000));
    /* An actual draw may exceed any prediction. After an unexpected long
     * sample the following pass must skip, then conservative measurements
     * eventually permit extra frames again without a catch-up burst. */
    estimate.ticks = 5000; estimate.valid = 1;
    assert(fps_draw_budget_begin(&s, 0, 33333, 1000000, 60));
    assert(fps_draw_budget_take(&s, 16667, estimate.ticks, 1000));
    fps_draw_estimator_sample(&estimate, 92492);
    unsigned resumed = 0;
    for (unsigned pass = 0; pass < 20; ++pass) {
        assert(fps_draw_budget_begin(&s, 0, 33333, 1000000, 60));
        int take = fps_draw_budget_take(&s, 16667, estimate.ticks, 1000);
        if (pass == 0) assert(!take);
        if (take) { resumed = 1; assert(!fps_draw_budget_take(&s, 16667, estimate.ticks, 1000)); }
        fps_draw_estimator_sample(&estimate, 5000);
    }
    assert(resumed);
    assert(!fps_draw_budget_begin(&s, 0, 1, 0, 60));
    assert(!fps_draw_budget_begin(&s, 0, 1, 30, 60));
    assert(!fps_draw_budget_begin(&s, 0, 1001, 1000, 60));
    assert(!fps_draw_budget_begin(&s, 0, 33, 1000, 241));
    assert(fps_draw_budget_begin(&s, 1000, 1034, 1000, 90));
    assert(!fps_draw_budget_take(&s, 1012, 0, 2));
    assert(!fps_draw_budget_take(&s, 1011, 4, 2));
    assert(fps_draw_budget_take(&s, 1012, 4, 2));
    assert(!fps_draw_budget_take(&s, 1012, 4, 2));
    assert(fps_draw_budget_take(&s, 1023, 4, 2));
    assert(!fps_draw_budget_take(&s, 1030, 4, 2));
    assert(!fps_draw_budget_take(&s, 1034, 0, 0));
    assert(fps_draw_budget_begin(&s, 0, 100, 1000, 120));
    assert(fps_draw_budget_take(&s, 50, 1, 1));
    assert(!fps_draw_budget_take(&s, 50, 1, 1));
    assert(!fps_draw_budget_take(&s, 99, UINT64_MAX, 1));
    assert(fps_draw_budget_begin(&s, UINT64_MAX - 100, UINT64_MAX, 1000, 60));
    assert(fps_draw_budget_take(&s, UINT64_MAX - 83, 1, 1));
    for (uint32_t rate = 30; rate <= 240; ++rate) {
        uint64_t last = 0;
        unsigned draws = 0;
        assert(fps_draw_budget_begin(&s, 0, 1000000, 30000000, rate));
        for (uint64_t t = 0; t < 1000000; t += 997) {
            if (fps_draw_budget_take(&s, t, 12000, 6000)) {
                assert(t + 18000 <= s.end && (!draws || t > last));
                assert(!fps_draw_budget_take(&s, t, 12000, 6000));
                last = t; ++draws;
            }
        }
        assert(draws <= rate / 30);
    }
    puts("PASS draw budget deadlines, frame slots, no catch-up bursts and bounded arithmetic");
    return 0;
}
