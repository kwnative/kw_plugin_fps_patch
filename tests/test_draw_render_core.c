/* SPDX-FileCopyrightText: 2026 N.Leiten
 * SPDX-License-Identifier: LicenseRef-KW-Game-Plugin */
#include "../src/runtime/draw_render_core.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static struct fps_draw_render_core core;
static void put32(unsigned char *p, uint32_t value) { memcpy(p, &value, sizeof(value)); }
static void *FPS_DRAW_STDCALL spline(void *out, const void *a, const void *b, const void *c, const void *d, float alpha)
{
    (void)a; (void)b; (void)c; (void)d;
    float *v = out; v[0] = alpha; v[1] = alpha * 2.0f; v[2] = alpha * 3.0f;
    return out;
}
static void FPS_DRAW_CDECL blend(const void *a, const void *b, float alpha, void *out)
{
    (void)a; (void)b;
    for (unsigned i = 0; i < 12; ++i) ((float *)out)[i] = alpha;
}
static void FPS_DRAW_CDECL corrupt_blend(const void *a, const void *b, float alpha, void *out)
{
    (void)b; (void)alpha; (void)out;
    put32((unsigned char *)(uintptr_t)a + 0x90u, 0x12345678u);
}
int main(void)
{
    unsigned char object[0x480] = {0}, original[sizeof(object)];
    put32(object + 0x140, 1); put32(object + 0x130, 10); put32(object + 0x138, 9);
    put32(object + 0x47c, 99); object[0x144] = 0x80;
    memcpy(original, object, sizeof(object));
    fps_draw_render_init(&core, spline, blend);
    assert(!fps_draw_render_position(&core, object));
    assert(fps_draw_render_begin(&core, 10, 100, 1, 0.25f));
    assert(!fps_draw_render_begin(&core, 10, 100, 1, 0.25f));
    const float *a = fps_draw_render_position(&core, object), *b = fps_draw_render_position(&core, object);
    assert(a && b && a != b && a[0] == 0.25f && a[1] == 0.5f && a[2] == 0.75f);
    const float *m = fps_draw_render_matrix(&core, object);
    assert(m && m[0] == 0.25f && m[3] == 0.25f && m[7] == 0.5f && m[11] == 0.75f);
    assert(!memcmp(original, object, sizeof(object)));
    core.positions.used = FPS_DRAW_POSITION_CAPACITY;
    assert(fps_draw_render_position(&core, object) == object + 0x124 && core.positions.exhausted == 1);
    fps_draw_render_end(&core);
    assert(fps_draw_render_begin(&core, 10, 100, 1, 0.5f));
    core.blend = corrupt_blend;
    assert(fps_draw_render_matrix(&core, object) == object + 0xf4 && core.fault);
    assert(!memcmp(original, object, sizeof(object)));
    fps_draw_render_end(&core);
    assert(!fps_draw_render_begin(&core, 10, 100, 1, 0.5f));
    puts("PASS draw core scratch lifetimes, native cache fallback and mutation guard");
    return 0;
}
