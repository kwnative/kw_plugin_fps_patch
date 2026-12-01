/* SPDX-FileCopyrightText: 2026 N.Leiten
 * SPDX-License-Identifier: LicenseRef-KW-Game-Plugin */
#include "../src/runtime/draw_interpolation.h"
#include "../src/runtime/draw_budget.h"
#include <assert.h>
#include <stdio.h>

static void put32(unsigned char *p, uint32_t value) { memcpy(p, &value, sizeof(value)); }
static void *FPS_DRAW_STDCALL fake_spline(void *out, const void *a, const void *b, const void *c, const void *d, float alpha)
{
    (void)a; (void)b; (void)c; (void)d;
    float *result = out;
    result[0] = alpha; result[1] = alpha * 2.0f; result[2] = alpha * 3.0f;
    return out;
}
static void FPS_DRAW_CDECL fake_blend(const void *previous, const void *current, float alpha, void *out)
{
    (void)previous; (void)current;
    float *result = out;
    for (unsigned i = 0; i < 12; ++i) result[i] = alpha;
}
int main(void)
{
    float alpha;
    assert(fps_draw_delayed_alpha(0.5f, 60, 0, 1, &alpha) && alpha == 0.25f);
    assert(fps_draw_delayed_alpha(0.5f, 60, 1, 2, &alpha) && alpha == 0.5f);
    assert(fps_draw_delayed_alpha(1.0f, 45, 0, 1, &alpha) && alpha == 0.75f);
    assert(fps_draw_delayed_alpha(1.0f, 60, 1, 2, &alpha) && alpha == 1.0f);
    assert(fps_draw_delayed_alpha(0.5f, 75, 1, 3, &alpha) && alpha > 0.3333f && alpha < 0.3334f);
    assert(fps_draw_delayed_alpha(1.0f, 90, 2, 3, &alpha) && alpha > 0.9999f && alpha <= 1.0f);
    assert(fps_draw_delayed_alpha(0.5f, 150, 0, 1, &alpha) && alpha > 0.0999f && alpha < 0.1001f);
    assert(fps_draw_delayed_alpha(1.0f, 150, 4, 5, &alpha) && alpha > 0.9999f && alpha <= 1.0f);
    assert(fps_draw_delayed_alpha(1.0f, 144, 4, 5, &alpha) && alpha > 0.9999f && alpha <= 1.0f);
    assert(!fps_draw_delayed_alpha(0.5f, 151, 0, 1, &alpha));
    assert(!fps_draw_delayed_alpha(0.0f, 90, 0, 1, &alpha));
    assert(!fps_draw_delayed_alpha(0.5f, 30, 0, 1, &alpha));
    assert(!fps_draw_delayed_alpha(0.5f, 60, 1, 1, &alpha));
    assert(!fps_draw_delayed_alpha(0.5f, 60, 0, 0, &alpha));
    assert(!fps_draw_delayed_alpha(0.5f, 60, 0, 1, NULL));
    for (uint32_t rate = 45; rate <= 150; ++rate) {
        struct fps_draw_cadence cadence;
        assert(fps_draw_cadence_reset(&cadence, rate));
        for (unsigned pass = 0; pass < 60; ++pass) {
            unsigned slots = fps_draw_cadence_next(&cadence);
            for (unsigned phase = 1; phase <= 2; ++phase) {
                float native = phase * 0.5f;
                assert(fps_draw_delayed_alpha(native, rate, 0, 1, &alpha));
                for (unsigned slot = 1; slot <= slots; ++slot)
                    assert(fps_draw_delayed_alpha(native, rate, slot, slots + 1u, &alpha));
            }
        }
    }
    unsigned char object[0x480] = {0}, original[sizeof(object)];
    struct fps_draw_position_plan p;
    struct fps_draw_matrix_plan m;
    assert(!fps_draw_position_plan(NULL, 1, 10, &p));
    assert(fps_draw_position_plan(object, 0, 0, &p) && p.kind == FPS_POSITION_DIRECT && p.fallback == object + 0x38);
    assert(fps_draw_matrix_plan(object, 100, &m) && m.fallback == object + 8 && !m.interpolate);
    put32(object + 0x140, 1); put32(object + 0x130, 9); put32(object + 0x138, 9); put32(object + 0x47c, 99);
    assert(fps_draw_position_plan(object, 0, 10, &p) && p.kind == FPS_POSITION_UNREADY);
    assert(fps_draw_position_plan(object, 1, 10, &p) && p.kind == FPS_POSITION_UNREADY && p.dirty && p.cache_mismatch);
    object[0x144] = 0x80; memcpy(original, object, sizeof(object));
    assert(fps_draw_position_plan(object, 1, 10, &p) && p.kind == FPS_POSITION_SPLINE && p.cache_mismatch && !p.dirty);
    assert(p.control[0] == object + 0xc4 && p.control[3] == object + 0xe8);
    assert(fps_draw_matrix_plan(object, 100, &m) && m.interpolate && m.previous == object + 0x64 && m.current == object + 0x94);
    float position[3], matrix[12];
    assert(fps_draw_interpolate_position(&p, 0.25f, position, fake_spline) == position);
    assert(position[0] == 0.25f && position[1] == 0.5f && position[2] == 0.75f);
    assert(fps_draw_interpolate_position(&p, -1.0f, position, fake_spline) == p.fallback);
    assert(fps_draw_interpolate_position(&p, 0.25f, NULL, fake_spline) == p.fallback);
    assert(fps_draw_interpolate_matrix(&m, 0.5f, position, matrix, fake_blend) == matrix);
    assert(matrix[0] == 0.5f && matrix[3] == 0.25f && matrix[7] == 0.5f && matrix[11] == 0.75f);
    assert(fps_draw_interpolate_matrix(&m, 2.0f, position, matrix, fake_blend) == m.fallback);
    assert(!memcmp(original, object, sizeof(object)));
    assert(fps_draw_matrix_plan(object, 102, &m) && !m.interpolate);
    put32(object + 0x47c, 101); assert(fps_draw_matrix_plan(object, 100, &m) && m.interpolate);
    object[0x146] = 8; assert(fps_draw_position_plan(object, 1, 10, &p) && p.kind == FPS_POSITION_CACHED);
    object[0x146] = 0; put32(object + 0x138, UINT32_MAX);
    assert(fps_draw_position_plan(object, 1, 10, &p) && p.kind == FPS_POSITION_CACHED);
    put32(object + 0x138, 4); assert(fps_draw_position_plan(object, 1, 10, &p) && p.kind == FPS_POSITION_CACHED);
    puts("PASS native position and matrix plans preserve engine-owned state");
    return 0;
}
