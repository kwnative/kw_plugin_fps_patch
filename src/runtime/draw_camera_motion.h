/* SPDX-FileCopyrightText: 2026 N.Leiten
 * SPDX-License-Identifier: LicenseRef-KW-Game-Plugin */
#ifndef KW_FPS_DRAW_CAMERA_MOTION_H
#define KW_FPS_DRAW_CAMERA_MOTION_H
#include <math.h>
#include <stdint.h>
#include <string.h>

/* Presentation-only pending motion. The caller owns lifecycle and must drain
 * on an interrupted interval or cancel when the view changes. */
struct fps_camera_scroll {
    uintptr_t view;
    float step[2];
    unsigned pending;
};
struct fps_camera_zoom {
    uintptr_t view;
    float step, last;
    unsigned pending;
};

/* Estimate the number of presentation steps actually achieved per native
 * pass. This affects interpolation only; it never changes the FPS scheduler. */
struct fps_camera_cadence {
    unsigned samples[8], count, cursor, sum;
};
static inline void fps_camera_cadence_sample(struct fps_camera_cadence *s, unsigned extra)
{
    if (!s) return;
    if (extra > 4u) extra = 4u;
    if (s->count == 8u) s->sum -= s->samples[s->cursor];
    else ++s->count;
    s->samples[s->cursor] = extra;
    s->sum += extra;
    s->cursor = (s->cursor + 1u) % 8u;
}
static inline unsigned fps_camera_cadence_parts(const struct fps_camera_cadence *s, unsigned requested)
{
    if (!requested || requested > 5u) return 1u;
    if (!s || !s->count) return requested;
    const unsigned observed = 1u + (s->sum + s->count - 1u) / s->count;
    return observed < requested ? observed : requested;
}
static inline int fps_camera_scroll_begin(struct fps_camera_scroll *s, uintptr_t view, const float delta[2],
                                          unsigned parts, int same_pass, float now[2])
{
    if (!s || !view || !delta || !now || !parts || parts > 5u || !isfinite(delta[0]) || !isfinite(delta[1])) return 0;
    float carry[2] = {0, 0};
    if (s->view == view && s->pending && (!same_pass || parts == 1u)) {
        carry[0] = s->step[0] * (float)s->pending;
        carry[1] = s->step[1] * (float)s->pending;
    }
    float step[2] = {delta[0] / (float)parts, delta[1] / (float)parts};
    float first[2] = {carry[0] + step[0], carry[1] + step[1]};
    if (s->view == view && s->pending && same_pass && parts > 1u) {
        for (unsigned i = 0; i < 2; ++i) step[i] += s->step[i] * (float)s->pending / (float)(parts - 1u);
    }
    if (!isfinite(first[0]) || !isfinite(first[1]) || !isfinite(step[0]) || !isfinite(step[1])) {
        memset(s, 0, sizeof(*s)); return 0;
    }
    s->view = view; s->pending = parts - 1u;
    for (unsigned i = 0; i < 2; ++i) { s->step[i] = step[i]; now[i] = first[i]; }
    return 1;
}
static inline int fps_camera_scroll_take(struct fps_camera_scroll *s, uintptr_t view, int drain, float out[2])
{
    if (!s || !out || !view || s->view != view || !s->pending) return 0;
    unsigned count = drain ? s->pending : 1u;
    out[0] = s->step[0] * (float)count; out[1] = s->step[1] * (float)count;
    s->pending -= count;
    return 1;
}
static inline void fps_camera_scroll_cancel(struct fps_camera_scroll *s) { if (s) memset(s, 0, sizeof(*s)); }

/* The caller supplies the exact value read from the live view. A changed
 * value cancels pending motion instead of applying it to a new camera state. */
static inline int fps_camera_zoom_begin(struct fps_camera_zoom *s, uintptr_t view, float current, float delta,
                                        unsigned parts, float *now)
{
    if (!s || !view || !now || !parts || parts > 5u || !isfinite(current) || !isfinite(delta)) return 0;
    if (s->view == view && s->pending && current == s->last) current += s->step * (float)s->pending;
    float step = delta / (float)parts, first = current + step;
    if (!isfinite(first)) { memset(s, 0, sizeof(*s)); return 0; }
    s->view = view; s->step = step; s->pending = parts - 1u;
    s->last = first; *now = s->last;
    return 1;
}
static inline int fps_camera_zoom_take(struct fps_camera_zoom *s, uintptr_t view, float current, int drain, float *out)
{
    if (!s || !out || !view || s->view != view || !s->pending) return 0;
    if (!isfinite(current) || current != s->last) { s->pending = 0; return 0; }
    unsigned count = drain ? s->pending : 1u;
    float next = current + s->step * (float)count;
    if (!isfinite(next)) { s->pending = 0; return 0; }
    s->pending -= count; s->last = next; *out = s->last;
    return 1;
}
static inline void fps_camera_zoom_cancel(struct fps_camera_zoom *s) { if (s) memset(s, 0, sizeof(*s)); }
#endif
