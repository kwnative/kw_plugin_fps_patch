/* SPDX-FileCopyrightText: 2026 N.Leiten
 * SPDX-License-Identifier: LicenseRef-KW-Game-Plugin */
#ifndef KW_FPS_DRAW_BUDGET_H
#define KW_FPS_DRAW_BUDGET_H
#include <stdint.h>
#include <string.h>

/* Pure scheduling prototype: it never calls engine code or changes its clock.
 * Times are monotonic ticks from one clock; a pass is at most one second.
 * An extra draw is issued at most once per slot and is skipped if its
 * estimated duration plus reserve does not fit before the next update.
 * Unexpected draw stalls can still exceed that deadline. */
struct fps_draw_budget {
    uint64_t start, end, frequency;
    uint32_t rate, next_slot;
    unsigned valid;
};

struct fps_draw_estimator {
    uint64_t ticks;
    unsigned valid;
};

/* Distribute optional draws across native 30 Hz intervals. Keep this state
 * across intervals: resetting it each frame rounds 45/75 FPS up to 60/90.
 * A missed draw is deliberately not carried forward into a later interval. */
struct fps_draw_cadence {
    uint32_t target, remainder;
};

static inline int fps_draw_cadence_reset(struct fps_draw_cadence *s, uint32_t target)
{
    if (!s) return 0;
    s->target = 0;
    s->remainder = 0;
    if (target < 45u || target > 150u) return 0;
    s->target = target;
    return 1;
}

/* Divide this native interval evenly between its normal draw and extra draws.
 * A perfectly uniform 45/75 FPS grid cannot coexist with every 30 Hz native
 * draw; alternating intervals therefore have different presentation gaps.
 * The caller must still enforce its time budget and may discard any slot. */
static inline unsigned fps_draw_cadence_next(struct fps_draw_cadence *s)
{
    unsigned extra;
    if (!s || !s->target) return 0;
    s->remainder += s->target - 30u;
    extra = s->remainder / 30u;
    s->remainder %= 30u;
    return extra;
}

/* A caller opens exactly one interval per normal renderer pass. The scheduler
 * does not sleep, call into the game, or retry an expired optional draw. */
struct fps_draw_interval {
    uint64_t start, end, last_now;
    unsigned slots, next, valid;
};

static inline int fps_draw_interval_begin(struct fps_draw_interval *s, struct fps_draw_cadence *cadence,
                                         uint64_t start, uint64_t end, uint64_t frequency)
{
    if (!s) return 0;
    memset(s, 0, sizeof(*s));
    if (!cadence || !cadence->target || !frequency || frequency > 1000000000ull ||
        end <= start || end - start > frequency) return 0;
    /* Enough clock ticks must exist for every possible optional position. */
    uint32_t max_slots = (cadence->target - 30u + 29u) / 30u;
    if (end - start < (uint64_t)max_slots + 1u) return 0;
    s->start = start;
    s->end = end;
    s->last_now = start;
    s->slots = fps_draw_cadence_next(cadence);
    s->valid = 1;
    return 1;
}

/* Returns the next due instant even when it is already late. Call take() to
 * discard expired slots; this function never advances scheduler state. */
static inline int fps_draw_interval_due(const struct fps_draw_interval *s, uint64_t *due)
{
    if (!s || !s->valid || !due || s->next >= s->slots) return 0;
    uint64_t duration = s->end - s->start;
    *due = s->start + (duration * (s->next + 1u) + s->slots) / (s->slots + 1u);
    return 1;
}

static inline int fps_draw_interval_take(struct fps_draw_interval *s, uint64_t now, uint64_t estimate, uint64_t reserve)
{
    if (!s || !s->valid || now < s->last_now) {
        if (s) s->valid = 0;
        return 0;
    }
    s->last_now = now;
    if (now >= s->end || !estimate) return 0;
    while (s->next < s->slots) {
        uint64_t duration = s->end - s->start;
        uint64_t due = s->start + (duration * (s->next + 1u) + s->slots) / (s->slots + 1u);
        uint64_t next_due = s->next + 1u < s->slots
                                ? s->start + (duration * (s->next + 2u) + s->slots) / (s->slots + 1u)
                                : s->end;
        if (now < due) return 0;
        ++s->next;
        if (now >= next_due) continue;
        if (estimate > s->end - now || reserve > s->end - now - estimate) return 0;
        return 1;
    }
    return 0;
}

/* Rise immediately on expensive draws; decay conservatively as a scene gets
 * cheaper. Measurements are elapsed time, including any driver waits. */
static inline void fps_draw_estimator_sample(struct fps_draw_estimator *s, uint64_t elapsed)
{
    if (!s || !elapsed) return;
    if (!s->valid || elapsed >= s->ticks) s->ticks = elapsed;
    else {
        uint64_t difference = s->ticks - elapsed;
        s->ticks -= difference / 4u + (difference % 4u != 0);
    }
    s->valid = 1;
}

static inline int fps_draw_budget_begin(struct fps_draw_budget *s, uint64_t start, uint64_t end,
                                        uint64_t frequency, uint32_t rate)
{
    if (!s) return 0;
    memset(s, 0, sizeof(*s));
    if (frequency < rate || frequency > 1000000000ull || end <= start || end - start > frequency ||
        rate < 30 || rate > 240) return 0;
    s->start = start; s->end = end; s->frequency = frequency;
    s->rate = rate; s->next_slot = 1; s->valid = 1;
    return 1;
}

/* 1 = draw once now, 0 = wait/no more draws. No sleeping is performed. */
static inline int fps_draw_budget_take(struct fps_draw_budget *s, uint64_t now, uint64_t estimate, uint64_t reserve)
{
    if (!s || !s->valid || !estimate || now < s->start || now >= s->end) return 0;
    if (estimate > s->end - now || reserve > s->end - now - estimate) return 0;
    while (s->next_slot <= s->rate) {
        uint64_t offset = ((uint64_t)s->next_slot * s->frequency + s->rate - 1u) / s->rate;
        if (offset >= s->end - s->start) return 0;
        uint64_t due = s->start + offset;
        if (now < due) return 0;
        ++s->next_slot;
        /* Never bunch up missed slots after a delay. */
        if (now - due >= (s->frequency + s->rate - 1u) / s->rate) continue;
        if (s->next_slot <= s->rate) {
            uint64_t next = ((uint64_t)s->next_slot * s->frequency + s->rate - 1u) / s->rate;
            if (next < s->end - s->start && now - s->start >= next) continue;
        }
        return 1;
    }
    return 0;
}
#endif
