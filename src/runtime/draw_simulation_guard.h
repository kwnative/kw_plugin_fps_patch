/* SPDX-FileCopyrightText: 2026 N.Leiten
 * SPDX-License-Identifier: LicenseRef-KW-Game-Plugin */
#ifndef KW_FPS_DRAW_SIMULATION_GUARD_H
#define KW_FPS_DRAW_SIMULATION_GUARD_H
#include <stdint.h>
#include <string.h>

/* Research-only guard for optional presentation work. It observes simulation
 * progress, never changes it, and makes no decision until a sustained window
 * of at least 30 logic frames and two seconds. */
struct fps_draw_simulation_guard {
    uint32_t last_frame, last_ms, elapsed_ms, cycles, bad_cycles;
    unsigned initialized, blocked, level;
};
static inline void fps_draw_simulation_guard_reset(struct fps_draw_simulation_guard *s)
{
    if (s) memset(s, 0, sizeof(*s));
}
static inline int fps_draw_simulation_guard_sample(struct fps_draw_simulation_guard *s, uint32_t frame,
                                                    uint32_t now, uint32_t expected_ms, uint32_t tolerance_percent,
                                                    unsigned max_level)
{
    if (!s || expected_ms < 40u || expected_ms > 200u || tolerance_percent < 100u || tolerance_percent > 150u ||
        !max_level || max_level > 8u || s->level > max_level) {
        fps_draw_simulation_guard_reset(s);
        return 0;
    }
    if (!s->initialized) {
        s->initialized = 1; s->last_frame = frame; s->last_ms = now;
        return 1;
    }
    uint32_t delta = frame - s->last_frame;
    if (!delta) return !s->blocked;
    uint32_t elapsed = now - s->last_ms;
    s->last_frame = frame; s->last_ms = now;
    if (delta > 8u || elapsed >= 500u) {
        s->elapsed_ms = s->cycles = s->bad_cycles = 0;
        return !s->blocked;
    }
    uint64_t expected = (uint64_t)expected_ms * delta;
    if ((uint64_t)elapsed * 100u > expected * tolerance_percent + 200u * delta) s->bad_cycles += delta;
    s->elapsed_ms += elapsed;
    s->cycles += delta;
    if (s->elapsed_ms >= 2000u && s->cycles >= 30u) {
        unsigned overloaded = s->bad_cycles >= 3u && s->bad_cycles >= (s->cycles + 1u) / 2u;
        if (overloaded && s->level < max_level) ++s->level;
        else if (!overloaded && s->level) --s->level;
        s->blocked = s->level == max_level;
        s->elapsed_ms = s->cycles = s->bad_cycles = 0;
    }
    return !s->blocked;
}
#endif
