/* SPDX-FileCopyrightText: 2026 N.Leiten
 * SPDX-License-Identifier: LicenseRef-KW-Game-Plugin */
#ifndef KW_FPS_DRAW_NATIVE_RUNTIME_H
#define KW_FPS_DRAW_NATIVE_RUNTIME_H
#include "draw_native_bridge.h"

/* The caller authorizes the existing draw-slot target and mode mask. */
void fps_draw_runtime_select_default(BOOL stall_guard, BOOL diagnostics);
uint32_t fps_draw_runtime_prepare(const struct kwf_context *context, const GameLayout *game, uint32_t target_fps,
                                   uint32_t mode_mask, uint32_t accepted_draw_target);
uint32_t fps_draw_runtime_activate(void);
#endif
