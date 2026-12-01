/* SPDX-FileCopyrightText: 2026 N.Leiten
 * SPDX-License-Identifier: LicenseRef-KW-Game-Plugin */
#include "../src/runtime/stall_guard.h"
#include <assert.h>
#include <stdio.h>

static void advance(struct sg_policy *p, uint32_t *now, uint32_t elapsed, uint32_t budget)
{
    *now += elapsed;
    sg_cycle(p, *now, budget);
}

int main(void)
{
    struct sg_policy p;
    uint32_t now = 0;
    sg_reset(&p, 60); sg_cycle(&p, now, 66);
    /* One hitch, three consecutive slow cycles and periodic isolated spikes
     * do not outweigh healthy cycles in a full observation window. */
    advance(&p, &now, 400, 66);
    for (unsigned i = 0; i < 3; ++i) advance(&p, &now, 90, 66);
    for (unsigned i = 0; i < 70; ++i) advance(&p, &now, i % 10 == 0 ? 100 : 66, 66);
    assert(p.active == 60 && p.pending == 0);

    sg_reset(&p, 60); now = 0; sg_cycle(&p, now, 66);
    for (unsigned i = 0; i < 29; ++i) advance(&p, &now, 100, 66);
    assert(!p.pending);
    advance(&p, &now, 100, 66);
    assert(p.pending == 45 && p.last_window_samples == 30);

    /* Continuous pressure eventually reduces presentation only one step. */
    sg_reset(&p, 60); now = 0; sg_cycle(&p, now, 66);
    for (unsigned i = 0; i < 40 && !p.pending; ++i) advance(&p, &now, 100, 66);
    assert(p.pending == 45 && p.active == 60); sg_commit(&p);
    assert(p.active == 45 && !p.pending);
    for (unsigned i = 0; i < 110 && !p.pending; ++i) advance(&p, &now, i % 15 == 0 ? 100 : 66, 66);
    assert(p.pending == 60); sg_commit(&p);
    assert(p.active == 60 && p.trial_base == 45);
    for (unsigned i = 0; i < 40; ++i) advance(&p, &now, i == 5 || i == 12 ? 100 : 66, 66);
    assert(p.active == 60 && !p.pending && !p.trial_base);

    /* A genuinely overloaded recovery trial rolls back, with bounded retry. */
    sg_reset(&p, 60); p.pending = 45; sg_commit(&p); p.pending = 60; sg_commit(&p);
    now = 0; sg_cycle(&p, now, 66);
    for (unsigned i = 0; i < 30 && !p.pending; ++i) advance(&p, &now, 100, 66);
    assert(p.pending == 45); sg_commit(&p);
    assert(p.active == 45 && p.failures == 1 && p.retry_ms == 4000);

    /* Sustained load can reach, but never drop below, the stock floor. */
    for (unsigned i = 0; i < 50 && !p.pending; ++i) advance(&p, &now, 100, 66);
    assert(p.pending == 30); sg_commit(&p);
    for (unsigned i = 0; i < 100; ++i) advance(&p, &now, 100, 66);
    assert(p.active == 30 && !p.pending);

    /* A slower native network budget is not itself an overload. */
    sg_reset(&p, 60); now = 0; sg_cycle(&p, now, 132);
    for (unsigned i = 0; i < 60; ++i) advance(&p, &now, 132, 132);
    assert(p.active == 60 && !p.pending);

    /* Long pauses and timer wrap do not manufacture overload or recovery. */
    sg_reset(&p, 60); now = 0xfffffff0u; sg_cycle(&p, now, 66);
    advance(&p, &now, 66, 66);
    advance(&p, &now, 1000, 66);
    assert(!p.pending && !p.window_ms && p.active == 60);
    puts("PASS stall guard transient spikes, sustained load, recovery, pauses and timer wrap");
    return 0;
}
