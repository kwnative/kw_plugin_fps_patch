/* SPDX-FileCopyrightText: 2026 N.Leiten
 * SPDX-License-Identifier: LicenseRef-KW-Game-Plugin */
#ifndef KW_FPS_DRAW_INTERPOLATION_H
#define KW_FPS_DRAW_INTERPOLATION_H
#include <stdint.h>
#include <string.h>

/* Plans describe native, engine-owned data without writing to it. The caller
 * must supply a live Drawable valid for the native getter's normal lifetime. */
enum fps_draw_position_kind { FPS_POSITION_DIRECT, FPS_POSITION_CACHED, FPS_POSITION_SPLINE, FPS_POSITION_UNREADY };
struct fps_draw_position_plan {
    enum fps_draw_position_kind kind;
    const void *fallback, *control[4];
    uint32_t dirty, cache_mismatch;
};
struct fps_draw_matrix_plan {
    const void *fallback, *previous, *current;
    uint32_t interpolate, dirty;
};

#if defined(_WIN32) && defined(__i386__)
#define FPS_DRAW_STDCALL __attribute__((stdcall))
#define FPS_DRAW_CDECL __attribute__((cdecl))
#else
#define FPS_DRAW_STDCALL
#define FPS_DRAW_CDECL
#endif
typedef void *(FPS_DRAW_STDCALL *fps_draw_spline_fn)(void *, const void *, const void *, const void *, const void *, float);
typedef void (FPS_DRAW_CDECL *fps_draw_matrix_blend_fn)(const void *, const void *, float, void *);

/* Presentation-only interpolation for a fixed native 30-Hz render cadence.
 * Keeping the delay tied to the requested ceiling avoids phase jumps when a
 * budget guard temporarily omits extra frames. No future state is invented. */
static inline int fps_draw_delayed_alpha(float native_alpha, uint32_t target_fps, uint32_t numerator,
                                         uint32_t denominator, float *out)
{
    if (!out || !(native_alpha >= 0.0f && native_alpha <= 1.0f) || !denominator || numerator >= denominator ||
        target_fps < 45u || target_fps > 150u) return 0;
    uint32_t max_slots = (target_fps - 30u + 29u) / 30u;
    float delay = 0.5f * (float)max_slots / (float)(max_slots + 1u);
    float alpha = native_alpha - delay + 0.5f * (float)numerator / (float)denominator;
    if (!(alpha >= 0.0f && alpha <= 1.0f)) return 0;
    *out = alpha;
    return 1;
}

/* The native functions receive scratch output, never a pointer into the
 * engine cache. Scratch must remain alive until the enclosing draw returns. */
static inline const void *fps_draw_interpolate_position(const struct fps_draw_position_plan *plan, float alpha,
                                                         float scratch[3], fps_draw_spline_fn spline)
{
    if (!plan) return NULL;
    if (plan->kind != FPS_POSITION_SPLINE || !scratch || !spline || !(alpha >= 0.0f && alpha <= 1.0f))
        return plan->fallback;
    (void)spline(scratch, plan->control[0], plan->control[1], plan->control[2], plan->control[3], alpha);
    return scratch;
}

static inline const void *fps_draw_interpolate_matrix(const struct fps_draw_matrix_plan *plan, float alpha,
                                                       const float position[3], float scratch[12],
                                                       fps_draw_matrix_blend_fn blend)
{
    if (!plan) return NULL;
    if (!plan->interpolate || !scratch || !blend || !position || !(alpha >= 0.0f && alpha <= 1.0f))
        return plan->fallback;
    blend(plan->previous, plan->current, alpha, scratch);
    scratch[3] = position[0]; scratch[7] = position[1]; scratch[11] = position[2];
    return scratch;
}

static inline uint32_t fps_draw_read_u32(const unsigned char *p)
{
    uint32_t value;
    memcpy(&value, p, sizeof(value));
    return value;
}

static inline int fps_draw_position_plan(const void *object, int frame_valid, uint32_t frame,
                                         struct fps_draw_position_plan *out)
{
    if (!object || !out) return 0;
    const unsigned char *p = object;
    memset(out, 0, sizeof(*out));
    if (!fps_draw_read_u32(p + 0x140u)) {
        out->kind = FPS_POSITION_DIRECT; out->fallback = p + 0x38u; return 1;
    }
    out->fallback = p + 0x124u;
    if (!frame_valid) { out->kind = FPS_POSITION_UNREADY; return 1; }
    out->dirty = (p[0x144u] & 0x80u) == 0;
    out->cache_mismatch = fps_draw_read_u32(p + 0x130u) != frame;
    if (out->cache_mismatch && out->dirty) { out->kind = FPS_POSITION_UNREADY; return 1; }
    uint32_t last = fps_draw_read_u32(p + 0x138u);
    if ((p[0x146u] & 0x08u) || last == UINT32_MAX || frame - last >= 6u) {
        out->kind = FPS_POSITION_CACHED; return 1;
    }
    out->kind = FPS_POSITION_SPLINE;
    out->control[0] = p + 0xc4u; out->control[1] = p + 0xd0u;
    out->control[2] = p + 0xdcu; out->control[3] = p + 0xe8u;
    return 1;
}

static inline int fps_draw_matrix_plan(const void *object, uint32_t logic_frame, struct fps_draw_matrix_plan *out)
{
    if (!object || !out) return 0;
    const unsigned char *p = object;
    memset(out, 0, sizeof(*out));
    if (!fps_draw_read_u32(p + 0x140u)) { out->fallback = p + 8u; return 1; }
    out->fallback = p + 0xf4u;
    out->dirty = (p[0x144u] & 0x80u) == 0;
    if (out->dirty || fps_draw_read_u32(p + 0x47cu) < logic_frame - 2u) return 1;
    out->previous = p + 0x64u; out->current = p + 0x94u; out->interpolate = 1;
    return 1;
}
#endif
