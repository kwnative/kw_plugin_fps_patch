/* SPDX-FileCopyrightText: 2026 N.Leiten
 * SPDX-License-Identifier: LicenseRef-KW-Game-Plugin */
#ifndef KW_FPS_DRAW_TILT_CACHE_H
#define KW_FPS_DRAW_TILT_CACHE_H
#include <stdint.h>
#include <string.h>

/* Research-only cache. Epochs are scoped to a native draw and its optional
 * extra draws; collisions and missing identities fail closed. */
enum { FPS_DRAW_TILT_CACHE_SIZE = 2048 };
struct fps_draw_tilt_entry {
    uintptr_t object, suspension;
    uint32_t client_frame, epoch;
    float tilt[4];
};
struct fps_draw_tilt_cache {
    struct fps_draw_tilt_entry entries[FPS_DRAW_TILT_CACHE_SIZE];
    uint32_t epoch;
};
static inline void fps_draw_tilt_new_epoch(struct fps_draw_tilt_cache *cache)
{
    if (!cache) return;
    if (++cache->epoch == 0) { memset(cache->entries, 0, sizeof(cache->entries)); cache->epoch = 1; }
}
static inline size_t fps_draw_tilt_index(uintptr_t object)
{
    return (size_t)((object >> 4u) ^ (object >> 15u)) & (FPS_DRAW_TILT_CACHE_SIZE - 1u);
}
static inline void fps_draw_tilt_store(struct fps_draw_tilt_cache *cache, uintptr_t object, uintptr_t suspension,
                                        uint32_t client_frame, const float tilt[4])
{
    if (!cache || !cache->epoch || !object || !suspension || !tilt) return;
    struct fps_draw_tilt_entry *entry = &cache->entries[fps_draw_tilt_index(object)];
    entry->object = object; entry->suspension = suspension; entry->client_frame = client_frame;
    memcpy(entry->tilt, tilt, sizeof(entry->tilt));
    entry->epoch = cache->epoch;
}
static inline int fps_draw_tilt_load(const struct fps_draw_tilt_cache *cache, uintptr_t object, uintptr_t suspension,
                                      uint32_t client_frame, float tilt[4])
{
    if (!cache || !cache->epoch || !object || !suspension || !tilt) return 0;
    const struct fps_draw_tilt_entry *entry = &cache->entries[fps_draw_tilt_index(object)];
    if (entry->epoch != cache->epoch || entry->object != object || entry->suspension != suspension ||
        entry->client_frame != client_frame) return 0;
    memcpy(tilt, entry->tilt, sizeof(entry->tilt));
    return 1;
}
#endif
