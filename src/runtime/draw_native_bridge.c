/* SPDX-FileCopyrightText: 2026 N.Leiten
 * SPDX-License-Identifier: LicenseRef-KW-Game-Plugin */
#include "draw_native_bridge.h"
#include "draw_clock.h"
#include "draw_budget.h"
#ifdef KWFPS_NATIVE_RUNTIME_TESTING
#include "draw_tilt_cache.h"
#include "draw_camera_bridge.h"
#endif
#include <kwengine/hook_context.h>

typedef void (__attribute__((thiscall)) *bridge_update_fn)(void *);
typedef uint8_t (__attribute__((thiscall)) *bridge_camera_fn)(void *);
typedef uint32_t (__attribute__((thiscall)) *bridge_draw_fn)(void *);
static struct fps_draw_render_core bridge_core;
static struct fps_draw_clock bridge_clock;
static struct fps_draw_estimator bridge_estimator;
static bridge_update_fn bridge_particle, bridge_tracks;
static bridge_camera_fn bridge_camera;
static bridge_draw_fn bridge_draw;
static const volatile uint32_t *bridge_clock_step;
static volatile LONG bridge_owner, bridge_clock_owner, bridge_foreign_clock, bridge_extra __attribute__((used));
static volatile LONG bridge_interpolating __attribute__((used));
static uint32_t bridge_numerator, bridge_denominator;
static uintptr_t bridge_position_continue __attribute__((used)), bridge_matrix_continue __attribute__((used));
static uintptr_t bridge_clock_continue __attribute__((used)), bridge_clock_accumulator __attribute__((used));
static BOOL bridge_configured;
#ifdef KWFPS_NATIVE_RUNTIME_TESTING
static BOOL bridge_test_no_borrow;
static BOOL bridge_default_config;
static BOOL bridge_test_menu_extra;
static volatile LONG bridge_test_native_presentation, bridge_test_native_bypass __attribute__((used));
typedef void *(__attribute__((thiscall)) *bridge_test_native_getter)(void *);
static bridge_test_native_getter bridge_test_native_position, bridge_test_native_matrix;
static void (*bridge_test_before_draw)(void);
static void (*bridge_test_post_draw)(void);
static fps_draw_test_position_sink bridge_test_position_sink;
static fps_draw_test_clock_sink bridge_test_clock_sink;
static struct fps_draw_tilt_cache bridge_test_tilt_cache;
static uint32_t bridge_test_tilt_stored, bridge_test_tilt_reused, bridge_test_tilt_missed;
typedef uint8_t (__attribute__((thiscall)) *bridge_test_tilt_fn)(void *, float *);
static bridge_test_tilt_fn bridge_test_native_tilt;
static BOOL bridge_test_camera;
void fps_draw_bridge_test_camera_enable(void) { bridge_test_camera = TRUE; }
static uint8_t __attribute__((thiscall)) bridge_test_tilt(void *object, float *out)
{
    uint8_t result = bridge_test_native_tilt(object, out);
    if ((!bridge_test_native_presentation && !bridge_extra) || (!result && !bridge_extra) || !object || !out) return result;
    uintptr_t suspension;
    memcpy(&suspension, (const unsigned char *)object + 0x22cu, sizeof(suspension));
    if (!suspension) return result;
    DWORD error = GetLastError();
    if ((DWORD)bridge_owner == GetCurrentThreadId() && (bridge_test_native_presentation || bridge_extra)) {
        if (bridge_test_native_presentation && result) {
            fps_draw_tilt_store(&bridge_test_tilt_cache, (uintptr_t)object, suspension, bridge_core.frame, out);
            ++bridge_test_tilt_stored;
        } else if (bridge_extra && !result) {
            if (fps_draw_tilt_load(&bridge_test_tilt_cache, (uintptr_t)object, suspension, bridge_core.frame, out)) {
                result = 1; ++bridge_test_tilt_reused;
            } else ++bridge_test_tilt_missed;
        }
    }
    SetLastError(error);
    return result;
}
void fps_draw_bridge_test_tilt_counts(uint32_t *stored, uint32_t *reused, uint32_t *missed)
{
    if (stored) *stored = bridge_test_tilt_stored;
    if (reused) *reused = bridge_test_tilt_reused;
    if (missed) *missed = bridge_test_tilt_missed;
}
uintptr_t fps_draw_bridge_test_tilt_target(uintptr_t native_target)
{
    bridge_test_native_tilt = (bridge_test_tilt_fn)native_target;
    return native_target ? (uintptr_t)bridge_test_tilt : 0;
}
static uint32_t bridge_test_position_from;
void fps_draw_bridge_test_post_draw(void (*callback)(void)) { bridge_test_post_draw = callback; }
void fps_draw_bridge_test_native_targets(uintptr_t position_entry, uintptr_t matrix_entry, void (*before_draw)(void))
{
    bridge_test_native_position = (bridge_test_native_getter)position_entry;
    bridge_test_native_matrix = (bridge_test_native_getter)matrix_entry;
    bridge_test_before_draw = before_draw;
}
void fps_draw_bridge_test_position_trace(fps_draw_test_position_sink sink, uint32_t from_logic_frame)
{
    bridge_test_position_sink = sink; bridge_test_position_from = from_logic_frame;
}
void fps_draw_bridge_test_clock_trace(fps_draw_test_clock_sink sink) { bridge_test_clock_sink = sink; }
void fps_draw_bridge_use_default_config(void) { bridge_default_config = TRUE; }
unsigned fps_draw_bridge_test_faults(void) { return (bridge_core.fault ? 1u : 0u) | (bridge_foreign_clock ? 2u : 0u); }
void fps_draw_bridge_test_menu_draw(void)
{
    if (bridge_extra && (DWORD)bridge_owner == GetCurrentThreadId()) {
        bridge_test_menu_extra = TRUE;
        bridge_core.frame_valid = 0;
    }
}
#endif

#define BRIDGE_S1(x) #x
#define BRIDGE_S(x) BRIDGE_S1(x)
#define BRIDGE_SYMBOL(x) BRIDGE_S(__USER_LABEL_PREFIX__) #x

#ifdef KWFPS_NATIVE_RUNTIME_TESTING
static void bridge_test_observe_position(void *object, const void *result, uint32_t pass_kind)
{
    if (!result || !bridge_test_position_sink || bridge_test_menu_extra || bridge_core.logic_frame < bridge_test_position_from ||
        !fps_draw_read_u32((const unsigned char *)object + 0x140u) ||
        fps_draw_read_u32((const unsigned char *)object + 0x130u) != bridge_core.frame ||
        result == (const unsigned char *)object + 0x124u) return;
    uint32_t alpha_bits;
    memcpy(&alpha_bits, &bridge_core.alpha, sizeof(alpha_bits));
    bridge_test_position_sink((uintptr_t)object, bridge_core.frame, bridge_core.logic_frame, alpha_bits, pass_kind,
                              (const float *)((const unsigned char *)object + 0x124u), (const float *)result);
}
static void bridge_test_observe_matrix(void *object, const void *matrix, uint32_t pass_kind)
{
    if (!matrix || !bridge_test_position_sink || bridge_test_menu_extra ||
        matrix == (const unsigned char *)object + 0xf4u || matrix == (const unsigned char *)object + 8u) return;
    struct kwengine_hook_context saved;
    kwengine_hook_context_save(&saved);
    const float *m = matrix;
    float position[3] = {m[3], m[7], m[11]};
    bridge_test_observe_position(object, position, pass_kind);
    kwengine_hook_context_restore(&saved);
}
#endif

static void *__attribute__((used, noinline, thiscall)) bridge_position(void *object)
{
    DWORD saved_error = GetLastError();
    void *result = NULL;
#ifdef KWFPS_NATIVE_RUNTIME_TESTING
    if (bridge_test_native_presentation && (DWORD)bridge_owner == GetCurrentThreadId() && bridge_test_native_position) {
        InterlockedExchange(&bridge_test_native_bypass, 1);
        void *native = bridge_test_native_position(object);
        InterlockedExchange(&bridge_test_native_bypass, 0);
        struct kwengine_hook_context saved;
        kwengine_hook_context_save(&saved);
        result = (void *)fps_draw_render_position(&bridge_core, object);
        kwengine_hook_context_restore(&saved);
        bridge_test_observe_position(object, result, 0);
        return result ? result : native;
    }
#endif
    if (bridge_extra && (DWORD)bridge_owner == GetCurrentThreadId()) result = (void *)fps_draw_render_position(&bridge_core, object);
#ifdef KWFPS_NATIVE_RUNTIME_TESTING
    if (result) bridge_test_observe_position(object, result, 1);
#endif
    SetLastError(saved_error);
    return result;
}
static void __attribute__((naked)) bridge_position_entry(void)
{
    __asm__ volatile("cmpl $0," BRIDGE_SYMBOL(bridge_interpolating) "\n\tje 1f\n\t"
#ifdef KWFPS_NATIVE_RUNTIME_TESTING
                     "cmpl $0," BRIDGE_SYMBOL(bridge_test_native_bypass) "\n\tjne 1f\n\t"
#endif
                     "pushfl\n\tpushal\n\tcall " BRIDGE_SYMBOL(bridge_position) "\n\t"
                     "testl %eax,%eax\n\tjz 3f\n\tmovl %eax,28(%esp)\n\tpopal\n\tpopfl\n\tret\n\t"
                     "3: popal\n\tpopfl\n\t1: pushl %esi\n\tpushl %edi\n\tmovl %ecx,%esi\n\txorl %edi,%edi\n\t"
                     "jmp *" BRIDGE_SYMBOL(bridge_position_continue) "\n\t");
}
static void *__attribute__((used, noinline, thiscall)) bridge_matrix(void *object)
{
    DWORD saved_error = GetLastError();
    void *result = NULL;
#ifdef KWFPS_NATIVE_RUNTIME_TESTING
    if (bridge_test_native_presentation && (DWORD)bridge_owner == GetCurrentThreadId() && bridge_test_native_matrix) {
        InterlockedExchange(&bridge_test_native_bypass, 1);
        void *native = bridge_test_native_matrix(object);
        InterlockedExchange(&bridge_test_native_bypass, 0);
        struct kwengine_hook_context saved;
        kwengine_hook_context_save(&saved);
        result = (void *)fps_draw_render_matrix(&bridge_core, object);
        kwengine_hook_context_restore(&saved);
        bridge_test_observe_matrix(object, result, 0);
        return result ? result : native;
    }
#endif
    if (bridge_extra && (DWORD)bridge_owner == GetCurrentThreadId()) result = (void *)fps_draw_render_matrix(&bridge_core, object);
#ifdef KWFPS_NATIVE_RUNTIME_TESTING
    if (result) bridge_test_observe_matrix(object, result, 1);
#endif
    SetLastError(saved_error);
    return result;
}
static void __attribute__((naked)) bridge_matrix_entry(void)
{
    __asm__ volatile("cmpl $0," BRIDGE_SYMBOL(bridge_interpolating) "\n\tje 1f\n\t"
#ifdef KWFPS_NATIVE_RUNTIME_TESTING
                     "cmpl $0," BRIDGE_SYMBOL(bridge_test_native_bypass) "\n\tjne 1f\n\t"
#endif
                     "pushfl\n\tpushal\n\tmovl %esi,%ecx\n\tcall " BRIDGE_SYMBOL(bridge_matrix) "\n\t"
                     "testl %eax,%eax\n\tjz 3f\n\tmovl %eax,28(%esp)\n\tpopal\n\tpopfl\n\tpopl %ebx\n\tpopl %esi\n\tret\n\t"
                     "3: popal\n\tpopfl\n\t1: cmpl %ebx,0x134(%esi)\n\tjmp *" BRIDGE_SYMBOL(bridge_matrix_continue) "\n\t");
}
static uint32_t __attribute__((used, noinline)) bridge_clock_delta(uint32_t native_frames)
{
    struct kwengine_hook_context saved;
    kwengine_hook_context_save(&saved);
    DWORD thread = GetCurrentThreadId();
    InterlockedCompareExchange(&bridge_clock_owner, (LONG)thread, 0);
    uint32_t step = *bridge_clock_step, delta;
    if ((DWORD)bridge_clock_owner != thread) {
        InterlockedExchange(&bridge_foreign_clock, 1);
        delta = step * native_frames;
    } else if (bridge_extra) {
#ifdef KWFPS_NATIVE_RUNTIME_TESTING
        delta = (bridge_test_no_borrow || bridge_test_menu_extra) ? 0 :
                fps_draw_clock_borrow(&bridge_clock, step, bridge_numerator, bridge_denominator);
#else
        delta = fps_draw_clock_borrow(&bridge_clock, step, bridge_numerator, bridge_denominator);
#endif
    } else {
        delta = fps_draw_clock_advance(&bridge_clock, step, native_frames, 0);
    }
#ifdef KWFPS_NATIVE_RUNTIME_TESTING
    if (bridge_test_clock_sink)
        bridge_test_clock_sink(bridge_extra != 0, native_frames, step, delta, bridge_clock.debt,
                               *(const uint32_t *)bridge_clock_accumulator);
#endif
    kwengine_hook_context_restore(&saved);
    return delta;
}
static void __attribute__((naked)) bridge_clock_entry(void)
{
    __asm__ volatile("pushfl\n\tpushal\n\tpushl %esi\n\tcall " BRIDGE_SYMBOL(bridge_clock_delta) "\n\taddl $4,%esp\n\t"
                     "movl %eax,28(%esp)\n\tpopal\n\tpopfl\n\tpushl %ecx\n\t"
                     "movl " BRIDGE_SYMBOL(bridge_clock_accumulator) ",%ecx\n\taddl %eax,(%ecx)\n\tpopl %ecx\n\t"
                     "jmp *" BRIDGE_SYMBOL(bridge_clock_continue) "\n\t");
}
static void __attribute__((thiscall)) bridge_particle_update(void *manager)
{
    if (bridge_extra && (DWORD)bridge_owner == GetCurrentThreadId()) return;
    bridge_particle(manager);
}
static void __attribute__((thiscall)) bridge_tracks_update(void *manager)
{
    if (bridge_extra && (DWORD)bridge_owner == GetCurrentThreadId()) return;
    bridge_tracks(manager);
}
static uint8_t __attribute__((thiscall)) bridge_camera_update(void *camera)
{
    if (bridge_extra && (DWORD)bridge_owner == GetCurrentThreadId()) return 0;
    return bridge_camera(camera);
}
static uint32_t __attribute__((thiscall)) bridge_monitor_draw(void *display)
{
    /* The outer phase callback measures extra draws. Avoid two full context
     * saves on that hot path and before an owner thread has been established. */
    if (bridge_extra) return bridge_draw(display);
#ifdef KWFPS_NATIVE_RUNTIME_TESTING
    if (bridge_test_native_tilt) fps_draw_tilt_new_epoch(&bridge_test_tilt_cache);
    if (bridge_test_native_presentation) return bridge_draw(display);
    if (bridge_test_before_draw) bridge_test_before_draw();
    if (bridge_test_camera) {
        if (bridge_test_native_presentation) fps_camera_bridge_before_native();
        else fps_camera_bridge_cancel();
    }
#endif
#ifdef KWFPS_NATIVE_RUNTIME_TESTING
    if (!bridge_owner && bridge_test_post_draw) {
        uint32_t result = bridge_draw(display);
        if (bridge_test_native_presentation) fps_draw_bridge_test_native_end();
        bridge_test_post_draw();
        return result;
    }
#endif
    if (!bridge_owner) return bridge_draw(display);
    struct kwengine_hook_context saved;
    LARGE_INTEGER before, after;
    kwengine_hook_context_save(&saved);
    int timed = bridge_owner && (DWORD)bridge_owner == GetCurrentThreadId() && !bridge_extra && QueryPerformanceCounter(&before);
    kwengine_hook_context_restore(&saved);
    uint32_t result = bridge_draw(display);
#ifdef KWFPS_NATIVE_RUNTIME_TESTING
    if (bridge_test_native_presentation) fps_draw_bridge_test_native_end();
#endif
    kwengine_hook_context_save(&saved);
    if (timed && QueryPerformanceCounter(&after) && after.QuadPart > before.QuadPart)
        fps_draw_estimator_sample(&bridge_estimator, (uint64_t)(after.QuadPart - before.QuadPart));
    kwengine_hook_context_restore(&saved);
#ifdef KWFPS_NATIVE_RUNTIME_TESTING
    if (bridge_test_post_draw) bridge_test_post_draw();
#endif
    return result;
}

BOOL fps_draw_bridge_configure(const struct fps_draw_bridge_config *config)
{
    if (!config || !config->particle_target || !config->tracks_target || !config->camera_target || !config->draw_target ||
        !config->position_continue || !config->matrix_continue || !config->clock_continue || !config->clock_step ||
        !config->clock_accumulator || !config->spline || !config->blend || bridge_configured || bridge_owner || bridge_extra) return FALSE;
    bridge_particle = (bridge_update_fn)config->particle_target; bridge_tracks = (bridge_update_fn)config->tracks_target;
    bridge_camera = (bridge_camera_fn)config->camera_target; bridge_draw = (bridge_draw_fn)config->draw_target;
    bridge_position_continue = config->position_continue; bridge_matrix_continue = config->matrix_continue;
    bridge_clock_continue = config->clock_continue; bridge_clock_step = config->clock_step;
    bridge_clock_accumulator = (uintptr_t)config->clock_accumulator;
#ifdef KWFPS_NATIVE_RUNTIME_TESTING
    {
        char value[2];
        DWORD size = bridge_default_config ? 0 : GetEnvironmentVariableA("KWFPS_TEST_NO_CLOCK_BORROW", value, sizeof(value));
        if (size && (size != 1 || (value[0] != '0' && value[0] != '1'))) return FALSE;
        bridge_test_no_borrow = size && value[0] == '1';
    }
#endif
    fps_draw_render_init(&bridge_core, config->spline, config->blend);
    bridge_configured = TRUE;
    return TRUE;
}
void fps_draw_bridge_targets(struct fps_draw_native_targets *targets, uintptr_t phase_hook)
{
    if (!targets) return;
    *targets = (struct fps_draw_native_targets){(uintptr_t)bridge_particle_update, (uintptr_t)bridge_tracks_update,
        (uintptr_t)bridge_camera_update, (uintptr_t)bridge_monitor_draw, (uintptr_t)bridge_clock_entry,
        (uintptr_t)bridge_position_entry, (uintptr_t)bridge_matrix_entry, phase_hook};
}
BOOL fps_draw_bridge_can_begin(DWORD thread)
{
    return bridge_configured && thread && thread == GetCurrentThreadId() && !bridge_extra && !bridge_foreign_clock &&
           !bridge_core.active && !bridge_core.fault && (!bridge_clock_owner || (DWORD)bridge_clock_owner == thread) &&
           (!bridge_owner || (DWORD)bridge_owner == thread);
}
BOOL fps_draw_bridge_begin(DWORD thread, uint32_t frame, uint32_t logic_frame, float alpha,
                           uint32_t fraction_numerator, uint32_t fraction_denominator)
{
    if (!fps_draw_bridge_can_begin(thread) || !fraction_numerator || !fraction_denominator ||
        fraction_numerator >= fraction_denominator) return FALSE;
    LONG prior = InterlockedCompareExchange(&bridge_owner, (LONG)thread, 0);
    if (prior && (DWORD)prior != thread) return FALSE;
    if (!fps_draw_render_begin(&bridge_core, frame, logic_frame, 1, alpha)) return FALSE;
    bridge_numerator = fraction_numerator; bridge_denominator = fraction_denominator;
    InterlockedExchange(&bridge_interpolating, 1);
    InterlockedExchange(&bridge_extra, 1);
    return TRUE;
}
void fps_draw_bridge_end(void)
{
    if (!bridge_extra || (DWORD)bridge_owner != GetCurrentThreadId()) return;
    InterlockedExchange(&bridge_interpolating, 0);
#ifdef KWFPS_NATIVE_RUNTIME_TESTING
    bridge_test_menu_extra = FALSE;
#endif
    InterlockedExchange(&bridge_extra, 0);
    fps_draw_render_end(&bridge_core);
}
#ifdef KWFPS_NATIVE_RUNTIME_TESTING
BOOL fps_draw_bridge_test_native_begin(DWORD thread, uint32_t client_frame, uint32_t logic_frame, float alpha)
{
    if (!bridge_test_native_position || !bridge_test_native_matrix || !fps_draw_bridge_can_begin(thread)) return FALSE;
    LONG prior = InterlockedCompareExchange(&bridge_owner, (LONG)thread, 0);
    if (prior && (DWORD)prior != thread) return FALSE;
    if (!fps_draw_render_begin(&bridge_core, client_frame, logic_frame, 1, alpha)) return FALSE;
    InterlockedExchange(&bridge_test_native_presentation, 1);
    InterlockedExchange(&bridge_interpolating, 1);
    return TRUE;
}
void fps_draw_bridge_test_native_end(void)
{
    if (!bridge_test_native_presentation || (DWORD)bridge_owner != GetCurrentThreadId()) return;
    InterlockedExchange(&bridge_interpolating, 0);
    InterlockedExchange(&bridge_test_native_presentation, 0);
    fps_draw_render_end(&bridge_core);
}
#endif
BOOL fps_draw_bridge_faulted(void)
{
    return bridge_core.fault || bridge_foreign_clock;
}
uint64_t fps_draw_bridge_estimate(void)
{
    return bridge_estimator.valid ? bridge_estimator.ticks : 0;
}
void fps_draw_bridge_sample(uint64_t elapsed_ticks)
{
    if (bridge_owner && (DWORD)bridge_owner == GetCurrentThreadId()) fps_draw_estimator_sample(&bridge_estimator, elapsed_ticks);
}
