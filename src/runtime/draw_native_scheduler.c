/* SPDX-FileCopyrightText: 2026 N.Leiten
 * SPDX-License-Identifier: LicenseRef-KW-Game-Plugin */
#include "draw_native_scheduler.h"

int fps_draw_scheduler_init(struct fps_draw_native_scheduler *scheduler, uint32_t target, uint64_t frequency)
{
    if (!scheduler) return 0;
    memset(scheduler, 0, sizeof(*scheduler));
    if (!frequency || frequency > 1000000000ull || !fps_draw_cadence_reset(&scheduler->cadence, target)) return 0;
    scheduler->frequency = frequency;
    return 1;
}
int fps_draw_scheduler_interval(struct fps_draw_native_scheduler *scheduler, struct fps_draw_interval *interval,
                                int limiter_enabled, uint32_t client_fps, uint32_t logic_fps, float scale, float logic_ms)
{
    if (!scheduler || !interval || !scheduler->frequency || !limiter_enabled || client_fps != 30u || logic_fps != 15u ||
        !(scale >= 0.5f && scale <= 1.0f) || !(logic_ms >= 40.0f && logic_ms <= 100.0f)) return 0;
    uint32_t duration = (uint32_t)(logic_ms / (2.0f * scale));
    if (duration < 25u || duration > 50u) return 0;
    return fps_draw_interval_begin(interval, &scheduler->cadence, 0, duration, 1000u);
}

enum fps_draw_wait_result fps_draw_scheduler_wait(struct fps_draw_native_scheduler *scheduler, struct fps_draw_interval *interval,
                                                  uint32_t previous_ms, uint64_t estimate_ticks, uint32_t reserve_ms,
                                                  fps_draw_now_fn now, fps_draw_wait_fn wait, void *context)
{
    uint64_t due;
    if (!scheduler || !scheduler->frequency || !interval || !now || !wait || reserve_ms > 50u ||
        estimate_ticks > scheduler->frequency) return FPS_DRAW_BAD_TIMING;
    if (!fps_draw_interval_due(interval, &due)) return FPS_DRAW_NO_SLOT;
    uint32_t elapsed = now(context) - previous_ms;
    uint64_t estimate_ms = estimate_ticks ? (estimate_ticks * 1000u + scheduler->frequency - 1u) / scheduler->frequency : 10u;
    unsigned waits = 0;
    for (;;) {
        /* An expired slot must never cause a catch-up draw. A later slot in
         * the same native interval may still fit without delaying the next
         * simulation update. */
        if (elapsed > due + 3u) {
            ++interval->next;
            if (!fps_draw_interval_due(interval, &due)) return FPS_DRAW_LATE;
            continue;
        }
        uint64_t earliest = elapsed > due ? elapsed : due;
        if (earliest >= interval->end || estimate_ms > interval->end - earliest ||
            reserve_ms > interval->end - earliest - estimate_ms) return FPS_DRAW_OVER_BUDGET;
        while (elapsed < due && waits < 32u) {
            wait(context, 1u);
            ++waits;
            elapsed = now(context) - previous_ms;
        }
        if (elapsed < due) return FPS_DRAW_BAD_TIMING;
        if (elapsed > due + 3u) continue;
        if (!fps_draw_interval_take(interval, elapsed, estimate_ms, reserve_ms)) return FPS_DRAW_OVER_BUDGET;
        return FPS_DRAW_READY;
    }
}
