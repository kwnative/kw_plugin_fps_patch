/* SPDX-FileCopyrightText: 2026 N.Leiten
 * SPDX-License-Identifier: LicenseRef-KW-Game-Plugin */
#ifndef KW_FPS_DRAW_NATIVE_SCHEDULER_H
#define KW_FPS_DRAW_NATIVE_SCHEDULER_H
#include "draw_budget.h"

typedef uint32_t (*fps_draw_now_fn)(void *);
typedef void (*fps_draw_wait_fn)(void *, uint32_t);
enum fps_draw_wait_result { FPS_DRAW_READY, FPS_DRAW_NO_SLOT, FPS_DRAW_BAD_TIMING, FPS_DRAW_LATE, FPS_DRAW_OVER_BUDGET };
struct fps_draw_native_scheduler {
    struct fps_draw_cadence cadence;
    uint64_t frequency;
};

int fps_draw_scheduler_init(struct fps_draw_native_scheduler *scheduler, uint32_t target, uint64_t frequency);
int fps_draw_scheduler_interval(struct fps_draw_native_scheduler *scheduler, struct fps_draw_interval *interval,
                                int limiter_enabled, uint32_t client_fps, uint32_t logic_fps, float scale, float logic_ms);
enum fps_draw_wait_result fps_draw_scheduler_wait(struct fps_draw_native_scheduler *scheduler, struct fps_draw_interval *interval,
                                                  uint32_t previous_ms, uint64_t estimate_ticks, uint32_t reserve_ms,
                                                  fps_draw_now_fn now, fps_draw_wait_fn wait, void *context);
#endif
