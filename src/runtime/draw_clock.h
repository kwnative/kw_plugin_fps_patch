/* SPDX-FileCopyrightText: 2026 N.Leiten
 * SPDX-License-Identifier: LicenseRef-KW-Game-Plugin */
#ifndef KW_FPS_DRAW_CLOCK_H
#define KW_FPS_DRAW_CLOCK_H
#include <stdint.h>

/* Experimental visual clock accounting. Optional draws may borrow a fraction
 * of a native frame step; later ordinary draws repay that advance. The
 * accumulator intentionally uses unsigned 32-bit arithmetic like the native
 * clock. The caller must keep this state scoped to one renderer/session. */
struct fps_draw_clock { uint32_t debt; };

/* numerator/denominator identifies the desired position within one native
 * interval. Repeated or out-of-order requests never move the clock backward.
 * Widen before multiplying; the engine accumulator itself still wraps at 32
 * bits. Invalid fractions cannot borrow time. */
static inline uint32_t fps_draw_clock_borrow(struct fps_draw_clock *clock, uint32_t step,
                                             uint32_t numerator, uint32_t denominator)
{
    uint32_t target;
    if (!clock || !step || !denominator || !numerator || numerator >= denominator) return 0;
    target = (uint32_t)(((uint64_t)step * numerator) / denominator);
    if (target <= clock->debt) return 0;
    target -= clock->debt;
    clock->debt += target;
    return target;
}

static inline uint32_t fps_draw_clock_advance(struct fps_draw_clock *clock, uint32_t step,
                                              uint32_t native_frames, int extra)
{
    uint32_t native = step * native_frames;
    if (!clock) return native;
    if (extra) return fps_draw_clock_borrow(clock, step, 1, 2);
    uint32_t payment = native < clock->debt ? native : clock->debt;
    clock->debt -= payment;
    return native - payment;
}
#endif
