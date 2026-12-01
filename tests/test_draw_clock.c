/* SPDX-FileCopyrightText: 2026 N.Leiten
 * SPDX-License-Identifier: LicenseRef-KW-Game-Plugin */
#include "../src/runtime/draw_clock.h"
#include "../src/runtime/draw_budget.h"
#include <assert.h>
#include <stdio.h>

int main(void)
{
    struct fps_draw_clock s = {0};
    uint32_t elapsed = 0, stock = 0;
    for (unsigned i = 0; i < 10000; ++i) {
        uint32_t step = i % 2 ? 33u : 34u;
        if (i % 3) {
            uint32_t extra = fps_draw_clock_advance(&s, step, 0, 1);
            assert(extra == step / 2u);
            elapsed += extra;
            assert(fps_draw_clock_advance(&s, step, 0, 1) == 0);
        }
        elapsed += fps_draw_clock_advance(&s, step, 1, 0);
        stock += step;
        assert(elapsed == stock && s.debt == 0);
    }
    assert(fps_draw_clock_advance(&s, 33, 0, 1) == 16);
    assert(fps_draw_clock_advance(&s, 33, 0, 0) == 0 && s.debt == 16);
    assert(fps_draw_clock_advance(&s, 10, 1, 0) == 0 && s.debt == 6);
    assert(fps_draw_clock_advance(&s, 10, 1, 0) == 4 && s.debt == 0);
    assert(!fps_draw_clock_borrow(NULL, 33, 1, 3));
    assert(!fps_draw_clock_borrow(&s, 33, 1, 0));
    assert(!fps_draw_clock_borrow(&s, 33, 3, 3));
    assert(fps_draw_clock_borrow(&s, 33, 1, 3) == 11);
    assert(fps_draw_clock_borrow(&s, 33, 2, 3) == 11);
    assert(!fps_draw_clock_borrow(&s, 33, 1, 3));
    assert(fps_draw_clock_advance(&s, 33, 1, 0) == 11 && !s.debt);
    assert(fps_draw_clock_borrow(&s, UINT32_MAX, 2, 3) == 2863311530u);
    assert(fps_draw_clock_advance(&s, UINT32_MAX, 1, 0) == 1431655765u && !s.debt);
    /* Exercise each supported cadence together with the native clock. These
     * checks concern arithmetic only, not engine rendering or pacing. */
    const uint32_t rates[] = {45, 60, 75, 90, 105, 120, 135, 144, 150};
    for (unsigned rate = 0; rate < sizeof(rates) / sizeof(rates[0]); ++rate) {
        struct fps_draw_cadence cadence;
        uint32_t test_elapsed = 0, test_stock = 0;
        unsigned draws = 0;
        assert(fps_draw_cadence_reset(&cadence, rates[rate]));
        for (unsigned frame = 0; frame < 300; ++frame) {
            uint32_t step = frame % 2 ? 33u : 34u;
            unsigned slots = fps_draw_cadence_next(&cadence);
            for (unsigned slot = 0; slot < slots; ++slot) {
                /* Simulate unpredictable budget skips without accumulating a
                 * backlog. Any accepted later slot uses its true phase. */
                if ((frame + slot) % 7 == 0) continue;
                test_elapsed += fps_draw_clock_borrow(&s, step, slot + 1u, slots + 1u);
                ++draws;
            }
            test_elapsed += fps_draw_clock_advance(&s, step, 1, 0);
            test_stock += step;
            assert(test_elapsed == test_stock && !s.debt);
        }
        assert(draws > 0);
    }
    assert(fps_draw_clock_advance(NULL, UINT32_MAX, 2, 0) == UINT32_MAX - 1u);
    puts("PASS extra-draw clock advance, repayment, skipped frames and 32-bit wrap");
    return 0;
}
