/* SPDX-FileCopyrightText: 2026 N.Leiten
 * SPDX-License-Identifier: LicenseRef-KW-Game-Plugin */
/* Exercise the scheduler and fail-closed gates with synthetic engine objects. */
#include <windows.h>
#include <mmsystem.h>
static DWORD synthetic_time;
static void **synthetic_change_slot, *synthetic_replacement;
static unsigned char *synthetic_pause_during_wait;
static DWORD WINAPI synthetic_now(void) { return synthetic_time; }
static void WINAPI synthetic_sleep(DWORD milliseconds)
{
    synthetic_time += milliseconds;
    if (synthetic_change_slot) { *synthetic_change_slot = synthetic_replacement; synthetic_change_slot = NULL; }
    if (synthetic_pause_during_wait) { *synthetic_pause_during_wait = 1; synthetic_pause_during_wait = NULL; }
}
#define timeGetTime synthetic_now
#define Sleep synthetic_sleep
#include "../src/runtime/draw_native_runtime.c"
#undef timeGetTime
#undef Sleep
#include <stdio.h>

BOOL fps_draw_only_resolve(const GameLayout *game, struct fps_draw_only_layout *out)
{
    (void)game; (void)out; return FALSE;
}
BOOL fps_draw_only_resolve_matrix_entry(const GameLayout *game, const struct fps_draw_only_layout *layout, u32 *out)
{
    (void)game; (void)layout; (void)out; return FALSE;
}
static unsigned draw_calls, frame_calls;
static uint32_t __attribute__((thiscall)) fake_frame(void *client) { (void)client; ++frame_calls; return 10; }
static uint32_t __attribute__((thiscall)) fake_draw(void *display) { (void)display; ++draw_calls; return 1; }
static void __attribute__((thiscall)) fake_update(void *manager) { (void)manager; }
static uint8_t __attribute__((thiscall)) fake_camera(void *camera) { (void)camera; return 0; }
static void *__attribute__((thiscall)) fake_native_getter(void *object) { return object; }
static void *FPS_DRAW_STDCALL fake_spline(void *out, const void *a, const void *b, const void *c, const void *d, float alpha)
{
    (void)a; (void)b; (void)c; (void)d; (void)alpha; return out;
}
static void FPS_DRAW_CDECL fake_blend(const void *a, const void *b, float alpha, void *out)
{
    (void)a; (void)b; (void)alpha; (void)out;
}
static DWORD WINAPI foreign_phase(void *engine) { runtime_observe_phase(engine); return 0; }
#ifdef KWFPS_NATIVE_RUNTIME_TESTING
static DWORD WINAPI foreign_post_draw(void *unused) { (void)unused; runtime_test_after_native(); return 0; }
#endif
int main(void)
{
    if (!IsProcessorFeaturePresent(PF_XMMI64_INSTRUCTIONS_AVAILABLE)) return 77;
    uint32_t engine[0x44u / sizeof(uint32_t)] = {0};
    unsigned char logic[0x140] = {0};
    u8 *logic_ptr = logic;
    runtime_logic_global = (uintptr_t)&logic_ptr;
    runtime_mode_mask = 1u << 3;
    uint32_t step = 33, accumulator = 0;
    struct fps_draw_bridge_config bridge = {(uintptr_t)fake_update, (uintptr_t)fake_update, (uintptr_t)fake_camera,
        (uintptr_t)fake_draw, (uintptr_t)fake_update, (uintptr_t)fake_update, (uintptr_t)fake_update,
        &step, &accumulator, fake_spline, fake_blend};
    if (!fps_draw_bridge_configure(&bridge)) return 1;
    engine[0x40u / sizeof(uint32_t)] = 2;
    SetLastError(1234);
    runtime_observe_phase(engine); /* disabled */
    if (GetLastError() != 1234) return 1;
    runtime_active = 1;
    runtime_observe_phase(engine); /* inactive match */
    if (GetLastError() != 1234) return 1;
    logic[0x3c] = 1; logic[0x13c] = 1;
    runtime_observe_phase(engine); /* paused */
    if (GetLastError() != 1234) return 1;
    logic[0x13c] = 0;
    uint32_t value = 4; memcpy(logic + 0x120, &value, sizeof(value));
    runtime_observe_phase(engine); /* shell / unapproved mode */
    if (GetLastError() != 1234) return 1;
    value = 3; memcpy(logic + 0x120, &value, sizeof(value));
    runtime_observe_phase(engine); /* no simulation frame yet */
    if (GetLastError() != 1234) return 1;
    unsigned char image[128] = {0}, global[0xd00] = {0};
    void *client_table[31] = {0}, *display_table[13] = {0};
    void **client_object = client_table, **display_object = display_table;
    void *client_ptr = &client_object, *display_ptr = &display_object;
    client_table[0x78u / 4u] = (void *)(uintptr_t)fake_frame;
    struct fps_draw_native_targets targets;
    fps_draw_bridge_targets(&targets, (uintptr_t)fake_draw);
    display_table[0x30u / 4u] = (void *)targets.draw;
    u8 *global_ptr = global;
    memcpy(image + 0x10, &global_ptr, 4); memcpy(image + 0x14, &client_ptr, 4); memcpy(image + 0x18, &display_ptr, 4);
    value = 30; memcpy(image + 0x20, &value, 4); value = 15; memcpy(image + 0x24, &value, 4);
    float scale = 1.0f, logic_ms = 66.0f;
    memcpy(image + 0x28, &scale, 4); memcpy(image + 0x2c, &logic_ms, 4); image[0x30] = 1;
    value = 100; memcpy(image + 0x34, &value, 4); synthetic_time = 100;
    runtime_game.module = image; runtime_game.timing.global_data_pointer = 0x10; runtime_game.timing.game_client_pointer = 0x14;
    runtime_game.timing.client_fps = 0x20; runtime_game.timing.logic_fps = 0x24; runtime_layout.display_global = 0x18;
    runtime_game.pacing.network_scale = 0x28; runtime_game.pacing.milliseconds_per_logic_frame = 0x2c;
    runtime_game.pacing.enforce_limit_flag = 0x30; runtime_game.pacing.previous_frame_time_ms = 0x34;
    struct kwf_context context = {0};
#ifdef KWFPS_HOST_X86
    /* The local x86 shim has no PE header; constrain the getter to its page. */
    context.game_image = (uintptr_t)fake_frame & ~(uintptr_t)4095u; context.game_image_size = 4096u;
#else
    HMODULE module = GetModuleHandleW(NULL);
    IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER *)module;
    IMAGE_NT_HEADERS32 *nt = (IMAGE_NT_HEADERS32 *)((u8 *)module + dos->e_lfanew);
    context.game_image = (uintptr_t)module; context.game_image_size = nt->OptionalHeader.SizeOfImage;
#endif
    runtime_context = &context; runtime_draw_hook = targets.draw;
    if (!QueryPerformanceFrequency(&runtime_frequency) ||
        !fps_draw_scheduler_init(&runtime_scheduler, 60, (uint64_t)runtime_frequency.QuadPart)) return 1;
    value = 1; memcpy(logic + 0x38, &value, sizeof(value));
    SetLastError(1234); runtime_observe_phase(engine);
    if (draw_calls != 1 || frame_calls != 1 || synthetic_time != 117 || GetLastError() != 1234) {
        fprintf(stderr, "synthetic draw=%u frame=%u time=%lu error=%lu\n", draw_calls, frame_calls,
                (unsigned long)synthetic_time, (unsigned long)GetLastError());
        return 1;
    }
    value = 133; memcpy(image + 0x34, &value, 4); synthetic_time = 133; engine[0x40u / sizeof(uint32_t)] = 5;
    runtime_observe_phase(engine);
    if (draw_calls != 2 || frame_calls != 2 || synthetic_time != 150 || GetLastError() != 1234) return 1;
    global[0xcc9] = 1; runtime_observe_phase(engine); /* fast playback: never add draws */
    if (draw_calls != 2 || frame_calls != 2 || synthetic_time != 150) return 1;
    global[0xcc9] = 0;
    HANDLE other = CreateThread(NULL, 0, foreign_phase, engine, 0, NULL);
    DWORD code = 1;
    if (!other || WaitForSingleObject(other, 5000) != WAIT_OBJECT_0 || !GetExitCodeThread(other, &code) || code ||
        draw_calls != 2 || frame_calls != 2 || synthetic_time != 150) return 1;
    CloseHandle(other);
    display_table[0x30u / 4u] = (void *)(uintptr_t)fake_draw; /* wrong display vtable */
    value = 166; memcpy(image + 0x34, &value, 4); synthetic_time = 166;
    runtime_observe_phase(engine);
    if (draw_calls != 2 || frame_calls != 2 || synthetic_time != 166) return 1;
    display_table[0x30u / 4u] = (void *)targets.draw;
    synthetic_change_slot = &display_table[0x30u / 4u]; synthetic_replacement = (void *)(uintptr_t)fake_draw;
    runtime_observe_phase(engine); /* a vtable change while waiting must not be invoked */
    if (draw_calls != 2 || frame_calls != 3 || synthetic_time != 183) return 1;
    display_table[0x30u / 4u] = (void *)targets.draw;
    value = 200; memcpy(image + 0x34, &value, 4); synthetic_time = 200;
    synthetic_pause_during_wait = &logic[0x13c];
    runtime_observe_phase(engine); /* pausing during the wait must cancel the extra draw */
    if (draw_calls != 2 || frame_calls != 4 || synthetic_time != 217 || !logic[0x13c]) return 1;
    logic[0x13c] = 1; runtime_observe_phase(engine);
    if (draw_calls != 2 || frame_calls != 4) return 1;
#ifdef KWFPS_NATIVE_RUNTIME_TESTING
    float interpolated;
    uint32_t nan_bits = 0x7fc00000u;
    float not_a_number;
    memcpy(&not_a_number, &nan_bits, sizeof(not_a_number));
    if (!runtime_test_forward_fraction(0.5f, 1, 2, &interpolated) || interpolated != 0.75f ||
        !runtime_test_forward_fraction(1.0f, 1, 2, &interpolated) || interpolated != 1.0f ||
        runtime_test_forward_fraction(-0.1f, 1, 2, &interpolated) ||
        runtime_test_forward_fraction(not_a_number, 1, 2, &interpolated) ||
        runtime_test_forward_fraction(0.5f, 0, 2, &interpolated) ||
        runtime_test_forward_fraction(0.5f, 2, 2, &interpolated)) return 1;
    logic[0x13c] = 0;
    value = 233; memcpy(image + 0x34, &value, 4); synthetic_time = 233;
    runtime_test_post_native = 1;
    engine[0x40u / sizeof(uint32_t)] = 2;
    SetLastError(1234);
    runtime_observe_phase(engine);
    if (draw_calls != 2 || runtime_test_pending_phase != 2 || GetLastError() != 1234) return 1;
    other = CreateThread(NULL, 0, foreign_phase, engine, 0, NULL);
    code = 1;
    if (!other || WaitForSingleObject(other, 5000) != WAIT_OBJECT_0 || !GetExitCodeThread(other, &code) || code ||
        draw_calls != 2 || runtime_test_pending_phase != 2 || runtime_test_pending_thread != GetCurrentThreadId()) return 1;
    CloseHandle(other);
    other = CreateThread(NULL, 0, foreign_post_draw, NULL, 0, NULL);
    code = 1;
    if (!other || WaitForSingleObject(other, 5000) != WAIT_OBJECT_0 || !GetExitCodeThread(other, &code) || code ||
        draw_calls != 2 || runtime_test_pending_phase != 2) return 1;
    CloseHandle(other);
    runtime_test_after_native();
    if (draw_calls != 3 || frame_calls != 5 || runtime_test_pending_phase || synthetic_time != 250 ||
        GetLastError() != 1234) return 1;
    runtime_test_after_native(); /* A normal draw cannot consume the same phase twice. */
    if (draw_calls != 3) return 1;
    runtime_observe_phase(engine);
    engine[0x40u / sizeof(uint32_t)] = 3;
    runtime_observe_phase(engine); /* A skipped native draw must not leave a stale pending phase. */
    runtime_test_after_native();
    if (draw_calls != 3 || runtime_test_pending_phase) return 1;
    runtime_test_post_native = 0;
    runtime_test_sim_guard = 1;
    synthetic_time = 1000;
    engine[0x40u / sizeof(uint32_t)] = 2;
    for (uint32_t i = 1; i <= 32; ++i) {
        value = i + 100; memcpy(logic + 0x38, &value, sizeof(value));
        memcpy(image + 0x34, &synthetic_time, sizeof(synthetic_time));
        runtime_observe_phase(engine);
        synthetic_time += 90;
    }
    if (!runtime_test_guard.blocked) return 1;
    unsigned blocked_draws = draw_calls;
    for (uint32_t i = 33; i <= 64; ++i) {
        value = i + 100; memcpy(logic + 0x38, &value, sizeof(value));
        memcpy(image + 0x34, &synthetic_time, sizeof(synthetic_time));
        runtime_observe_phase(engine);
        synthetic_time += 67;
    }
    if (runtime_test_guard.blocked || draw_calls <= blocked_draws) return 1;
    fps_draw_simulation_guard_reset(&runtime_test_guard);
    runtime_test_guard_staged = 1;
    runtime_test_requested_fps = 60;
    if (!fps_draw_cadence_reset(&runtime_scheduler.cadence, 60)) return 1;
    for (uint32_t i = 1; i <= 32; ++i) {
        value = i + 300; memcpy(logic + 0x38, &value, sizeof(value));
        memcpy(image + 0x34, &synthetic_time, sizeof(synthetic_time));
        runtime_observe_phase(engine);
        synthetic_time += 90;
    }
    if (runtime_test_guard.level != 1 || runtime_test_guard.blocked || runtime_scheduler.cadence.target != 45) return 1;
    for (uint32_t i = 33; i <= 64; ++i) {
        value = i + 300; memcpy(logic + 0x38, &value, sizeof(value));
        memcpy(image + 0x34, &synthetic_time, sizeof(synthetic_time));
        runtime_observe_phase(engine);
        synthetic_time += 90;
    }
    if (runtime_test_guard.level != 2 || !runtime_test_guard.blocked) return 1;
    runtime_test_sim_guard = 0;
    runtime_test_post_native = runtime_test_menu = 1;
    runtime_test_pending_thread = runtime_test_pending_phase = 0;
    logic[0x3c] = 0; value = 9; memcpy(logic + 0x120, &value, sizeof(value));
    unsigned before_menu = draw_calls;
    DWORD before_time = synthetic_time;
    SetLastError(1234); runtime_test_after_native();
    if (draw_calls != before_menu + 1 || synthetic_time != before_time + 17 || GetLastError() != 1234) return 1;
    logic[0x3c] = 1; runtime_test_after_native(); /* Never render a match through the menu path. */
    if (draw_calls != before_menu + 1) return 1;
    runtime_test_menu = 0;
    runtime_test_native_delay = runtime_test_forward_alpha = 1;
    fps_draw_bridge_test_native_targets((uintptr_t)fake_native_getter, (uintptr_t)fake_native_getter, NULL);
    unsigned char native_engine[0x4c] = {0};
    u8 *native_engine_ptr = native_engine;
    memcpy(image + 0x1c, &native_engine_ptr, sizeof(native_engine_ptr));
    runtime_game.timing.game_engine_pointer = 0x1c;
    value = 3; memcpy(logic + 0x120, &value, sizeof(value));
    value = 1; memcpy(logic + 0x38, &value, sizeof(value));
    float native_alpha = 0.5f; memcpy(native_engine + 0x48, &native_alpha, sizeof(native_alpha));
    runtime_test_pending_phase = 2; runtime_test_pending_thread = GetCurrentThreadId();
    memcpy(image + 0x34, &synthetic_time, sizeof(synthetic_time));
    SetLastError(1234); runtime_test_before_native();
    if (!runtime_test_native_ready || fps_draw_bridge_can_begin(GetCurrentThreadId()) || GetLastError() != 1234) return 1;
    fps_draw_bridge_test_native_end();
    unsigned before_delayed = draw_calls;
    runtime_test_after_native();
    if (runtime_test_native_ready || draw_calls != before_delayed + 1 || GetLastError() != 1234) return 1;
    native_alpha = 0.3f; memcpy(native_engine + 0x48, &native_alpha, sizeof(native_alpha));
    runtime_test_pending_phase = 2; runtime_test_pending_thread = GetCurrentThreadId();
    runtime_test_before_native(); runtime_test_after_native();
    if (runtime_test_native_ready || draw_calls != before_delayed + 1) return 1;
    runtime_test_native_delay = 0;
#endif
    runtime_active = 0;
    if (fps_draw_runtime_activate() != KWF_ERROR || fps_draw_runtime_prepare(NULL, NULL, 60, 1u << 3, 1) != KWF_UNSUPPORTED)
        return 1;
    puts("PASS native draw runtime simulated extra draw, state gates and last-error preservation");
    return 0;
}
