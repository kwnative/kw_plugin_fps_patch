/* SPDX-FileCopyrightText: 2026 N.Leiten
 * SPDX-License-Identifier: LicenseRef-KW-Game-Plugin */
#include "draw_native_runtime.h"
#ifdef KWFPS_NATIVE_RUNTIME_TESTING
#include "draw_camera_bridge.h"
#include "draw_camera_motion.h"
#endif
#include "draw_native_scheduler.h"
#ifdef KWFPS_NATIVE_RUNTIME_TESTING
static uint32_t runtime_default_mode, runtime_default_guard, runtime_default_diagnostics;
#include "draw_simulation_guard.h"
#endif
#include <kwengine/hook_context.h>
#include <mmsystem.h>
#include <stdlib.h>

typedef uint32_t (__attribute__((thiscall)) *runtime_draw_fn)(void *);
typedef uint32_t (__attribute__((thiscall)) *runtime_frame_fn)(void *);
static struct fps_draw_native_plan runtime_plan;
static struct fps_draw_native_scheduler runtime_scheduler;
static const struct kwf_context *runtime_context;
static GameLayout runtime_game;
static struct fps_draw_only_layout runtime_layout;
static LARGE_INTEGER runtime_frequency;
static uint32_t runtime_mode_mask, runtime_prepared, runtime_active;
#ifdef KWFPS_NATIVE_RUNTIME_TESTING
static uint32_t runtime_test_draws;
static struct fps_camera_cadence runtime_camera_cadence;
static uint32_t runtime_test_phase;
static uint32_t runtime_test_post_native, runtime_test_pending_phase;
static DWORD runtime_test_pending_thread;
static volatile LONG runtime_test_phase_owner;
static uint32_t runtime_test_fault_reported, runtime_test_skipped;
static uint32_t runtime_test_motion_trace, runtime_test_forward_alpha;
static uint32_t runtime_test_native_delay, runtime_test_native_ready;
static uint32_t runtime_test_clock_trace;
static uint32_t runtime_test_tilt;
static uint32_t runtime_test_camera;
static uint32_t runtime_test_native_draws;
static uint32_t runtime_test_sim_guard;
static uint32_t runtime_test_mode_trace, runtime_test_mode_valid, runtime_test_mode_last, runtime_test_active_last;
static uint32_t runtime_test_paused_last;
static uint32_t runtime_test_menu, runtime_test_menu_draws, runtime_test_menu_reported;
static struct fps_draw_estimator runtime_test_menu_estimator;
struct runtime_test_track { uintptr_t object; uint32_t samples, client, alpha; };
static struct runtime_test_track runtime_test_tracks[8];
static uint32_t runtime_test_guard_tolerance = 115u;
static uint32_t runtime_test_guard_staged, runtime_test_requested_fps;
static struct fps_draw_simulation_guard runtime_test_guard;
static int runtime_test_forward_fraction(float native_alpha, uint32_t numerator, uint32_t denominator, float *result)
{
    if (!result || !(native_alpha >= 0.0f && native_alpha <= 1.0f) || !numerator || numerator >= denominator) return 0;
    float alpha = native_alpha + 0.5f * (float)numerator / (float)denominator;
    *result = alpha > 1.0f ? 1.0f : alpha;
    return 1;
}
#endif
static uintptr_t runtime_logic_global __attribute__((used)), runtime_continue __attribute__((used));
static uintptr_t runtime_draw_hook;

void fps_draw_runtime_select_default(BOOL stall_guard, BOOL diagnostics)
{
#ifdef KWFPS_NATIVE_RUNTIME_TESTING
    runtime_default_mode = 1;
    runtime_default_guard = stall_guard != 0;
    runtime_default_diagnostics = diagnostics != 0;
    fps_draw_bridge_use_default_config();
#else
    (void)stall_guard;
    (void)diagnostics;
#endif
}

#define RUNTIME_S1(x) #x
#define RUNTIME_S(x) RUNTIME_S1(x)
#define RUNTIME_SYMBOL(x) RUNTIME_S(__USER_LABEL_PREFIX__) #x

static int runtime_readable(const void *address, size_t size)
{
    MEMORY_BASIC_INFORMATION info;
    uintptr_t start = (uintptr_t)address;
    if (!start || !size || start > UINTPTR_MAX - size || !VirtualQuery(address, &info, sizeof(info)) ||
        info.State != MEM_COMMIT || (info.Protect & (PAGE_NOACCESS | PAGE_GUARD))) return 0;
    uintptr_t base = (uintptr_t)info.BaseAddress;
    return start >= base && size <= info.RegionSize && start - base <= info.RegionSize - size;
}
static int runtime_executable(const void *address)
{
    MEMORY_BASIC_INFORMATION info;
    if (!address || !VirtualQuery(address, &info, sizeof(info)) || info.State != MEM_COMMIT ||
        (info.Protect & (PAGE_NOACCESS | PAGE_GUARD))) return 0;
    DWORD protect = info.Protect & 0xffu;
    return protect == PAGE_EXECUTE || protect == PAGE_EXECUTE_READ || protect == PAGE_EXECUTE_READWRITE ||
           protect == PAGE_EXECUTE_WRITECOPY;
}
static uint32_t runtime_now(void *unused) { (void)unused; return timeGetTime(); }
static void runtime_wait(void *unused, uint32_t milliseconds) { (void)unused; Sleep(milliseconds); }
#ifdef KWFPS_NATIVE_RUNTIME_TESTING
static unsigned runtime_camera_parts(void)
{
    if (!runtime_active || (runtime_test_sim_guard && runtime_test_guard.blocked)) return 1u;
    const u8 *logic = *(const u8 **)(uintptr_t)runtime_logic_global;
    if (!runtime_readable(logic, 0x140u) || logic[0x3cu] != 1u || logic[0x13cu]) return 1u;
    uint32_t mode = load_u32(logic + 0x120u);
    if (mode >= 32u || !(runtime_mode_mask & (1u << mode))) return 1u;
    struct fps_draw_cadence cadence = runtime_scheduler.cadence;
    return fps_camera_cadence_parts(&runtime_camera_cadence, 1u + fps_draw_cadence_next(&cadence));
}
#endif

static int runtime_client_frame(uint32_t *frame)
{
    void *client = *(void **)game_address(&runtime_game, runtime_game.timing.game_client_pointer);
    if (!frame || !runtime_readable(client, sizeof(void *))) return 0;
    void **table = *(void ***)client;
    if (!runtime_readable(table, 0x7cu) || !runtime_executable(table[0x78u / 4u])) return 0;
    uintptr_t getter = (uintptr_t)table[0x78u / 4u];
    if (getter < runtime_context->game_image || getter - runtime_context->game_image >= runtime_context->game_image_size) return 0;
    *frame = ((runtime_frame_fn)table[0x78u / 4u])(client);
    return 1;
}

static void runtime_render_phase(uint32_t phase)
{
    struct kwengine_hook_context saved;
    kwengine_hook_context_save(&saved);
    if (!runtime_active) goto done;
    if (fps_draw_bridge_faulted()) {
#ifdef KWFPS_NATIVE_RUNTIME_TESTING
        if (!runtime_test_fault_reported && runtime_context && runtime_context->host && runtime_context->host->log) {
            char message[96];
            wsprintfA(message, "NATIVE_RUNTIME fault_flags=%u", fps_draw_bridge_test_faults());
            runtime_context->host->log(runtime_context->owner, message);
            runtime_test_fault_reported = 1;
        }
#endif
        goto done;
    }
    if (phase != 2u && phase != 5u) goto done;
#ifdef KWFPS_NATIVE_RUNTIME_TESTING
    if (runtime_test_phase && phase != runtime_test_phase) goto done;
    if (runtime_test_native_delay && !runtime_test_native_ready) goto done;
#endif
    DWORD thread = GetCurrentThreadId();
    if (!fps_draw_bridge_can_begin(thread)) goto done;
    u8 *logic = *(u8 **)(uintptr_t)runtime_logic_global;
    if (!runtime_readable(logic, 0x140u) || logic[0x3cu] != 1u || logic[0x13cu]) goto done;
    uint32_t mode = load_u32(logic + 0x120u), frame = load_u32(logic + 0x38u);
    if (mode >= 32u || !(runtime_mode_mask & (1u << mode)) || !frame) goto done;
    u8 *global = *(u8 **)game_address(&runtime_game, runtime_game.timing.global_data_pointer);
    if (!runtime_readable(global, 0xccau) || global[0xcc9u]) goto done;
    float scale = *(const volatile float *)game_address(&runtime_game, runtime_game.pacing.network_scale);
    float logic_ms = *(const volatile float *)game_address(&runtime_game, runtime_game.pacing.milliseconds_per_logic_frame);
    uint32_t client_fps = *(const volatile uint32_t *)game_address(&runtime_game, runtime_game.timing.client_fps);
    uint32_t logic_fps = *(const volatile uint32_t *)game_address(&runtime_game, runtime_game.timing.logic_fps);
    int limiter = *(const volatile u8 *)game_address(&runtime_game, runtime_game.pacing.enforce_limit_flag);
#ifdef KWFPS_NATIVE_RUNTIME_TESTING
    if (runtime_test_sim_guard) {
        if (!limiter || client_fps != 30u || logic_fps != 15u || !(scale >= 0.5f && scale <= 1.0f) ||
            !(logic_ms >= 40.0f && logic_ms <= 100.0f)) {
            fps_draw_simulation_guard_reset(&runtime_test_guard);
            goto done;
        }
        unsigned was_blocked = runtime_test_guard.blocked, old_level = runtime_test_guard.level;
        uint32_t expected_ms = (uint32_t)(logic_ms / scale + 0.5f);
        unsigned max_level = runtime_test_guard_staged ? (runtime_test_requested_fps - 30u) / 15u : 1u;
        int permit = fps_draw_simulation_guard_sample(&runtime_test_guard, frame, runtime_now(NULL), expected_ms,
                                                      runtime_test_guard_tolerance, max_level);
        if ((!runtime_default_mode || runtime_default_diagnostics) &&
            (was_blocked != runtime_test_guard.blocked || old_level != runtime_test_guard.level) &&
            runtime_context->host && runtime_context->host->log) {
            char message[96];
            wsprintfA(message, "NATIVE_RUNTIME simulation_guard blocked=%u level=%u frame=%lu", runtime_test_guard.blocked,
                      runtime_test_guard.level, (unsigned long)frame);
            runtime_context->host->log(runtime_context->owner, message);
        }
        if (!permit) goto done;
        if (runtime_test_guard_staged) {
            uint32_t desired = runtime_test_requested_fps - runtime_test_guard.level * 15u;
            if (runtime_scheduler.cadence.target != desired && !fps_draw_cadence_reset(&runtime_scheduler.cadence, desired))
                goto done;
        }
    }
#endif
    struct fps_draw_interval interval;
    if (!fps_draw_scheduler_interval(&runtime_scheduler, &interval, limiter, client_fps, logic_fps, scale, logic_ms)) goto done;
    uint32_t previous = *(const volatile uint32_t *)game_address(&runtime_game, runtime_game.pacing.previous_frame_time_ms);
    while (interval.next < interval.slots) {
        void *display = *(void **)game_address(&runtime_game, runtime_layout.display_global);
        if (!runtime_readable(display, sizeof(void *))) break;
        void **table = *(void ***)display;
        if (!runtime_readable(table, 0x34u) || (uintptr_t)table[0x30u / 4u] != runtime_draw_hook ||
            !runtime_executable(table[0x30u / 4u])) break;
        uint32_t client_frame;
        if (!runtime_client_frame(&client_frame)) break;
        if (!fps_draw_bridge_can_begin(thread)) break;
        uint64_t estimate = fps_draw_bridge_estimate();
        enum fps_draw_wait_result wait_result = fps_draw_scheduler_wait(&runtime_scheduler, &interval, previous, estimate, 5u,
                                                                        runtime_now, runtime_wait, NULL);
        if (wait_result != FPS_DRAW_READY) {
#ifdef KWFPS_NATIVE_RUNTIME_TESTING
            if (++runtime_test_skipped % 512u == 0 && runtime_context && runtime_context->host && runtime_context->host->log) {
                char message[96];
                wsprintfA(message, "NATIVE_RUNTIME skipped=%lu frame=%lu reason=%u", (unsigned long)runtime_test_skipped,
                          (unsigned long)frame, (unsigned)wait_result);
                runtime_context->host->log(runtime_context->owner, message);
                if (runtime_test_camera && (!runtime_default_mode || runtime_default_diagnostics)) {
                    struct fps_camera_diagnostics d;
                    fps_camera_bridge_diagnostics(&d);
                    char detail[224];
                    wsprintfA(detail, "NATIVE_CAMERA_DIAG split_scroll=%lu split_zoom=%lu drain_scroll=%lu drain_zoom=%lu cancel=%lu extra_calls=%lu extra_pending=%lu extra_wrong_thread=%lu parts=%u",
                              (unsigned long)d.scroll_split, (unsigned long)d.zoom_split, (unsigned long)d.native_scroll_drain,
                              (unsigned long)d.native_zoom_drain, (unsigned long)d.cancelled_pending, (unsigned long)d.extra_calls,
                              (unsigned long)d.extra_pending, (unsigned long)d.extra_wrong_thread, runtime_camera_parts());
                    runtime_context->host->log(runtime_context->owner, detail);
                }
            }
#endif
            break;
        }
        /* The wait yields to the OS. Do not render a stale match or display if
         * another thread changes either while this thread is waiting. */
        if (*(u8 **)(uintptr_t)runtime_logic_global != logic || !runtime_readable(logic, 0x140u) ||
            logic[0x3cu] != 1u || logic[0x13cu] || load_u32(logic + 0x120u) != mode ||
            load_u32(logic + 0x38u) != frame ||
            *(u8 **)game_address(&runtime_game, runtime_game.timing.global_data_pointer) != global ||
            !runtime_readable(global, 0xccau) || global[0xcc9u] ||
            *(void **)game_address(&runtime_game, runtime_layout.display_global) != display ||
            !runtime_readable(display, sizeof(void *)) || *(void ***)display != table || !runtime_readable(table, 0x34u) ||
            (uintptr_t)table[0x30u / 4u] != runtime_draw_hook) break;
        uint32_t numerator = interval.next, denominator = interval.slots + 1u;
        float alpha = (phase == 2u ? 0.0f : 0.5f) + 0.5f * (float)numerator / (float)denominator;
#ifdef KWFPS_NATIVE_RUNTIME_TESTING
        if (runtime_test_forward_alpha) {
            const u8 *native_engine = *(const u8 **)game_address(&runtime_game, runtime_game.timing.game_engine_pointer);
            if (!runtime_readable(native_engine, 0x4cu)) break;
            float native_alpha = *(const volatile float *)(native_engine + 0x48u);
            if (runtime_test_native_delay) {
                if (!fps_draw_delayed_alpha(native_alpha, runtime_test_requested_fps, numerator, denominator, &alpha)) break;
            } else if (!runtime_test_forward_fraction(native_alpha, numerator, denominator, &alpha)) break;
        }
        if (runtime_test_motion_trace && runtime_test_draws % 128u == 0 && runtime_context->host && runtime_context->host->log) {
            const u8 *native_engine = *(const u8 **)game_address(&runtime_game, runtime_game.timing.game_engine_pointer);
            if (runtime_readable(native_engine, 0x4cu)) {
                float native_alpha = *(const volatile float *)(native_engine + 0x48u);
                if (native_alpha >= 0.0f && native_alpha <= 1.0f) {
                    char message[128];
                    wsprintfA(message, "NATIVE_RUNTIME motion frame=%lu phase=%lu native_alpha_milli=%lu extra_alpha_milli=%lu",
                              (unsigned long)frame, (unsigned long)phase, (unsigned long)(native_alpha * 1000.0f),
                              (unsigned long)(alpha * 1000.0f));
                    runtime_context->host->log(runtime_context->owner, message);
                }
            }
        }
#endif
        LARGE_INTEGER begin, end;
        int timed = QueryPerformanceCounter(&begin) != 0;
        if (!fps_draw_bridge_begin(thread, client_frame, frame, alpha, numerator, denominator)) break;
#ifdef KWFPS_NATIVE_RUNTIME_TESTING
        if (runtime_test_camera) fps_camera_bridge_before_extra();
#endif
        (void)((runtime_draw_fn)table[0x30u / 4u])(display);
        fps_draw_bridge_end();
#ifdef KWFPS_NATIVE_RUNTIME_TESTING
        if (++runtime_test_draws % 256u == 0 && (!runtime_default_mode || runtime_default_diagnostics)) {
            char message[96];
            wsprintfA(message, "NATIVE_RUNTIME extra_draws=%lu frame=%lu fault=%u", (unsigned long)runtime_test_draws,
                      (unsigned long)frame, fps_draw_bridge_faulted() ? 1u : 0u);
            runtime_context->host->log(runtime_context->owner, message);
            if (runtime_test_tilt) {
                uint32_t stored, reused, missed;
                fps_draw_bridge_test_tilt_counts(&stored, &reused, &missed);
                wsprintfA(message, "NATIVE_TILT stored=%lu reused=%lu missed=%lu", (unsigned long)stored,
                          (unsigned long)reused, (unsigned long)missed);
                runtime_context->host->log(runtime_context->owner, message);
            }
            if (runtime_test_camera) {
                uint32_t scroll_count, zoom_count, extra_count;
                fps_camera_bridge_counts(&scroll_count, &zoom_count, &extra_count);
                wsprintfA(message, "NATIVE_CAMERA scroll=%lu zoom=%lu zoom_entries=%lu extra_steps=%lu", (unsigned long)scroll_count,
                          (unsigned long)zoom_count, (unsigned long)fps_camera_bridge_zoom_entries(), (unsigned long)extra_count);
                runtime_context->host->log(runtime_context->owner, message);
                struct fps_camera_diagnostics d;
                fps_camera_bridge_diagnostics(&d);
                char detail[224];
                wsprintfA(detail, "NATIVE_CAMERA_DIAG split_scroll=%lu split_zoom=%lu drain_scroll=%lu drain_zoom=%lu cancel=%lu extra_calls=%lu extra_pending=%lu extra_wrong_thread=%lu parts=%u",
                          (unsigned long)d.scroll_split, (unsigned long)d.zoom_split, (unsigned long)d.native_scroll_drain,
                          (unsigned long)d.native_zoom_drain, (unsigned long)d.cancelled_pending, (unsigned long)d.extra_calls,
                          (unsigned long)d.extra_pending, (unsigned long)d.extra_wrong_thread, runtime_camera_parts());
                runtime_context->host->log(runtime_context->owner, detail);
            }
        }
#endif
        if (timed && QueryPerformanceCounter(&end) && end.QuadPart > begin.QuadPart)
            fps_draw_bridge_sample((uint64_t)(end.QuadPart - begin.QuadPart));
        if (fps_draw_bridge_faulted()) break;
    }
done:
    kwengine_hook_context_restore(&saved);
}

#ifdef KWFPS_NATIVE_RUNTIME_TESTING
static void runtime_test_before_native(void)
{
    struct kwengine_hook_context saved;
    kwengine_hook_context_save(&saved);
    runtime_test_native_ready = 0;
    DWORD thread = GetCurrentThreadId();
    uint32_t phase = runtime_test_pending_thread == thread ? runtime_test_pending_phase : 0;
    if (!runtime_test_native_delay || !runtime_active || (phase != 2u && phase != 5u) ||
        !fps_draw_bridge_can_begin(thread)) goto done;
    const u8 *logic = *(const u8 **)(uintptr_t)runtime_logic_global;
    if (!runtime_readable(logic, 0x140u) || logic[0x3cu] != 1u || logic[0x13cu]) goto done;
    uint32_t mode = load_u32(logic + 0x120u), frame = load_u32(logic + 0x38u);
    if (mode >= 32u || !(runtime_mode_mask & (1u << mode)) || !frame) goto done;
    const u8 *global = *(const u8 **)game_address(&runtime_game, runtime_game.timing.global_data_pointer);
    if (!runtime_readable(global, 0xccau) || global[0xcc9u] ||
        *(const volatile uint32_t *)game_address(&runtime_game, runtime_game.timing.client_fps) != 30u ||
        *(const volatile uint32_t *)game_address(&runtime_game, runtime_game.timing.logic_fps) != 15u) goto done;
    const u8 *native_engine = *(const u8 **)game_address(&runtime_game, runtime_game.timing.game_engine_pointer);
    if (!runtime_readable(native_engine, 0x4cu)) goto done;
    float native_alpha = *(const volatile float *)(native_engine + 0x48u);
    if ((phase == 2u && !(native_alpha >= 0.49f && native_alpha <= 0.51f)) ||
        (phase == 5u && !(native_alpha >= 0.99f && native_alpha <= 1.0f))) goto done;
    uint32_t client_frame;
    if (!runtime_client_frame(&client_frame)) goto done;
    float delayed_alpha;
    if (!fps_draw_delayed_alpha(native_alpha, runtime_test_requested_fps, 0, 1, &delayed_alpha)) goto done;
    runtime_test_native_ready = fps_draw_bridge_test_native_begin(thread, client_frame, frame, delayed_alpha);
    if (runtime_test_native_ready && ++runtime_test_native_draws % 256u == 0 && (!runtime_default_mode || runtime_default_diagnostics) && runtime_context->host && runtime_context->host->log) {
        char message[96];
        wsprintfA(message, "NATIVE_RUNTIME normal_interpolated=%lu frame=%lu", (unsigned long)runtime_test_native_draws,
                  (unsigned long)frame);
        runtime_context->host->log(runtime_context->owner, message);
    }
done:
    kwengine_hook_context_restore(&saved);
}

static void runtime_test_trace_clock(uint32_t extra, uint32_t frames, uint32_t step, uint32_t delta,
                                     uint32_t debt, uint32_t accumulator)
{
    static unsigned count;
    static struct { uint64_t ticks; uint32_t frame, extra, delta, debt, accumulator; } samples[120];
    if (!runtime_test_clock_trace) return;
    const u8 *logic = *(const u8 **)(uintptr_t)runtime_logic_global;
    if (count >= 120u || !runtime_readable(logic, 0x3cu) || load_u32(logic + 0x38u) < 300u ||
        !runtime_context || !runtime_context->host || !runtime_context->host->log) return;
    LARGE_INTEGER ticks;
    if (!QueryPerformanceCounter(&ticks)) return;
    samples[count].ticks = (uint64_t)ticks.QuadPart;
    samples[count].frame = load_u32(logic + 0x38u);
    samples[count].extra = extra;
    samples[count].delta = delta;
    samples[count].debt = debt;
    samples[count].accumulator = accumulator;
    if (++count == 120u) {
        for (unsigned i = 0; i < count; ++i) {
            uint64_t elapsed_us = (samples[i].ticks - samples[0].ticks) * 1000000u / (uint64_t)runtime_frequency.QuadPart;
            char message[192];
            wsprintfA(message, "NATIVE_CLOCK_QPC us=%lu frame=%lu pass=%s delta=%lu debt=%lu before=%lu",
                      (unsigned long)elapsed_us, (unsigned long)samples[i].frame, samples[i].extra ? "extra" : "normal",
                      (unsigned long)samples[i].delta, (unsigned long)samples[i].debt, (unsigned long)samples[i].accumulator);
            runtime_context->host->log(runtime_context->owner, message);
        }
    }
    (void)frames;
    (void)step;
}

static void runtime_test_trace_position(uintptr_t object, uint32_t client_frame, uint32_t logic_frame, uint32_t alpha_bits, uint32_t pass_kind,
                                        const float *native_position, const float *extra_position)
{
    if (!object) return;
    struct runtime_test_track *track = NULL, *empty = NULL;
    for (unsigned i = 0; i < sizeof(runtime_test_tracks) / sizeof(runtime_test_tracks[0]); ++i) {
        if (runtime_test_tracks[i].object == object) { track = &runtime_test_tracks[i]; break; }
        if (!runtime_test_tracks[i].object && !empty) empty = &runtime_test_tracks[i];
    }
    if (!track) track = empty;
    if (!track || track->samples >= 64u) return;
    struct kwengine_hook_context saved;
    kwengine_hook_context_save(&saved);
    float native[3], extra[3], alpha;
    memcpy(native, native_position, sizeof(native)); memcpy(extra, extra_position, sizeof(extra));
    memcpy(&alpha, &alpha_bits, sizeof(alpha));
    float difference = 0.0f;
    for (unsigned i = 0; i < 3; ++i) {
        if (!(native[i] >= -50000.0f && native[i] <= 50000.0f && extra[i] >= -50000.0f && extra[i] <= 50000.0f)) goto done;
        float d = extra[i] - native[i]; difference += d < 0.0f ? -d : d;
    }
    if (!track->object && difference < 0.02f) goto done;
    if (track->samples && track->client == client_frame && track->alpha == alpha_bits) goto done;
    if (!(alpha >= 0.0f && alpha <= 1.0f) || !runtime_context || !runtime_context->host || !runtime_context->host->log) goto done;
    track->object = object; track->client = client_frame; track->alpha = alpha_bits;
    char message[256];
    wsprintfA(message, "NATIVE_POSITION object=%08lx client=%lu logic=%lu alpha=%lu pass=%s native=%ld,%ld,%ld extra=%ld,%ld,%ld",
              (unsigned long)object, (unsigned long)client_frame, (unsigned long)logic_frame, (unsigned long)(alpha * 1000.0f),
              pass_kind ? "extra" : "normal",
              (long)(native[0] * 1000.0f), (long)(native[1] * 1000.0f), (long)(native[2] * 1000.0f),
              (long)(extra[0] * 1000.0f), (long)(extra[1] * 1000.0f), (long)(extra[2] * 1000.0f));
    runtime_context->host->log(runtime_context->owner, message);
    ++track->samples;
done:
    kwengine_hook_context_restore(&saved);
}

static void runtime_test_menu_report(unsigned reason)
{
    if (runtime_default_mode && !runtime_default_diagnostics) return;
    if (reason >= 32u || (runtime_test_menu_reported & (1u << reason)) || !runtime_context ||
        !runtime_context->host || !runtime_context->host->log) return;
    runtime_test_menu_reported |= 1u << reason;
    char message[80];
    wsprintfA(message, "NATIVE_RUNTIME menu_skip_reason=%u", reason);
    runtime_context->host->log(runtime_context->owner, message);
}
static void runtime_test_render_menu(void)
{
    if (!runtime_test_menu || !runtime_active || !runtime_logic_global || fps_draw_bridge_faulted()) return;
    const u8 *logic = *(const u8 **)(uintptr_t)runtime_logic_global;
    if (!runtime_readable(logic, 0x140u) || load_u32(logic + 0x120u) != 9u || logic[0x3cu] || logic[0x13cu]) return;
    DWORD thread = GetCurrentThreadId();
    if (!fps_draw_bridge_can_begin(thread)) { runtime_test_menu_report(1); return; }
    void *display = *(void **)game_address(&runtime_game, runtime_layout.display_global);
    if (!runtime_readable(display, sizeof(void *))) { runtime_test_menu_report(2); return; }
    void **table = *(void ***)display;
    if (!runtime_readable(table, 0x34u) || (uintptr_t)table[0x30u / 4u] != runtime_draw_hook) {
        runtime_test_menu_report(3); return;
    }
    uint32_t client_frame;
    if (!runtime_client_frame(&client_frame)) { runtime_test_menu_report(4); return; }
    if (runtime_scheduler.cadence.target != runtime_test_requested_fps &&
        !fps_draw_cadence_reset(&runtime_scheduler.cadence, runtime_test_requested_fps)) return;
    struct fps_draw_interval interval;
    if (!fps_draw_scheduler_interval(&runtime_scheduler, &interval, 1, 30, 15, 1.0f, 66.0f)) return;
    uint32_t previous = runtime_now(NULL);
    while (interval.next < interval.slots) {
        uint64_t estimate = runtime_test_menu_estimator.valid ? runtime_test_menu_estimator.ticks : 0;
        enum fps_draw_wait_result wait_result = fps_draw_scheduler_wait(&runtime_scheduler, &interval, previous, estimate, 5u,
                                                                        runtime_now, runtime_wait, NULL);
        if (wait_result != FPS_DRAW_READY) { runtime_test_menu_report(8u + (unsigned)wait_result); break; }
        if (*(const u8 **)(uintptr_t)runtime_logic_global != logic || !runtime_readable(logic, 0x140u) ||
            load_u32(logic + 0x120u) != 9u || logic[0x3cu] || logic[0x13cu] ||
            *(void **)game_address(&runtime_game, runtime_layout.display_global) != display ||
            !runtime_readable(display, sizeof(void *)) || *(void ***)display != table || !runtime_readable(table, 0x34u) ||
            (uintptr_t)table[0x30u / 4u] != runtime_draw_hook) break;
        uint32_t numerator = interval.next, denominator = interval.slots + 1u;
        LARGE_INTEGER begin, end;
        int timed = QueryPerformanceCounter(&begin) != 0;
        if (!fps_draw_bridge_begin(thread, client_frame, 0, 0.5f, numerator, denominator)) { runtime_test_menu_report(5); break; }
        fps_draw_bridge_test_menu_draw();
        (void)((runtime_draw_fn)table[0x30u / 4u])(display);
        fps_draw_bridge_end();
        if (timed && QueryPerformanceCounter(&end) && end.QuadPart > begin.QuadPart)
            fps_draw_estimator_sample(&runtime_test_menu_estimator, (uint64_t)(end.QuadPart - begin.QuadPart));
        if (++runtime_test_menu_draws % 256u == 0 && (!runtime_default_mode || runtime_default_diagnostics) && runtime_context->host && runtime_context->host->log) {
            char message[80];
            wsprintfA(message, "NATIVE_RUNTIME menu_extra_draws=%lu", (unsigned long)runtime_test_menu_draws);
            runtime_context->host->log(runtime_context->owner, message);
        }
        if (fps_draw_bridge_faulted()) break;
    }
}

static void runtime_test_after_native(void)
{
    struct kwengine_hook_context saved;
    kwengine_hook_context_save(&saved);
    if (runtime_test_mode_trace && runtime_active && runtime_logic_global && runtime_context &&
        runtime_context->host && runtime_context->host->log) {
        const u8 *logic = *(const u8 **)(uintptr_t)runtime_logic_global;
        if (runtime_readable(logic, 0x140u)) {
            uint32_t mode = load_u32(logic + 0x120u), active = logic[0x3cu], paused = logic[0x13cu];
            if (!runtime_test_mode_valid || mode != runtime_test_mode_last || active != runtime_test_active_last ||
                paused != runtime_test_paused_last) {
                char message[128];
                wsprintfA(message, "NATIVE_RUNTIME mode=%lu active=%lu paused=%lu frame=%lu client_fps=%lu logic_fps=%lu",
                          (unsigned long)mode, (unsigned long)active, (unsigned long)paused,
                          (unsigned long)load_u32(logic + 0x38u),
                          (unsigned long)load_u32(game_address(&runtime_game, runtime_game.timing.client_fps)),
                          (unsigned long)load_u32(game_address(&runtime_game, runtime_game.timing.logic_fps)));
                runtime_context->host->log(runtime_context->owner, message);
                runtime_test_mode_valid = 1; runtime_test_mode_last = mode; runtime_test_active_last = active;
                runtime_test_paused_last = paused;
            }
        }
    }
    if (runtime_test_pending_thread == GetCurrentThreadId()) {
        uint32_t phase = runtime_test_pending_phase;
        runtime_test_pending_phase = 0;
        runtime_test_pending_thread = 0;
        if (phase) {
            const uint32_t previous_draws = runtime_test_draws;
            const int observe_camera = runtime_test_camera && runtime_test_native_ready;
            runtime_render_phase(phase);
            if (observe_camera) fps_camera_cadence_sample(&runtime_camera_cadence, runtime_test_draws - previous_draws);
        }
        runtime_test_native_ready = 0;
        if (runtime_test_menu) runtime_test_render_menu();
    } else if (!runtime_test_pending_thread) runtime_test_render_menu();
    kwengine_hook_context_restore(&saved);
}
#endif

static void __attribute__((used, noinline)) runtime_observe_phase(const uint32_t *engine)
{
    if (!engine) return;
    uint32_t phase = engine[0x40u / sizeof(uint32_t)];
#ifdef KWFPS_NATIVE_RUNTIME_TESTING
    if (runtime_test_post_native) {
        struct kwengine_hook_context saved;
        kwengine_hook_context_save(&saved);
        DWORD thread = GetCurrentThreadId();
        if (runtime_active && fps_draw_bridge_faulted()) {
            runtime_render_phase(phase);
            kwengine_hook_context_restore(&saved);
            return;
        }
        LONG owner = runtime_test_phase_owner;
        if (!owner && runtime_active && (phase == 2u || phase == 5u) && fps_draw_bridge_can_begin(thread))
            owner = InterlockedCompareExchange(&runtime_test_phase_owner, (LONG)thread, 0);
        if (!owner) owner = runtime_test_phase_owner;
        if ((DWORD)owner == thread && runtime_active && (phase == 2u || phase == 5u) &&
            fps_draw_bridge_can_begin(thread)) {
            runtime_test_pending_phase = phase;
            runtime_test_pending_thread = thread;
        } else if (runtime_test_pending_thread == thread) {
            runtime_test_pending_phase = 0;
            runtime_test_pending_thread = 0;
        }
        kwengine_hook_context_restore(&saved);
        return;
    }
#endif
    runtime_render_phase(phase);
}

static void __attribute__((naked)) runtime_phase_entry(void)
{
    __asm__ volatile("pushfl\n\tpushal\n\tpushl %ebp\n\tcall " RUNTIME_SYMBOL(runtime_observe_phase) "\n\taddl $4,%esp\n\t"
                     "popal\n\tpopfl\n\tincl 0x40(%ebp)\n\tmovl " RUNTIME_SYMBOL(runtime_logic_global) ",%ecx\n\t"
                     "movl (%ecx),%ecx\n\tjmp *" RUNTIME_SYMBOL(runtime_continue) "\n\t");
}

uint32_t fps_draw_runtime_prepare(const struct kwf_context *context, const GameLayout *game, uint32_t target_fps,
                                   uint32_t mode_mask, uint32_t accepted_draw_target)
{
#ifdef KWFPS_NATIVE_RUNTIME_TESTING
    u32 native_matrix_entry = 0, tilt_call = 0, tilt_target = 0;
    struct fps_draw_camera_layout camera = {0};
#endif
    if (runtime_prepared || !context || context->role != KWF_ROLE_RENDERED || !game || !game->module ||
        context->game_image != (uintptr_t)game->module || context->game_image_size != game->pe_size_of_image || !mode_mask ||
        (mode_mask & ~((1u << 0) | (1u << 1) | (1u << 2) | (1u << 3) | (1u << 5))) || !accepted_draw_target ||
        !fps_draw_only_resolve(game, &runtime_layout) || !QueryPerformanceFrequency(&runtime_frequency) ||
        runtime_frequency.QuadPart <= 0 || !fps_draw_scheduler_init(&runtime_scheduler, target_fps, (uint64_t)runtime_frequency.QuadPart))
        return KWF_UNSUPPORTED;
    runtime_context = context; runtime_game = *game; runtime_mode_mask = mode_mask;
#ifdef KWFPS_NATIVE_RUNTIME_TESTING
    runtime_test_requested_fps = target_fps;
    if (runtime_default_mode) {
        runtime_test_post_native = runtime_test_forward_alpha = runtime_test_native_delay = 1;
        runtime_test_menu = runtime_test_tilt = runtime_test_camera = 1;
        runtime_test_sim_guard = runtime_default_guard;
        runtime_test_guard_tolerance = 108;
        fps_draw_bridge_test_post_draw(runtime_test_after_native);
    } else
    {
        char requested[4];
        DWORD size = GetEnvironmentVariableA("KWFPS_TEST_DRAW_PHASE", requested, sizeof(requested));
        if (size) {
            if (size != 1 || (requested[0] != '2' && requested[0] != '5')) return KWF_UNSUPPORTED;
            runtime_test_phase = (uint32_t)(requested[0] - '0');
        }
        size = GetEnvironmentVariableA("KWFPS_TEST_POST_NATIVE", requested, sizeof(requested));
        if (size) {
            if (size != 1 || (requested[0] != '0' && requested[0] != '1')) return KWF_UNSUPPORTED;
            runtime_test_post_native = requested[0] == '1';
            if (runtime_test_post_native) fps_draw_bridge_test_post_draw(runtime_test_after_native);
        }
        size = GetEnvironmentVariableA("KWFPS_TEST_MOTION_TRACE", requested, sizeof(requested));
        if (size) {
            if (size != 1 || (requested[0] != '0' && requested[0] != '1')) return KWF_UNSUPPORTED;
            runtime_test_motion_trace = requested[0] == '1';
        }
        size = GetEnvironmentVariableA("KWFPS_TEST_MODE_TRACE", requested, sizeof(requested));
        if (size) {
            if (size != 1 || (requested[0] != '0' && requested[0] != '1')) return KWF_UNSUPPORTED;
            runtime_test_mode_trace = requested[0] == '1';
        }
        size = GetEnvironmentVariableA("KWFPS_TEST_SHELL_DRAW", requested, sizeof(requested));
        if (size) {
            if (size != 1 || (requested[0] != '0' && requested[0] != '1') || (requested[0] == '1' && !runtime_test_post_native))
                return KWF_UNSUPPORTED;
            runtime_test_menu = requested[0] == '1';
        }
        size = GetEnvironmentVariableA("KWFPS_TEST_FORWARD_ALPHA", requested, sizeof(requested));
        if (size) {
            if (size != 1 || (requested[0] != '0' && requested[0] != '1') || (requested[0] == '1' && !runtime_test_post_native))
                return KWF_UNSUPPORTED;
            runtime_test_forward_alpha = requested[0] == '1';
        }
        size = GetEnvironmentVariableA("KWFPS_TEST_NATIVE_DELAY", requested, sizeof(requested));
        if (size) {
            if (size != 1 || (requested[0] != '0' && requested[0] != '1') ||
                (requested[0] == '1' && (!runtime_test_post_native || !runtime_test_forward_alpha)))
                return KWF_UNSUPPORTED;
            runtime_test_native_delay = requested[0] == '1';
        }
        size = GetEnvironmentVariableA("KWFPS_TEST_TILT", requested, sizeof(requested));
        if (size) {
            if (size != 1 || (requested[0] != '0' && requested[0] != '1') ||
                (requested[0] == '1' && !runtime_test_native_delay)) return KWF_UNSUPPORTED;
            runtime_test_tilt = requested[0] == '1';
        }
        size = GetEnvironmentVariableA("KWFPS_TEST_CAMERA", requested, sizeof(requested));
        if (size) {
            if (size != 1 || (requested[0] != '0' && requested[0] != '1') ||
                (requested[0] == '1' && (!runtime_test_native_delay || !runtime_test_tilt))) return KWF_UNSUPPORTED;
            runtime_test_camera = requested[0] == '1';
        }
        size = GetEnvironmentVariableA("KWFPS_TEST_SIM_GUARD", requested, sizeof(requested));
        if (size) {
            if (size != 1 || (requested[0] != '0' && requested[0] != '1')) return KWF_UNSUPPORTED;
            runtime_test_sim_guard = requested[0] == '1';
        }
        size = GetEnvironmentVariableA("KWFPS_TEST_GUARD_TOLERANCE", requested, sizeof(requested));
        if (size) {
            if (size != 3 || requested[0] != '1' || requested[1] < '0' || requested[1] > '5' ||
                requested[2] < '0' || requested[2] > '9') return KWF_UNSUPPORTED;
            runtime_test_guard_tolerance = (uint32_t)(100 + (requested[1] - '0') * 10 + requested[2] - '0');
            if (runtime_test_guard_tolerance > 150u || !runtime_test_sim_guard) return KWF_UNSUPPORTED;
        }
        size = GetEnvironmentVariableA("KWFPS_TEST_GUARD_STAGED", requested, sizeof(requested));
        if (size) {
            if (size != 1 || (requested[0] != '0' && requested[0] != '1') || (requested[0] == '1' && !runtime_test_sim_guard))
                return KWF_UNSUPPORTED;
            runtime_test_guard_staged = requested[0] == '1';
        }
        size = GetEnvironmentVariableA("KWFPS_TEST_CLOCK_TRACE", requested, sizeof(requested));
        if (size) {
            if (size != 1 || (requested[0] != '0' && requested[0] != '1')) return KWF_UNSUPPORTED;
            runtime_test_clock_trace = requested[0] == '1';
        }
        if (runtime_test_clock_trace) fps_draw_bridge_test_clock_trace(runtime_test_trace_clock);
        size = GetEnvironmentVariableA("KWFPS_TEST_POSITION_TRACE", requested, sizeof(requested));
        if (size) {
            if (size != 1 || (requested[0] != '0' && requested[0] != '1')) return KWF_UNSUPPORTED;
            if (requested[0] == '1') {
                char start[16], *end = NULL;
                DWORD length = GetEnvironmentVariableA("KWFPS_TEST_POSITION_FROM", start, sizeof(start));
                unsigned long long first = 0;
                if (length) {
                    if (length >= sizeof(start) || start[0] < '0' || start[0] > '9') return KWF_UNSUPPORTED;
                    first = strtoull(start, &end, 10);
                    if (!end || *end || first > UINT32_MAX) return KWF_UNSUPPORTED;
                }
                fps_draw_bridge_test_position_trace(runtime_test_trace_position, (uint32_t)first);
            }
        }
    }
    if (runtime_test_native_delay && !fps_draw_only_resolve_matrix_entry(game, &runtime_layout, &native_matrix_entry))
        return KWF_UNSUPPORTED;
    if (runtime_test_tilt && !fps_draw_only_resolve_tilt(game, &tilt_call, &tilt_target)) return KWF_UNSUPPORTED;
    if (runtime_test_camera && !fps_draw_only_resolve_camera_for_plugin(game, context, &camera)) return KWF_UNSUPPORTED;
    if (runtime_test_native_delay) {
        uint32_t reservation = fps_draw_native_reserve_matrix_entry(context, native_matrix_entry);
        if (reservation != KWF_OK) return reservation;
    }
#endif
    runtime_logic_global = context->game_image + runtime_layout.logic_global;
    runtime_continue = context->game_image + runtime_layout.phase + 9u;
    struct fps_draw_bridge_config bridge = {
        context->game_image + runtime_layout.particle_target, context->game_image + runtime_layout.terrain_tracks_target,
        context->game_image + runtime_layout.camera_target, accepted_draw_target,
        context->game_image + runtime_layout.position_entry + 6u, context->game_image + runtime_layout.matrix_cache + 6u,
        context->game_image + runtime_layout.clock_advance + 14u,
        (const volatile uint32_t *)game_address(game, game->timing.w3d_milliseconds_per_frame),
        (uint32_t *)game_address(game, game->timing.w3d_accumulated_time_ms),
        (fps_draw_spline_fn)(context->game_image + runtime_layout.position_spline),
        (fps_draw_matrix_blend_fn)(context->game_image + runtime_layout.matrix_blend)
    };
    struct fps_draw_native_targets targets;
    fps_draw_bridge_targets(&targets, (uintptr_t)runtime_phase_entry);
    runtime_draw_hook = targets.draw;
    uint32_t result = fps_draw_native_plan_prepare(&runtime_plan, context, game, &runtime_layout, &targets, accepted_draw_target);
#ifdef KWFPS_NATIVE_RUNTIME_TESTING
    if (result == KWF_OK && runtime_test_tilt) {
        uintptr_t wrapper = fps_draw_bridge_test_tilt_target(context->game_image + tilt_target);
        result = fps_draw_native_plan_add_tilt(&runtime_plan, context, tilt_call, wrapper);
    }
    if (result == KWF_OK && runtime_test_camera) {
        if (!fps_camera_bridge_configure(context->game_image + camera.scroll_target, context->game_image + camera.zoom_pitch,
                                         context->game_image + camera.camera_rebuild,
                                         context->game_image + game->camera_input.w3d_view_pointer,
                                         context->game_image + camera.zoom_site + 14u,
                                         (const volatile uint32_t *)game_address(game, game->pacing.previous_frame_time_ms),
                                         runtime_camera_parts)) return KWF_ERROR;
        result = fps_draw_native_plan_add_camera(&runtime_plan, context, &camera, fps_camera_bridge_scroll_target(),
                                                 fps_camera_bridge_zoom_target());
        if (result == KWF_OK) {
            fps_draw_bridge_test_camera_enable();
            context->host->log(context->owner, "draw-only camera movement and zoom hooks prepared");
        }
    }
#endif
    if (result == KWF_OK && !fps_draw_bridge_configure(&bridge)) return KWF_ERROR;
#ifdef KWFPS_NATIVE_RUNTIME_TESTING
    if (result == KWF_OK && runtime_test_native_delay)
        fps_draw_bridge_test_native_targets(context->game_image + runtime_layout.position_entry,
                                            context->game_image + native_matrix_entry, runtime_test_before_native);
#endif
    if (result == KWF_OK) runtime_prepared = 1;
    return result;
}

uint32_t fps_draw_runtime_activate(void)
{
    if (!runtime_prepared || runtime_active || !runtime_context) return KWF_ERROR;
    uint32_t result = fps_draw_native_plan_activate(&runtime_plan, runtime_context);
    if (result == KWF_OK) runtime_active = 1;
    return result;
}
