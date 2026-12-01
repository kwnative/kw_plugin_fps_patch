/* SPDX-FileCopyrightText: 2026 N.Leiten
 * SPDX-License-Identifier: LicenseRef-KW-Game-Plugin */
/* Compiled as x86 Windows code to exercise native calling conventions. */
#include "../src/runtime/draw_native_bridge.c"
#include <stdio.h>

static unsigned particles, tracks, cameras, draws;
#ifdef KWFPS_NATIVE_RUNTIME_TESTING
static unsigned post_calls, post_seen_draws;
static unsigned native_before_calls, native_scope_seen;
static int native_scope_test;
static void post_draw(void) { ++post_calls; post_seen_draws = draws; }
static unsigned native_position_calls, native_matrix_calls;
static int tilt_native_result;
static uint8_t __attribute__((thiscall)) native_tilt(void *object, float *out)
{
    (void)object;
    SetLastError(2345);
    if (!tilt_native_result) return 0;
    out[0] = 1; out[1] = 2; out[2] = 3; out[3] = 4;
    return 1;
}
static void *__attribute__((thiscall)) native_position(void *object)
{
    if (!bridge_test_native_bypass) return NULL;
    ++native_position_calls;
    float *p = (float *)((unsigned char *)object + 0x124u);
    p[0] = 10.0f; p[1] = 20.0f; p[2] = 30.0f;
    SetLastError(7654);
    return p;
}
static void *__attribute__((thiscall)) native_matrix(void *object)
{
    if (!bridge_test_native_bypass) return NULL;
    ++native_matrix_calls;
    float *p = (float *)((unsigned char *)object + 0xf4u);
    for (unsigned i = 0; i < 12; ++i) p[i] = 5.0f;
    SetLastError(8765);
    return p;
}
static void __attribute__((naked, noinline, used)) native_position_continuation(void)
{
    __asm__ volatile("movl $0x41200000,0x124(%esi)\n\tlea 0x124(%esi),%eax\n\tpopl %edi\n\tpopl %esi\n\tret\n\t");
}
static void __attribute__((naked, noinline, used)) native_matrix_continuation(void)
{
    __asm__ volatile("movl $0x40a00000,0xf4(%esi)\n\tlea 0xf4(%esi),%eax\n\tpopl %ebx\n\tpopl %esi\n\tret\n\t");
}
static void *__attribute__((naked, noinline, thiscall, used)) native_matrix_hooked(void *object __attribute__((unused)))
{
    __asm__ volatile("pushl %esi\n\tmovl %ecx,%esi\n\tpushl %ebx\n\txorl %ebx,%ebx\n\tjmp " BRIDGE_SYMBOL(bridge_matrix_entry) "\n\t");
}
static unsigned position_traces;
static void position_trace(uintptr_t object, uint32_t client, uint32_t logic, uint32_t alpha_bits, uint32_t pass_kind,
                           const float *native, const float *extra)
{
    float alpha;
    memcpy(&alpha, &alpha_bits, sizeof(alpha));
    if (object && client == 10 && logic == 100 && alpha == 0.25f && pass_kind <= 1u && native && extra && extra[0] == 0.25f)
        ++position_traces;
}
#endif
static uint32_t fixture_eax __attribute__((used)), fixture_ecx __attribute__((used)), fixture_flags __attribute__((used));
static unsigned char fixture_object[0x480] __attribute__((used));
#ifdef KWFPS_NATIVE_RUNTIME_TESTING
static void before_native_draw(void)
{
    ++native_before_calls;
    (void)fps_draw_bridge_test_native_begin(GetCurrentThreadId(), 10, 100, 0.25f);
}
#endif
static uint32_t matrix_eax __attribute__((used)), matrix_ecx __attribute__((used)), matrix_flags __attribute__((used));
static uint32_t position_eax __attribute__((used)), position_ecx __attribute__((used)), position_edx __attribute__((used));
static void __attribute__((naked, noinline)) exercise_clock_entry(void)
{
    __asm__ volatile("pushl %esi\n\tmovl $1f," BRIDGE_SYMBOL(bridge_clock_continue) "\n\t"
                     "movl $0x11111111,%eax\n\tmovl $0x22222222,%ecx\n\tmovl $1,%esi\n\tstc\n\t"
                     "call " BRIDGE_SYMBOL(bridge_clock_entry) "\n\t1: pushfl\n\tpopl " BRIDGE_SYMBOL(fixture_flags) "\n\t"
                     "addl $4,%esp\n\tmovl %eax," BRIDGE_SYMBOL(fixture_eax) "\n\t"
                     "movl %ecx," BRIDGE_SYMBOL(fixture_ecx) "\n\tpopl %esi\n\tret\n\t");
}
static void __attribute__((naked, noinline, used)) fake_matrix_continue(void)
{
    __asm__ volatile("popl %ebx\n\tpopl %esi\n\tret\n\t");
}
static void __attribute__((naked, noinline)) exercise_matrix_entry(void)
{
    __asm__ volatile("pushl %ebx\n\tpushl %esi\n\tmovl $0x11111111,%eax\n\tmovl $0x22222222,%ecx\n\t"
                     "movl $" BRIDGE_SYMBOL(fixture_object) ",%esi\n\tmovl $0x44444444,%ebx\n\t"
                     "pushl $1f\n\tpushl $0x66666666\n\tpushl $0x77777777\n\tjmp " BRIDGE_SYMBOL(bridge_matrix_entry) "\n\t"
                     "1: pushfl\n\tpopl " BRIDGE_SYMBOL(matrix_flags) "\n\tmovl %eax," BRIDGE_SYMBOL(matrix_eax) "\n\t"
                     "movl %ecx," BRIDGE_SYMBOL(matrix_ecx) "\n\tpopl %esi\n\tpopl %ebx\n\tret\n\t");
}
static void __attribute__((naked, noinline)) exercise_position_entry(void)
{
    __asm__ volatile("movl $" BRIDGE_SYMBOL(fixture_object) ",%ecx\n\tmovl $0x33333333,%edx\n\t"
                     "call " BRIDGE_SYMBOL(bridge_position_entry) "\n\tmovl %eax," BRIDGE_SYMBOL(position_eax) "\n\t"
                     "movl %ecx," BRIDGE_SYMBOL(position_ecx) "\n\tmovl %edx," BRIDGE_SYMBOL(position_edx) "\n\tret\n\t");
}
static void __attribute__((thiscall)) particle(void *p) { if (p) ++particles; }
static void __attribute__((thiscall)) track(void *p) { if (p) ++tracks; }
static uint8_t __attribute__((thiscall)) camera(void *p) { if (p) ++cameras; return 7; }
static uint32_t __attribute__((thiscall)) draw(void *p)
{
    if (p) ++draws;
#ifdef KWFPS_NATIVE_RUNTIME_TESTING
    if (native_scope_test) {
        const float *position = bridge_position(fixture_object), *matrix = bridge_matrix(fixture_object);
        if (bridge_test_native_presentation && position && matrix && position[0] == 0.25f && matrix[0] == 0.25f)
            ++native_scope_seen;
    }
#endif
    Sleep(2);
    return 42;
}
static void *FPS_DRAW_STDCALL spline(void *out, const void *a, const void *b, const void *c, const void *d, float alpha)
{
    (void)a; (void)b; (void)c; (void)d;
    float *v = out; v[0] = alpha; v[1] = alpha * 2; v[2] = alpha * 3; SetLastError(99); return out;
}
static void FPS_DRAW_CDECL blend(const void *a, const void *b, float alpha, void *out)
{
    (void)a; (void)b;
    for (unsigned i = 0; i < 12; ++i) ((float *)out)[i] = alpha;
    SetLastError(100);
}
static void put32(unsigned char *p, uint32_t value) { memcpy(p, &value, sizeof(value)); }
static DWORD WINAPI foreign_thread(void *unused)
{
    (void)unused;
    if (fps_draw_bridge_can_begin(GetCurrentThreadId())) return 1;
    if (fps_draw_bridge_begin(GetCurrentThreadId(), 10, 100, 0.5f, 1, 2)) return 1;
    bridge_particle_update((void *)1);
    return 0;
}
int main(void)
{
    uint32_t step = 33, accumulator = 0;
    struct fps_draw_bridge_config config = {(uintptr_t)particle, (uintptr_t)track, (uintptr_t)camera, (uintptr_t)draw,
        (uintptr_t)particle, (uintptr_t)track, (uintptr_t)camera, &step, &accumulator, spline, blend};
    if (fps_draw_bridge_configure(NULL) || !fps_draw_bridge_configure(&config) || fps_draw_bridge_configure(&config)) return 1;
    SetLastError(4321); exercise_clock_entry();
    if (accumulator != 33 || fixture_eax != 33 || fixture_ecx != 0x22222222u || (fixture_flags & 1u) || GetLastError() != 4321)
        return 1;
    struct fps_draw_native_targets targets;
    fps_draw_bridge_targets(&targets, (uintptr_t)draw);
    if (!targets.particle || !targets.tracks || !targets.camera || !targets.draw || !targets.clock || !targets.position ||
        !targets.matrix || targets.phase != (uintptr_t)draw) return 1;
#ifdef KWFPS_NATIVE_RUNTIME_TESTING
    fps_draw_bridge_test_post_draw(post_draw);
    if (bridge_monitor_draw((void *)1) != 42 || draws != 1 || post_calls != 1 || post_seen_draws != 1) return 1;
    draws = 0;
#endif
    bridge_particle_update((void *)1); bridge_tracks_update((void *)1);
    if (bridge_camera_update((void *)1) != 7 || particles != 1 || tracks != 1 || cameras != 1) return 1;
    if (!fps_draw_bridge_begin(GetCurrentThreadId(), 10, 100, 0.25f, 1, 2) ||
        fps_draw_bridge_begin(GetCurrentThreadId(), 10, 100, 0.25f, 1, 2)) return 1;
    if (bridge_monitor_draw((void *)1) != 42 || draws != 1 || fps_draw_bridge_estimate()) return 1;
#ifdef KWFPS_NATIVE_RUNTIME_TESTING
    if (post_calls != 1) return 1; /* Extra draws must never recurse into the post-draw callback. */
#endif
    bridge_particle_update((void *)1); bridge_tracks_update((void *)1);
    if (bridge_camera_update((void *)1) || particles != 1 || tracks != 1 || cameras != 1) return 1;
    unsigned char *object = fixture_object;
    put32(object + 0x140, 1); put32(object + 0x130, 10); put32(object + 0x138, 9);
    put32(object + 0x47c, 99); object[0x144] = 0x80;
#ifdef KWFPS_NATIVE_RUNTIME_TESTING
    fps_draw_bridge_test_position_trace(position_trace, 100);
#endif
    SetLastError(1234);
    const float *p = bridge_position(object), *m = bridge_matrix(object);
    if (!p || !m || p[0] != 0.25f || m[3] != 0.25f || m[7] != 0.5f || GetLastError() != 1234) return 1;
#ifdef KWFPS_NATIVE_RUNTIME_TESTING
    if (position_traces != 2) return 1;
#endif
    exercise_position_entry();
    if (position_eax < (uintptr_t)bridge_core.position_storage ||
        position_eax >= (uintptr_t)(bridge_core.position_storage + FPS_DRAW_POSITION_CAPACITY) ||
        position_ecx != (uintptr_t)object || position_edx != 0x33333333u || GetLastError() != 1234) return 1;
    bridge_matrix_continue = (uintptr_t)fake_matrix_continue;
    exercise_matrix_entry();
    if (matrix_eax < (uintptr_t)bridge_core.matrix_storage ||
        matrix_eax >= (uintptr_t)(bridge_core.matrix_storage + FPS_DRAW_MATRIX_CAPACITY) || matrix_ecx != 0x22222222u ||
        GetLastError() != 1234) return 1;
    if (bridge_clock_delta(0) != 16) return 1;
    HANDLE foreign = CreateThread(NULL, 0, foreign_thread, NULL, 0, NULL);
    DWORD code = 1;
    if (!foreign || WaitForSingleObject(foreign, 5000) != WAIT_OBJECT_0 || !GetExitCodeThread(foreign, &code) || code || particles != 2)
        return 1;
    CloseHandle(foreign);
    fps_draw_bridge_end();
    if (bridge_clock_delta(1) != 17 || bridge_clock.debt || fps_draw_bridge_faulted()) return 1;
    if (bridge_monitor_draw((void *)1) != 42 || draws != 2 || !fps_draw_bridge_estimate()) return 1;
#ifdef KWFPS_NATIVE_RUNTIME_TESTING
    if (post_calls != 2 || post_seen_draws != 2) return 1;
    if (!fps_draw_bridge_begin(GetCurrentThreadId(), 11, 101, 0.5f, 1, 2)) return 1;
    fps_draw_bridge_test_menu_draw();
    if (bridge_core.frame_valid || bridge_clock_delta(0) || bridge_clock.debt) return 1;
    fps_draw_bridge_end();
    if (bridge_test_menu_extra) return 1;
    fps_draw_bridge_test_native_targets((uintptr_t)native_position, (uintptr_t)native_matrix, NULL);
    if (!fps_draw_bridge_test_tilt_target((uintptr_t)native_tilt)) return 1;
    put32(object + 0x22c, 0x1234u);
    fps_draw_tilt_new_epoch(&bridge_test_tilt_cache);
    if (!fps_draw_bridge_test_native_begin(GetCurrentThreadId(), 10, 100, 0.25f)) return 1;
    float tilt[4] = {0};
    tilt_native_result = 1;
    if (!bridge_test_tilt(object, tilt) || tilt[2] != 3 || GetLastError() != 2345) return 1;
    p = bridge_position(object);
    if (!p || p[0] != 0.25f || native_position_calls != 1 || GetLastError() != 7654 ||
        ((float *)(object + 0x124u))[0] != 10.0f) return 1;
    m = bridge_matrix(object);
    if (!m || m[0] != 0.25f || native_matrix_calls != 1 || GetLastError() != 8765 ||
        ((float *)(object + 0xf4u))[0] != 5.0f) return 1;
    fps_draw_bridge_test_native_end();
    if (!fps_draw_bridge_begin(GetCurrentThreadId(), 10, 100, 0.5f, 1, 2)) return 1;
    memset(tilt, 0, sizeof(tilt)); tilt_native_result = 0;
    if (!bridge_test_tilt(object, tilt) || tilt[2] != 3 || GetLastError() != 2345) return 1;
    put32(object + 0x22c, 0x5678u);
    if (bridge_test_tilt(object, tilt)) return 1;
    fps_draw_bridge_end();
    if (bridge_test_native_presentation || bridge_interpolating || bridge_core.active) return 1;
    bridge_position_continue = (uintptr_t)native_position_continuation;
    bridge_matrix_continue = (uintptr_t)native_matrix_continuation;
    fps_draw_bridge_test_native_targets((uintptr_t)bridge_position_entry, (uintptr_t)native_matrix_hooked, NULL);
    if (!fps_draw_bridge_test_native_begin(GetCurrentThreadId(), 10, 100, 0.25f)) return 1;
    p = bridge_position(object); m = bridge_matrix(object);
    if (!p || !m || p[0] != 0.25f || m[0] != 0.25f || bridge_test_native_bypass ||
        ((float *)(object + 0x124u))[0] != 10.0f || ((float *)(object + 0xf4u))[0] != 5.0f) return 1;
    fps_draw_bridge_test_native_end();
    fps_draw_bridge_test_native_targets((uintptr_t)bridge_position_entry, (uintptr_t)native_matrix_hooked, before_native_draw);
    native_scope_test = 1;
    if (bridge_monitor_draw((void *)1) != 42 || native_before_calls != 1 || native_scope_seen != 1 ||
        bridge_test_native_presentation || bridge_interpolating || bridge_core.active || bridge_test_native_bypass) return 1;
    native_scope_test = 0;
#endif
    puts("PASS native bridge owner, forwarding, scratch and x86 clock/position/matrix trampolines");
    return 0;
}
