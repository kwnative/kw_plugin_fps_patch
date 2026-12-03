/* SPDX-FileCopyrightText: 2026 N.Leiten
 * SPDX-License-Identifier: LicenseRef-KW-Game-Plugin */
#ifndef KW_FPS_DRAW_NATIVE_PLAN_H
#define KW_FPS_DRAW_NATIVE_PLAN_H
#include "draw_only_layout.h"
#include "draw_hook_transaction.h"

/* All entrypoints are compiled plugin functions. The caller must decide
 * whether an existing draw-slot target is trusted before passing its exact
 * current value. The phase hook is installed last. */
struct fps_draw_native_targets {
    uintptr_t particle, tracks, camera, draw, clock, position, matrix, phase;
};
enum { FPS_DRAW_NATIVE_HOOKS = 8, FPS_DRAW_NATIVE_TILT_HOOKS = 9, FPS_DRAW_NATIVE_MAX_HOOKS = 11, FPS_DRAW_NATIVE_MAX_BYTES = 14 };
struct fps_draw_native_plan {
    struct fps_draw_hook_edit edits[FPS_DRAW_NATIVE_MAX_HOOKS];
    unsigned char before[FPS_DRAW_NATIVE_MAX_HOOKS][FPS_DRAW_NATIVE_MAX_BYTES];
    unsigned char after[FPS_DRAW_NATIVE_MAX_HOOKS][FPS_DRAW_NATIVE_MAX_BYTES];
    unsigned count;
};

/* Reserve the native getter prelude and, on protected executables, its
 * indirect branch slot. Discovery must already have validated the bytes. */
static inline uint32_t fps_draw_native_reserve_matrix_entry(const struct kwf_context *context, u32 entry_rva)
{
    if (!context || !context->host || !context->host->reserve || !context->game_image ||
        context->game_image > UINTPTR_MAX - context->game_image_size ||
        entry_rva > context->game_image_size || context->game_image_size - entry_rva < 31u ||
        context->game_image > UINTPTR_MAX - entry_rva) return KWF_ERROR;
    const u8 *entry = (const u8 *)(context->game_image + entry_rva);
    if (memcmp(entry, "\x56\x8b\xf1", 3u)) return KWF_CONFLICT;
    uintptr_t slot = 0;
    if (entry[3] == 0xffu && entry[4] == 0x25u) {
        uint32_t slot32;
        memcpy(&slot32, entry + 5u, sizeof(slot32));
        slot = slot32;
        if (slot < context->game_image || slot - context->game_image > context->game_image_size ||
            context->game_image_size - (slot - context->game_image) < 4u ||
            (slot < (uintptr_t)entry + 31u && (uintptr_t)entry < slot + 4u)) return KWF_CONFLICT;
    }
    const struct fps_draw_hook_edit guards[] = {
        {(uintptr_t)entry, entry, entry, 31u}, {slot, (const void *)slot, (const void *)slot, 4u}
    };
    return fps_draw_hooks_reserve(context, guards, slot ? 2u : 1u);
}

static inline uint32_t fps_draw_native_plan_prepare(struct fps_draw_native_plan *plan, const struct kwf_context *context,
                                                     const GameLayout *game, const struct fps_draw_only_layout *layout,
                                                     const struct fps_draw_native_targets *targets, uint32_t expected_draw_slot)
{
    if (!plan) return KWF_ERROR;
    memset(plan, 0, sizeof(*plan));
    if (!context || !context->host || !context->host->reserve || !context->host->write || !context->host->restore ||
        !game || !game->module || !layout || !targets ||
        (uintptr_t)game->module != context->game_image || game->pe_size_of_image != context->game_image_size ||
        context->game_image > UINT32_MAX - game->pe_size_of_image)
        return KWF_ERROR;
    struct fps_draw_only_layout verified;
    if (!fps_draw_only_resolve(game, &verified) || memcmp(layout, &verified, sizeof(verified))) return KWF_CONFLICT;
    const u32 rvas[FPS_DRAW_NATIVE_HOOKS] = {layout->particle_call, layout->terrain_tracks_call, layout->camera_call,
        layout->display_draw_slot, layout->clock_advance, layout->position_entry, layout->matrix_cache, layout->phase};
    const u32 sizes[FPS_DRAW_NATIVE_HOOKS] = {5u, 5u, 5u, 4u, 14u, 6u, 6u, 9u};
    const uintptr_t destinations[FPS_DRAW_NATIVE_HOOKS] = {targets->particle, targets->tracks, targets->camera,
        targets->draw, targets->clock, targets->position, targets->matrix, targets->phase};
    for (unsigned i = 0; i < FPS_DRAW_NATIVE_HOOKS; ++i) {
        u32 rva = rvas[i], size = sizes[i];
        if (!rva || rva > game->pe_size_of_image || size > game->pe_size_of_image - rva ||
            !destinations[i] || destinations[i] > UINT32_MAX) return KWF_ERROR;
        uintptr_t address = context->game_image + rva;
        for (unsigned j = 0; j < i; ++j) {
            const struct fps_draw_hook_edit *other = &plan->edits[j];
            if (address < other->address + other->size && other->address < address + size) return KWF_CONFLICT;
        }
        memcpy(plan->before[i], (const void *)address, size);
        if (i == 3u) {
            uint32_t current, replacement = (uint32_t)destinations[i];
            memcpy(&current, plan->before[i], sizeof(current));
            if (!expected_draw_slot || current != expected_draw_slot) return KWF_CONFLICT;
            memcpy(plan->after[i], &replacement, sizeof(replacement));
        } else if (!fps_draw_hook_encode_branch(plan->after[i], size, address, destinations[i], i < 3u)) {
            return KWF_ERROR;
        }
        plan->edits[i] = (struct fps_draw_hook_edit){address, plan->before[i], plan->after[i], size};
    }
    /* Discovery must have been called on this live image before preparation.
     * Recheck the sites' native instruction prefixes before reservations. */
    if (plan->before[0][0] != 0xe8 || plan->before[1][0] != 0xe8 || plan->before[2][0] != 0xe8 ||
        plan->before[4][0] != 0xa1 || memcmp(plan->before[5], "\x56\x57\x8b\xf1\x33\xff", 6) ||
        memcmp(plan->before[6], "\x39\x9e\x34\x01\x00\x00", 6) ||
        memcmp(plan->before[7], "\xff\x45\x40\x8b\x0d", 5)) return KWF_CONFLICT;
    uint32_t reservation = fps_draw_hooks_reserve(context, plan->edits, FPS_DRAW_NATIVE_HOOKS);
    if (reservation != KWF_OK) return reservation;
    plan->count = FPS_DRAW_NATIVE_HOOKS;
    return KWF_OK;
}

/* Add the experimental tilt call before the phase hook, which remains the
 * last mutation. The caller already verified the call and original target. */
static inline uint32_t fps_draw_native_plan_add_tilt(struct fps_draw_native_plan *plan, const struct kwf_context *context,
                                                      u32 call_rva, uintptr_t destination)
{
    if (!plan || plan->count != FPS_DRAW_NATIVE_HOOKS || !context || !context->host || !context->host->reserve ||
        call_rva > context->game_image_size || context->game_image_size - call_rva < 5u ||
        context->game_image > UINTPTR_MAX - call_rva) return KWF_ERROR;
    uintptr_t address = context->game_image + call_rva;
    for (unsigned i = 0; i < plan->count; ++i)
        if (address < plan->edits[i].address + plan->edits[i].size && plan->edits[i].address < address + 5u)
            return KWF_CONFLICT;
    memcpy(plan->before[8], (const void *)address, 5u);
    if (plan->before[8][0] != 0xe8 || !fps_draw_hook_encode_branch(plan->after[8], 5u, address, destination, 1))
        return KWF_CONFLICT;
    const struct fps_draw_hook_edit edit = {address, plan->before[8], plan->after[8], 5u};
    uint32_t result = fps_draw_hooks_reserve(context, &edit, 1u);
    if (result != KWF_OK) return result;
    plan->edits[8] = plan->edits[7];
    plan->edits[7] = (struct fps_draw_hook_edit){address, plan->before[8], plan->after[8], 5u};
    plan->count = FPS_DRAW_NATIVE_TILT_HOOKS;
    return KWF_OK;
}

static inline uint32_t fps_draw_native_plan_add_camera(struct fps_draw_native_plan *plan, const struct kwf_context *context,
                                                        const struct fps_draw_camera_layout *camera,
                                                        uintptr_t scroll_wrapper, uintptr_t zoom_wrapper)
{
    if (!plan || plan->count != FPS_DRAW_NATIVE_TILT_HOOKS || !context || !context->host || !context->host->reserve || !context->game_image ||
        !camera || !scroll_wrapper || scroll_wrapper > UINT32_MAX || !zoom_wrapper ||
        camera->scroll_slot > context->game_image_size || context->game_image_size - camera->scroll_slot < 4u ||
        camera->zoom_site > context->game_image_size || context->game_image_size - camera->zoom_site < 14u ||
        context->game_image > UINT32_MAX - context->game_image_size ||
        camera->scroll_target > context->game_image_size || context->game_image_size - camera->scroll_target < 13u ||
        camera->zoom_pitch > context->game_image_size || context->game_image_size - camera->zoom_pitch < 16u ||
        camera->camera_rebuild > context->game_image_size || context->game_image_size - camera->camera_rebuild < 11u)
        return KWF_ERROR;
    uintptr_t slot = context->game_image + camera->scroll_slot, zoom = context->game_image + camera->zoom_site;
    if (slot < zoom + 14u && zoom < slot + 4u) return KWF_CONFLICT;
    for (unsigned i = 0; i < plan->count; ++i) {
        const struct fps_draw_hook_edit *e = &plan->edits[i];
        if ((slot < e->address + e->size && e->address < slot + 4u) ||
            (zoom < e->address + e->size && e->address < zoom + 14u)) return KWF_CONFLICT;
    }
    uint32_t expected = (uint32_t)(context->game_image + camera->scroll_target), replacement = (uint32_t)scroll_wrapper;
    memcpy(plan->before[9], (const void *)slot, 4u);
    memcpy(plan->before[10], (const void *)zoom, 14u);
    if (memcmp(plan->before[9], &expected, 4u) ||
        memcmp(plan->before[10], "\xf3\x0f\x5c\x55\xf4\x8b\x06\x8b\xce\xf3\x0f\x11\x53\x90", 14u) ||
        memcmp((const void *)(context->game_image + camera->scroll_target), "\x55\x8b\xec\xa1", 4u) ||
        memcmp((const void *)(context->game_image + camera->zoom_pitch), "\x55\x8b\xec\xa1", 4u) ||
        memcmp((const void *)(context->game_image + camera->camera_rebuild),
               "\x55\x8b\xec\x83\xec\x3c\x53\x8b\xd9\x6a\x01", 11u) ||
        !fps_draw_hook_encode_branch(plan->after[10], 14u, zoom, zoom_wrapper, 0)) return KWF_CONFLICT;
    memcpy(plan->after[9], &replacement, 4u);
    struct fps_draw_hook_edit camera_edits[5] = {
        {slot, plan->before[9], plan->after[9], 4u}, {zoom, plan->before[10], plan->after[10], 14u}
    };
    /* These native functions are called directly by the bridge. Their entry
     * bytes must stay stable throughout activation and execution. */
    const u32 sites[] = {camera->scroll_target, camera->zoom_pitch, camera->camera_rebuild};
    const u32 sizes[] = {13u, 16u, 11u};
    for (unsigned i = 0; i < 3u; ++i) {
        uintptr_t address = context->game_image + sites[i];
        if ((address < slot + 4u && slot < address + sizes[i]) ||
            (address < zoom + 14u && zoom < address + sizes[i])) return KWF_CONFLICT;
        for (unsigned j = 0; j < plan->count; ++j) {
            const struct fps_draw_hook_edit *e = &plan->edits[j];
            if (address < e->address + e->size && e->address < address + sizes[i]) return KWF_CONFLICT;
        }
        for (unsigned j = 0; j < i; ++j) {
            uintptr_t other = context->game_image + sites[j];
            if (address < other + sizes[j] && other < address + sizes[i]) return KWF_CONFLICT;
        }
        camera_edits[2u + i] = (struct fps_draw_hook_edit){address, (const void *)address, (const void *)address, sizes[i]};
    }
    uint32_t reservation = fps_draw_hooks_reserve(context, camera_edits, 5u);
    if (reservation != KWF_OK) return reservation;
    plan->edits[10] = plan->edits[8];
    plan->edits[8] = (struct fps_draw_hook_edit){slot, plan->before[9], plan->after[9], 4u};
    plan->edits[9] = (struct fps_draw_hook_edit){zoom, plan->before[10], plan->after[10], 14u};
    plan->count = FPS_DRAW_NATIVE_MAX_HOOKS;
    return KWF_OK;
}

static inline uint32_t fps_draw_native_plan_activate(struct fps_draw_native_plan *plan, const struct kwf_context *context)
{
    if (!plan || plan->count < FPS_DRAW_NATIVE_HOOKS || plan->count > FPS_DRAW_NATIVE_MAX_HOOKS) return KWF_ERROR;
    return fps_draw_hooks_apply(context, plan->edits, plan->count);
}
#endif
