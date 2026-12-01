/* SPDX-FileCopyrightText: 2026 N.Leiten
 * SPDX-License-Identifier: LicenseRef-KW-Game-Plugin
 */
#include "game_patches.h"

#include "log.h"
#include "memory_patch.h"
#include "stall_guard.h"
#include <kwfps/integration/render_clock.h>

#include <math.h>
#include <stdio.h>

/*
 * Hook callbacks cannot carry user data, so they retain the immutable game
 * description selected during installation. Everything else stays local to
 * the installer below.
 */
static const GameLayout *g_game;
static const FpsConfig *g_config;
static BOOL g_installed;
/* Process-lifetime storage used as replacement targets for absolute operands. */
static float g_visual_client_step;
static float g_client_frames_per_millisecond;
static float g_camera_scroll_scale;
static float g_camera_shake_decay;
static u32 g_retail_visual_fps = 30u;
/* Fractional-rate state is reset whenever a game session starts. */
static u32 g_particle_update_accumulator;
static u32 g_w3d_time_remainder;
static u32 g_audio_update_accumulator;
static u32 g_limiter_interval_remainder;
static u32 g_limiter_interval_divisor;
static u32 g_keyboard_last_poll_ms;
static u32 g_keyboard_time_remainder;
static BOOL g_keyboard_repeat_tick;
static BOOL g_keyboard_clock_initialized;
/* Live GlobalData camera settings may be restored between game sessions. */
static float g_retail_camera_adjust_speed;
static float g_applied_camera_adjust_speed;
static float g_retail_keyboard_rotate_speed;
static float g_applied_keyboard_rotate_speed;
static BOOL g_camera_settings_captured;
/* Owner-thread observations, disabled by default. Counts are limiter/phase
 * callbacks, not GPU Presents. The external HUD measures presentation FPS. */
static u32 g_diag_start, g_diag_limiter_calls, g_diag_phases, g_diag_cycles;
static u32 g_diag_phase_mask, g_diag_bad_phase;
static BOOL g_diag_started;
struct fps_cpu_sample {
    uint64_t thread_100ns, process_100ns;
    int64_t qpc;
    BOOL valid;
};
static struct fps_cpu_sample g_diag_cpu_previous;

/* Diagnostic-only wall and CPU counters. These are whole-thread/process totals,
 * not exclusive render or GPU measurements. Preserve the native error value. */
static struct fps_cpu_sample fps_cpu_sample(void)
{
    struct fps_cpu_sample s = {0};
    FILETIME created, exited, kernel, user;
    ULARGE_INTEGER k, u;
    LARGE_INTEGER qpc;
    DWORD error = GetLastError();
    if (!QueryPerformanceCounter(&qpc) ||
        !GetThreadTimes(GetCurrentThread(), &created, &exited, &kernel, &user)) goto done;
    k.LowPart = kernel.dwLowDateTime; k.HighPart = kernel.dwHighDateTime;
    u.LowPart = user.dwLowDateTime; u.HighPart = user.dwHighDateTime;
    s.thread_100ns = k.QuadPart + u.QuadPart;
    if (!GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user)) goto done;
    k.LowPart = kernel.dwLowDateTime; k.HighPart = kernel.dwHighDateTime;
    u.LowPart = user.dwLowDateTime; u.HighPart = user.dwHighDateTime;
    s.process_100ns = k.QuadPart + u.QuadPart;
    s.qpc = qpc.QuadPart; s.valid = TRUE;
done:
    SetLastError(error);
    return s;
}
static struct sg_policy g_stall;
static struct sg_clock g_frame_clock;
static u32 g_guard_particle_fraction, g_guard_audio_fraction;
static void stall_apply_pending(void *engine_pointer);
/* Optional frozen rendering lane; zero-cost domain selection when unused
 * apart from one atomic word read. Source timing remains the original owner. */
#define FPS_CLOCK_MAGIC UINT32_C(0x46504331)
#define FPS_CLOCK_LIVE UINT32_C(0x80000000)
#define FPS_CLOCK_WRITING UINT32_MAX
struct kwfps_render_snapshot {
    uint32_t magic, creator, state, session;
    struct sg_clock clock;
    uint32_t target, active, guard, remainder, accumulated, step;
};
static uint32_t g_render_clock_tid, g_render_clock_readers, g_render_clock_session;
static struct kwfps_render_snapshot *g_render_clock_current;
static struct kwfps_clock_scope_v1 *g_render_clock_top;
static kwfps_clock_drain_v1 g_render_clock_drain;
static void *g_render_clock_drain_context;
static struct kwfps_render_snapshot *render_clock_current(void)
{
    uint32_t owner = __atomic_load_n(&g_render_clock_tid, __ATOMIC_ACQUIRE);
    return owner && owner == GetCurrentThreadId() ? g_render_clock_current : NULL;
}
static BOOL render_clock_source_barrier(void)
{
    if (!__atomic_load_n(&g_render_clock_readers, __ATOMIC_ACQUIRE))
        return TRUE;
    /* A renderer must not join itself from a canonical rate/session writer. */
    if (render_clock_current() || !g_render_clock_drain)
        return FALSE;
    g_render_clock_drain(g_render_clock_drain_context);
    return !__atomic_load_n(&g_render_clock_readers, __ATOMIC_ACQUIRE);
}
static u32 active_client_fps(void)
{
    struct kwfps_render_snapshot *snapshot = render_clock_current();
    if (snapshot)
        return snapshot->active;
    return g_config->stall_guard && g_stall.active ? g_stall.active : g_config->target_fps;
}
static uint32_t render_clock_create(struct kwfps_render_snapshot **out)
{
    if (!out || *out)
        return KWFPS_CLOCK_ARGUMENT;
    struct kwfps_render_snapshot *s = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*s));
    if (!s)
        return KWFPS_CLOCK_NOT_READY;
    s->magic = FPS_CLOCK_MAGIC;
    s->creator = GetCurrentThreadId();
    *out = s;
    return KWFPS_CLOCK_OK;
}
static uint32_t render_clock_capture(struct kwfps_render_snapshot *s)
{
    if (!s || s->magic != FPS_CLOCK_MAGIC)
        return KWFPS_CLOCK_ARGUMENT;
    if (s->creator != GetCurrentThreadId())
        return KWFPS_CLOCK_WRONG_THREAD;
    if (!g_installed || !g_game || !g_config || !g_render_clock_drain || g_render_clock_session == UINT32_MAX || !g_frame_clock.count ||
        g_frame_clock.count > SG_EPOCHS)
        return KWFPS_CLOCK_NOT_READY;
    uint32_t expected = 0;
    if (!__atomic_compare_exchange_n(&s->state, &expected, FPS_CLOCK_WRITING, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
        return KWFPS_CLOCK_BUSY;
    void *client = *(void **)game_address(g_game, g_game->timing.game_client_pointer);
    if (!client) {
        __atomic_store_n(&s->state, 0, __ATOMIC_RELEASE);
        return KWFPS_CLOCK_NOT_READY;
    }
    typedef u32(THISCALL * GetFrame)(void *);
    uint32_t frame = ((GetFrame)(*(void ***)client)[0x78u / sizeof(void *)])(client);
    s->clock = g_frame_clock;
    sg_clock_sample(&s->clock, frame);
    s->target = g_config->target_fps;
    s->active = g_config->stall_guard && g_stall.active ? g_stall.active : g_config->target_fps;
    s->guard = g_config->stall_guard;
    s->remainder = g_w3d_time_remainder;
    s->accumulated = *(u32 *)game_address(g_game, g_game->timing.w3d_accumulated_time_ms);
    s->step = *(u32 *)game_address(g_game, g_game->timing.w3d_milliseconds_per_frame);
    s->session = g_render_clock_session;
    __atomic_fetch_add(&g_render_clock_readers, 1, __ATOMIC_ACQ_REL);
    __atomic_store_n(&s->state, FPS_CLOCK_LIVE, __ATOMIC_RELEASE);
    return KWFPS_CLOCK_OK;
}
static uint32_t render_clock_release(struct kwfps_render_snapshot *s)
{
    if (!s || s->magic != FPS_CLOCK_MAGIC)
        return KWFPS_CLOCK_ARGUMENT;
    if (s->creator != GetCurrentThreadId())
        return KWFPS_CLOCK_WRONG_THREAD;
    uint32_t expected = FPS_CLOCK_LIVE;
    if (!__atomic_compare_exchange_n(&s->state, &expected, 0, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
        return expected ? KWFPS_CLOCK_BUSY : KWFPS_CLOCK_NOT_READY;
    __atomic_fetch_sub(&g_render_clock_readers, 1, __ATOMIC_ACQ_REL);
    return KWFPS_CLOCK_OK;
}
static uint32_t render_clock_destroy(struct kwfps_render_snapshot *s)
{
    if (!s || s->magic != FPS_CLOCK_MAGIC)
        return KWFPS_CLOCK_ARGUMENT;
    if (s->creator != GetCurrentThreadId())
        return KWFPS_CLOCK_WRONG_THREAD;
    if (__atomic_load_n(&s->state, __ATOMIC_ACQUIRE)) {
        uint32_t status = render_clock_release(s);
        if (status)
            return status;
    }
    s->magic = 0;
    return HeapFree(GetProcessHeap(), 0, s) ? KWFPS_CLOCK_OK : KWFPS_CLOCK_ARGUMENT;
}
static uint32_t render_clock_enter(struct kwfps_render_snapshot *s, struct kwfps_clock_scope_v1 *scope)
{
    if (!s || s->magic != FPS_CLOCK_MAGIC || !scope || scope->current || scope->previous || scope->owner)
        return KWFPS_CLOCK_ARGUMENT;
    uint32_t state = __atomic_load_n(&s->state, __ATOMIC_ACQUIRE);
    for (;;) {
        if (!(state & FPS_CLOCK_LIVE) || state == FPS_CLOCK_WRITING)
            return KWFPS_CLOCK_NOT_READY;
        if (state == FPS_CLOCK_WRITING - 1)
            return KWFPS_CLOCK_BUSY;
        if (__atomic_compare_exchange_n(&s->state, &state, state + 1, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
            break;
    }
    if (s->session != g_render_clock_session) {
        __atomic_fetch_sub(&s->state, 1, __ATOMIC_RELEASE);
        return KWFPS_CLOCK_STALE;
    }
    uint32_t tid = GetCurrentThreadId(), expected = 0;
    if (!__atomic_compare_exchange_n(&g_render_clock_tid, &expected, tid, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE) && expected != tid) {
        __atomic_fetch_sub(&s->state, 1, __ATOMIC_RELEASE);
        return KWFPS_CLOCK_BUSY;
    }
    scope->current = s;
    scope->previous = g_render_clock_top;
    scope->owner = tid;
    g_render_clock_top = scope;
    g_render_clock_current = s;
    return KWFPS_CLOCK_OK;
}
static uint32_t render_clock_leave(struct kwfps_clock_scope_v1 *scope)
{
    if (!scope || !scope->current)
        return KWFPS_CLOCK_ARGUMENT;
    if (scope->owner != GetCurrentThreadId() || __atomic_load_n(&g_render_clock_tid, __ATOMIC_ACQUIRE) != scope->owner)
        return KWFPS_CLOCK_WRONG_THREAD;
    if (g_render_clock_top != scope)
        return KWFPS_CLOCK_BUSY;
    struct kwfps_render_snapshot *s = scope->current;
    g_render_clock_top = scope->previous;
    g_render_clock_current = g_render_clock_top ? g_render_clock_top->current : NULL;
    __atomic_fetch_sub(&s->state, 1, __ATOMIC_RELEASE);
    if (!scope->previous)
        __atomic_store_n(&g_render_clock_tid, 0, __ATOMIC_RELEASE);
    memset(scope, 0, sizeof(*scope));
    return KWFPS_CLOCK_OK;
}
static uint32_t render_clock_set_drain(kwfps_clock_drain_v1 drain, void *context)
{
    if (__atomic_load_n(&g_render_clock_readers, __ATOMIC_ACQUIRE))
        return KWFPS_CLOCK_BUSY;
    if (g_render_clock_drain && drain && (g_render_clock_drain != drain || g_render_clock_drain_context != context))
        return KWFPS_CLOCK_BUSY;
    g_render_clock_drain = drain;
    g_render_clock_drain_context = context;
    return KWFPS_CLOCK_OK;
}
__declspec(dllexport) const struct kwfps_render_clock_api_v1 *kwfps_get_render_clock_api_v1(uint32_t abi)
{
    static const struct kwfps_render_clock_api_v1 api = {KWFPS_RENDER_CLOCK_ABI_V1, sizeof(api),          sizeof(struct kwfps_render_snapshot),
                                                         render_clock_create,       render_clock_capture, render_clock_release,
                                                         render_clock_destroy,      render_clock_enter,   render_clock_leave,
                                                         render_clock_set_drain};
    return abi == KWFPS_RENDER_CLOCK_ABI_V1 ? &api : NULL;
}
static void frame_clock_sample(void *client)
{
    if (render_clock_current() || !client || !g_config->stall_guard)
        return;
    void **vtable = *(void ***)client;
    typedef u32(THISCALL * GetFrame)(void *);
    sg_clock_sample(&g_frame_clock, ((GetFrame)vtable[0x78u / sizeof(void *)])(client));
}
static void frame_clock_sample_current(void)
{
    if (render_clock_current()) return;
    frame_clock_sample(*(void **)game_address(g_game, g_game->timing.game_client_pointer));
}

enum { LOGIC_FPS = 15u, RETAIL_CLIENT_FRAMES_PER_LOGIC_TICK = 2u, LOGIC_PHASE_COUNT = 6u, W3D_RETAIL_MILLISECONDS_PER_SECOND = 990u };

typedef u32(THISCALL *GameClientGetFrameNumberFn)(void *game_client);
typedef void(THISCALL *SubsystemUpdateFn)(void *subsystem);
typedef u8(THISCALL *AudioUpdateFn)(void *audio_manager);
typedef void(THISCALL *KeyboardPollFn)(void *keyboard);
typedef u8(THISCALL *KeyboardCheckRepeatFn)(void *keyboard);
typedef int(THISCALL *W3DViewScrollByFn)(void *view, const float *delta);
typedef float(THISCALL *W3DViewGetZoomFn)(void *view);
typedef int(THISCALL *W3DViewSetZoomFn)(void *view, float zoom);

typedef struct ZoomStep {
    float multiplier;
    float offset;
} ZoomStep;

static W3DViewScrollByFn g_original_scroll_by;
static AudioUpdateFn g_original_audio_update;
static KeyboardPollFn g_original_keyboard_poll;
static KeyboardCheckRepeatFn g_original_keyboard_check_repeat;
static ZoomStep g_zoom_in_step;
static ZoomStep g_zoom_out_step;

typedef struct PatchInstaller {
    /* A mismatch poisons the remaining install; the caller rolls back once. */
    PatchTransaction transaction;
    BOOL ok;
} PatchInstaller;

static BOOL select_camera_rate_constants(u32 target_fps)
{
    const float zoom_in_retail_multiplier = 0.96f;
    const float zoom_out_retail_multiplier = 1.05f;
    float exponent;

    if (target_fps == 0)
        return FALSE;
    exponent = (float)g_retail_visual_fps / (float)target_fps;
    /*
     * Held zoom is an affine recurrence, not a linear distance. These are the
     * fractional affine steps of the retail 30 Hz transforms:
     *
     *   zoom in:  z' = 0.96*z - 1
     *   zoom out: z' = 1.05*z + 1
     *
     * Repeating each selected step target_fps times produces the same
     * one-second transform as repeating the retail step thirty times.
     */
    g_zoom_in_step.multiplier = powf(zoom_in_retail_multiplier, exponent);
    g_zoom_in_step.offset = -1.0f * (1.0f - g_zoom_in_step.multiplier) / (1.0f - zoom_in_retail_multiplier);
    g_zoom_out_step.multiplier = powf(zoom_out_retail_multiplier, exponent);
    g_zoom_out_step.offset = (1.0f - g_zoom_out_step.multiplier) / (1.0f - zoom_out_retail_multiplier);
    g_camera_shake_decay = powf(0.75f, exponent);
    g_camera_scroll_scale = exponent;
    return TRUE;
}

static float normalize_camera_adjust_speed(float retail, u32 target_fps)
{
    /* Values outside (0,1) are nonstandard overshoot modes; preserve them. */
    if (retail <= 0.0f || retail >= 1.0f)
        return retail;
    return 1.0f - powf(1.0f - retail, (float)g_retail_visual_fps / (float)target_fps);
}

static void *active_w3d_view(void)
{
    if (g_game == NULL)
        return NULL;
    return *(void **)game_address(g_game, g_game->camera_input.w3d_view_pointer);
}

static int THISCALL scroll_by_at_retail_speed(void *view, const float *delta)
{
    float scaled[2];

    if (g_original_scroll_by == NULL)
        return 0;
    if (delta == NULL)
        return g_original_scroll_by(view, NULL);
    /*
     * Arrow, RMB-drag, and edge scrolling all converge on W3DView::scrollBy.
     * Scaling here also makes the view's stored m_scrollAmount agree with the
     * actual world displacement used by terrain-height adjustment.
     */
    scaled[0] = delta[0] * g_camera_scroll_scale;
    scaled[1] = delta[1] * g_camera_scroll_scale;
    return g_original_scroll_by(view, scaled);
}

static int apply_held_zoom(const ZoomStep *step)
{
    void *view = active_w3d_view();
    void **vtable;
    W3DViewGetZoomFn get_zoom;
    W3DViewSetZoomFn set_zoom;
    float zoom;

    if (view == NULL)
        return 0;
    vtable = *(void ***)view;
    get_zoom = (W3DViewGetZoomFn)vtable[W3D_VIEW_GET_ZOOM_SLOT];
    set_zoom = (W3DViewSetZoomFn)vtable[W3D_VIEW_SET_ZOOM_SLOT];
    zoom = get_zoom(view);
    return set_zoom(view, zoom * step->multiplier + step->offset);
}

static int THISCALL held_zoom_in_at_retail_speed(void *behavior, int context, char active, int scroll, int rotate)
{
    (void)behavior;
    (void)context;
    (void)scroll;
    (void)rotate;
    return active ? apply_held_zoom(&g_zoom_in_step) : 0;
}

static int THISCALL held_zoom_out_at_retail_speed(void *behavior, int context, char active, int scroll, int rotate)
{
    (void)behavior;
    (void)context;
    (void)scroll;
    (void)rotate;
    return active ? apply_held_zoom(&g_zoom_out_step) : 0;
}

/*
 * KW 1.02 GameEngine_DispatchLogicPhase (Steam VA 0x006560A6) batches the
 * six logic phases correctly only when clientFPS / 15 divides six. Return the
 * exclusive phase limit for every integral ratio from three through six.
 */
static u32 STDCALL get_phase_batch_limit(u32 phase, u32 ratio)
{
    /* ceil(ratio * phase / 6) identifies this phase's client-frame slice. */
    u32 client_slot = (ratio * phase + LOGIC_PHASE_COUNT - 1u) / LOGIC_PHASE_COUNT;
    /* The stock loop increments EDI first, hence the exclusive +1 limit. */
    return (LOGIC_PHASE_COUNT * client_slot) / ratio + 1u;
}

/*
 * KW 1.02 GameEngine_UpdatePhaseInterpolation, Steam VA 0x0064333E.
 * Interpolation must advance once per client slice, not once per raw phase;
 * otherwise the 2-3 and 5-6 batches at 60 FPS expose the wrong visual sample.
 */
static void THISCALL __attribute__((used, noinline)) update_phase_interpolation_body(void *engine_pointer)
{
    u8 *engine = (u8 *)engine_pointer;
    u32 ratio = active_client_fps() / LOGIC_FPS;
    u32 phase = *(u32 *)(engine + ENGINE_CURRENT_LOGIC_PHASE);
    if (g_config->stall_guard && phase == 1u && g_stall.pending) {
        stall_apply_pending(engine_pointer);
        ratio = active_client_fps() / LOGIC_FPS;
    }
    u32 client_slot = (ratio * phase + LOGIC_PHASE_COUNT - 1u) / LOGIC_PHASE_COUNT;
    float interpolation;

    if (ratio == 2u || ratio == 3u || ratio == 6u) {
        /* Preserve bit-for-formula stock behavior for the already-valid ratios. */
        interpolation = (float)phase / (float)LOGIC_PHASE_COUNT;
    } else {
        interpolation = (float)client_slot / (float)ratio;
    }

    if (interpolation > 1.0f)
        interpolation = 1.0f;
    *(float *)(engine + ENGINE_LOGIC_PHASE_INTERPOLATION) = interpolation;
}

/*
 * This native leaf preserves every general-purpose register, including the
 * usual x86 caller-saved EAX/ECX/EDX. Its compiled callers reuse ECX as this
 * immediately after the call (including virtual DispatchLogicPhase calls).
 * An ordinary C thiscall clobbers ECX with the FPS ratio: the next dispatcher
 * then receives 3/4/5/6 as GameEngine*, rather than the original pointer.
 * Keep C arithmetic behind an explicit machine entry preserving that private
 * contract. The inspected native callers read the stored interpolation field;
 * they do not consume the original leaf's XMM0/XMM1 outputs or condition flags.
 */
#define FPS_ASM_STRING_I(x) #x
#define FPS_ASM_STRING(x) FPS_ASM_STRING_I(x)
#define FPS_ASM_SYMBOL(name) FPS_ASM_STRING(__USER_LABEL_PREFIX__) #name
static void THISCALL __attribute__((naked)) update_phase_interpolation(void *engine_pointer __attribute__((unused)))
{
    __asm__ volatile("pushl %eax\n\t"
                     "pushl %ecx\n\t"
                     "pushl %edx\n\t"
                     "call " FPS_ASM_SYMBOL(update_phase_interpolation_body) "\n\t"
                                                                             "popl %edx\n\t"
                                                                             "popl %ecx\n\t"
                                                                             "popl %eax\n\t"
                                                                             "ret\n\t");
}

/*
 * KW 1.02 GameLogic_UpdatePhase, Steam VA 0x005EF10F, drains pending
 * Object-to-Drawable updates once after the final phase in each client slice.
 */
static BOOL STDCALL is_client_slice_end(u32 phase)
{
    if (g_config->stall_guard && phase == LOGIC_PHASE_COUNT) {
        u8 saved[527];
        void *aligned = (void *)(((uintptr_t)saved + 15u) & ~(uintptr_t)15u);
        __asm__ __volatile__("fxsave (%0)" ::"r"(aligned) : "memory");
#ifdef _WIN32
        DWORD saved_error = GetLastError();
#endif
        float scale = *(float *)game_address(g_game, g_game->pacing.network_scale);
        float logic_ms = *(float *)game_address(g_game, g_game->pacing.milliseconds_per_logic_frame);
        if (!(scale >= 0.5f))
            scale = 0.5f;
        if (scale > 1.0f)
            scale = 1.0f;
        u32 budget = logic_ms > 0.0f && logic_ms < 1000.0f ? (u32)(logic_ms / (2.0f * scale)) * 2u : 0u;
        sg_cycle(&g_stall, timeGetTime(), budget);
#ifdef _WIN32
        SetLastError(saved_error);
#endif
        __asm__ __volatile__("fxrstor (%0)" ::"r"(aligned) : "memory");
    }
    if (g_config->diagnostics) {
        ++g_diag_phases;
        if (phase == LOGIC_PHASE_COUNT)
            ++g_diag_cycles;
        if (phase <= LOGIC_PHASE_COUNT)
            g_diag_phase_mask |= 1u << phase;
        else
            ++g_diag_bad_phase;
    }
    u32 ratio = active_client_fps() / LOGIC_FPS;
    u32 client_slot = (ratio * phase + LOGIC_PHASE_COUNT - 1u) / LOGIC_PHASE_COUNT;
    /* floor(6 * slot / ratio) is the final phase assigned to that slice. */
    u32 end_phase = (LOGIC_PHASE_COUNT * client_slot) / ratio;
    return phase == end_phase;
}

/*
 * KW 1.02 W3DDisplay_RenderAndPresentFrame, Steam VAs 0x004A5A7C and
 * 0x004A5AB7. Retail advances 30 * 33 = 990 W3D milliseconds per nominal
 * second. The remainder also selects the 16/17 ms and 13/14 ms live-step
 * sequences used by the camera and other W3DView consumers at 60/75 FPS.
 */
static u32 STDCALL advance_w3d_time(u32 client_frame_delta)
{
    const TimingLayout *timing = &g_game->timing;
    struct kwfps_render_snapshot *snapshot=render_clock_current();
    u32 *remainder=snapshot ? &snapshot->remainder : &g_w3d_time_remainder;
    struct sg_clock *clock=snapshot ? &snapshot->clock : &g_frame_clock;
    u32 target=snapshot ? snapshot->target : g_config->target_fps;
    BOOL guard=snapshot ? snapshot->guard!=0 : g_config->stall_guard;
    volatile u32 *accumulated = snapshot ? &snapshot->accumulated : (volatile u32 *)game_address(g_game, timing->w3d_accumulated_time_ms);
    volatile u32 *live_step = snapshot ? &snapshot->step : (volatile u32 *)game_address(g_game, timing->w3d_milliseconds_per_frame);
    u32 current = *accumulated;
    u32 scaled;
    u32 elapsed;

    /* Fixed-point accumulator: numerator units are W3D-ms * targetFPS. */
    if (guard) {
        frame_clock_sample_current();
        uint64_t duration = sg_clock_span(clock, client_frame_delta);
        uint64_t numerator = (*remainder) + duration * W3D_RETAIL_MILLISECONDS_PER_SECOND;
        elapsed = (u32)(numerator / SG_TIMEBASE);
        (*remainder) = (u32)(numerator % SG_TIMEBASE);
    } else {
        scaled = (*remainder) + client_frame_delta * W3D_RETAIL_MILLISECONDS_PER_SECOND;
        elapsed = scaled / target;
        (*remainder) = scaled % target;
    }
    current += elapsed;
    *accumulated = current;
    /* Publish the next quotient so direct step readers share the same long-term rate. */
    *live_step = guard
                     ? ((*remainder) + (SG_TIMEBASE / active_client_fps()) * W3D_RETAIL_MILLISECONDS_PER_SECOND) / SG_TIMEBASE
                     : ((*remainder) + W3D_RETAIL_MILLISECONDS_PER_SECOND) / target;
    return current;
}

/*
 * Map the high-rate client counter into the frame-authored 30 Hz domain.
 * The quotient/remainder form computes ceil(actual * 30 / target) without a
 * potentially overflowing full-width product. Repeated results are expected:
 * the game's existing duplicate-frame guards then skip surplus updates.
 */
static u32 THISCALL get_retail_visual_frame(void *game_client)
{
    struct kwfps_render_snapshot *snapshot=render_clock_current();
    if (snapshot) {
        if (!game_client || snapshot->active<g_retail_visual_fps) return 0;
        return snapshot->guard ? sg_clock_retail(&snapshot->clock) :
            (snapshot->clock.raw/snapshot->active)*g_retail_visual_fps+
            ((snapshot->clock.raw%snapshot->active)*g_retail_visual_fps+snapshot->active-1u)/snapshot->active;
    }
    void **vtable;
    GameClientGetFrameNumberFn get_frame_number;
    u32 actual_frame;
    u32 target_fps = active_client_fps();

    if (game_client == NULL || target_fps < g_retail_visual_fps)
        return 0;
    vtable = *(void ***)game_client;
    get_frame_number = (GameClientGetFrameNumberFn)vtable[0x78u / sizeof(void *)];
    actual_frame = get_frame_number(game_client);
    if (g_config->stall_guard) {
        sg_clock_sample(&g_frame_clock, actual_frame);
        return sg_clock_retail(&g_frame_clock);
    }
    return (actual_frame / target_fps) * g_retail_visual_fps + ((actual_frame % target_fps) * g_retail_visual_fps + target_fps - 1u) / target_fps;
}

static void THISCALL update_particles_at_retail_rate(void *manager)
{
    SubsystemUpdateFn update;
    u32 target_fps = active_client_fps();

    if (manager == NULL)
        return;
    update = (SubsystemUpdateFn)game_address(g_game, g_game->visual.particle_simulation.target);
    if (target_fps <= g_retail_visual_fps) {
        update(manager);
        return;
    }
    if (g_config->stall_guard) {
        g_guard_particle_fraction += SG_TIMEBASE * g_retail_visual_fps / target_fps;
        if (g_guard_particle_fraction >= SG_TIMEBASE) {
            g_guard_particle_fraction -= SG_TIMEBASE;
            update(manager);
        }
        return;
    }
    /* Bresenham-style rate conversion: exactly 30 calls per targetFPS frames. */
    g_particle_update_accumulator += g_retail_visual_fps;
    if (g_particle_update_accumulator >= target_fps) {
        g_particle_update_accumulator -= target_fps;
        update(manager);
    }
}

static void observe_limiter(void *engine_pointer, u32 interval)
{
    u32 now, elapsed;
    u8 *engine = (u8 *)engine_pointer;
    u8 *global_data;
    char line[768];
    if (g_config == NULL || !g_config->diagnostics || engine == NULL)
        return;
    DWORD saved_error = GetLastError();
    now = timeGetTime();
    if (!g_diag_started) {
        g_diag_start = now;
        g_diag_started = TRUE;
        g_diag_cpu_previous = fps_cpu_sample();
        g_diag_limiter_calls = g_diag_phases = g_diag_cycles = 0;
        g_diag_phase_mask = g_diag_bad_phase = 0;
        SetLastError(saved_error);
        return;
    }
    ++g_diag_limiter_calls;
    elapsed = now - g_diag_start;
    if (elapsed < 2000u) {
        SetLastError(saved_error);
        return;
    }
    global_data = *(u8 **)game_address(g_game, g_game->timing.global_data_pointer);
    snprintf(
        line, sizeof(line),
        "TIMING elapsed_ms=%u limiter_calls=%u phases=%u logic_cycles=%u phase_mask=%02x bad_phase=%u "
        "interval_ms=%u configured_fps=%u client_fps=%u logic_fps=%u engine_ratio=%u nominal_ratio=%u "
        "global_fps=%u fps_limit_enabled=%u stall_guard=%u active_fps=%u fallback_changes=%u recovery_changes=%u recovery_failures=%u recovery_trial=%u retry_ms=%u clock_history_misses=%u network_scale=%.4f logic_ms=%.4f display_gate=%02x%02x limiter_head=%08x",
        elapsed, g_diag_limiter_calls, g_diag_phases, g_diag_cycles, g_diag_phase_mask, g_diag_bad_phase, interval, g_config->target_fps,
        load_u32(game_address(g_game, g_game->timing.client_fps)), load_u32(game_address(g_game, g_game->timing.logic_fps)),
        load_u32(engine + ENGINE_PACING_UPDATE_MULTIPLIER), load_u32(engine + ENGINE_NOMINAL_CLIENT_FRAMES_PER_LOGIC_TICK),
        global_data ? load_u32(global_data + GLOBAL_DATA_FPS_LIMIT) : 0u, global_data ? (u32)global_data[GLOBAL_DATA_USE_FPS_LIMIT] : 0u,
        (u32)g_config->stall_guard, active_client_fps(), g_stall.changes, g_stall.recoveries, g_stall.failures, (u32)(g_stall.trial_base != 0),
        g_stall.retry_ms, g_frame_clock.history_misses, (double)*(float *)game_address(g_game, g_game->pacing.network_scale),
        (double)*(float *)game_address(g_game, g_game->pacing.milliseconds_per_logic_frame),
        (unsigned)g_game->module[g_game->pacing.display_limiter_branch], (unsigned)g_game->module[g_game->pacing.display_limiter_branch + 1u],
        load_u32(game_address(g_game, g_game->pacing.limiter_interval_block)));
    log_line(line);
    {
        struct fps_cpu_sample sample = fps_cpu_sample();
        LARGE_INTEGER frequency;
        BOOL valid = sample.valid && g_diag_cpu_previous.valid && sample.qpc >= g_diag_cpu_previous.qpc &&
                     sample.thread_100ns >= g_diag_cpu_previous.thread_100ns &&
                     sample.process_100ns >= g_diag_cpu_previous.process_100ns && QueryPerformanceFrequency(&frequency);
        snprintf(line, sizeof(line), "CPU_WINDOW valid=%u wall_qpc=%llu qpc_hz=%llu thread_100ns=%llu process_100ns=%llu",
                 (unsigned)valid, valid ? (unsigned long long)(sample.qpc - g_diag_cpu_previous.qpc) : 0ull,
                 valid ? (unsigned long long)frequency.QuadPart : 0ull,
                 valid ? (unsigned long long)(sample.thread_100ns - g_diag_cpu_previous.thread_100ns) : 0ull,
                 valid ? (unsigned long long)(sample.process_100ns - g_diag_cpu_previous.process_100ns) : 0ull);
        log_line(line);
        g_diag_cpu_previous = sample;
    }
    if (g_config->stall_guard) {
        snprintf(line, sizeof(line),
                 "STALL_WINDOW elapsed_ms=%u cycles=%u expected_budget_ms=%llu slow_budget_ms=%llu slow_cycles=%u sustained=%u",
                 g_stall.last_window_ms, g_stall.last_window_samples, (unsigned long long)g_stall.last_window_budget,
                 (unsigned long long)g_stall.last_window_bad_budget, g_stall.last_window_overloads,
                 g_stall.last_window_sustained);
        log_line(line);
    }
    g_diag_start = now;
    g_diag_limiter_calls = g_diag_phases = g_diag_cycles = 0;
    g_diag_phase_mask = g_diag_bad_phase = 0;
    SetLastError(saved_error);
}

/*
 * Preserve the stock limiter's observed 33 ms retail client frames while
 * subdividing them across the selected high-rate schedule. The original
 * limiter first truncates one 30 Hz interval after applying network scale;
 * two of those intervals are one complete 15 Hz logic-cycle budget. A
 * remainder accumulator distributes that integer budget without replacing
 * the game's timeGetTime/Sleep(0), no-limit, telemetry, or history paths.
 */
static u32 STDCALL get_retail_limiter_interval(void *engine_pointer)
{
    const PacingLayout *pacing;
    i32 signed_multiplier;
    u32 multiplier;
    u32 retail_frame_ms;
    u32 logic_cycle_budget_ms;
    u32 scaled;
    u32 interval;
    float scale;
    float logic_ms;

    if (engine_pointer == NULL || g_game == NULL)
        return 1u;
    pacing = &g_game->pacing;
    signed_multiplier = *(volatile i32 *)((u8 *)engine_pointer + ENGINE_PACING_UPDATE_MULTIPLIER);
    if (signed_multiplier < 1)
        signed_multiplier = 1;
    multiplier = (u32)signed_multiplier;

    scale = *(volatile float *)game_address(g_game, pacing->network_scale);
    if (!(scale >= 0.5f))
        scale = 0.5f;
    if (scale > 1.0f)
        scale = 1.0f;
    logic_ms = *(volatile float *)game_address(g_game, pacing->milliseconds_per_logic_frame);
    if (!(logic_ms > 0.0f))
        return 1u;

    retail_frame_ms = (u32)(logic_ms / ((float)RETAIL_CLIENT_FRAMES_PER_LOGIC_TICK * scale));
    if (retail_frame_ms == 0u)
        return 1u;
    logic_cycle_budget_ms = retail_frame_ms * RETAIL_CLIENT_FRAMES_PER_LOGIC_TICK;

    if (g_limiter_interval_divisor != multiplier) {
        if (g_limiter_interval_divisor == 0u) {
            g_limiter_interval_remainder = 0u;
        } else {
            /* Retain the same fractional phase when adaptive pacing changes. */
            g_limiter_interval_remainder = (g_limiter_interval_remainder * multiplier + g_limiter_interval_divisor / 2u) / g_limiter_interval_divisor;
        }
        g_limiter_interval_divisor = multiplier;
    }

    scaled = g_limiter_interval_remainder + logic_cycle_budget_ms;
    interval = scaled / multiplier;
    g_limiter_interval_remainder = scaled % multiplier;
    interval = interval != 0u ? interval : 1u;
    observe_limiter(engine_pointer, interval);
    return interval;
}

/*
 * Audio request admission, Limit accounting, playback completion, and queue
 * cleanup all run inside the manager's client update. Retain their retail
 * 30 Hz interleaving while the rest of the client advances at the configured
 * rate. ComputeClientFrameDeltaMilliseconds observes the skipped client-frame
 * span, so authored millisecond delays still advance by the correct amount.
 */
static u8 THISCALL update_audio_at_retail_rate(void *audio_manager)
{
    u32 target_fps;

    if (g_original_audio_update == NULL)
        return 0;
    if (g_config == NULL || active_client_fps() <= g_retail_visual_fps) {
        return g_original_audio_update(audio_manager);
    }
    target_fps = active_client_fps();
    if (g_config->stall_guard) {
        g_guard_audio_fraction += SG_TIMEBASE * g_retail_visual_fps / target_fps;
        if (g_guard_audio_fraction < SG_TIMEBASE)
            return 0;
        g_guard_audio_fraction -= SG_TIMEBASE;
        return g_original_audio_update(audio_manager);
    }
    g_audio_update_accumulator += g_retail_visual_fps;
    if (g_audio_update_accumulator < target_fps)
        return 0;
    g_audio_update_accumulator -= target_fps;
    return g_original_audio_update(audio_manager);
}

static void reset_keyboard_clock(void)
{
    g_keyboard_last_poll_ms = timeGetTime();
    /* Seed one immediate tick, matching stock's first post-reset increment. */
    g_keyboard_time_remainder = 1000u;
    g_keyboard_repeat_tick = FALSE;
    g_keyboard_clock_initialized = TRUE;
}

static BOOL keyboard_retail_tick_due(void)
{
    u32 now;
    u32 elapsed;
    u32 scaled;

    if (!g_keyboard_clock_initialized)
        reset_keyboard_clock();
    now = timeGetTime();
    /* Unsigned subtraction intentionally handles timeGetTime's wraparound. */
    elapsed = now - g_keyboard_last_poll_ms;
    g_keyboard_last_poll_ms = now;
    if (elapsed >= 1000u) {
        /* A long stall still produces only one stock repeat on resumption. */
        g_keyboard_time_remainder = 0;
        return TRUE;
    }
    scaled = g_keyboard_time_remainder + elapsed * g_retail_visual_fps;
    if (scaled < 1000u) {
        g_keyboard_time_remainder = (u32)scaled;
        return FALSE;
    }
    /* Never burst missed repeats after a stall; stock emits at most one per poll. */
    g_keyboard_time_remainder = (u32)(scaled % 1000u);
    return TRUE;
}

static void defer_physical_key_timestamps(void *keyboard)
{
    u8 *event;
    u8 *end;
    u32 next_frame;

    if (keyboard == NULL)
        return;
    event = *(u8 **)((u8 *)keyboard + KEYBOARD_EVENT_BEGIN);
    end = *(u8 **)((u8 *)keyboard + KEYBOARD_EVENT_END);
    next_frame = *(u32 *)((u8 *)keyboard + KEYBOARD_INPUT_FRAME) + 1u;
    while (event != end) {
        u32 key = event[0];
        *(u32 *)((u8 *)keyboard + KEYBOARD_KEY_SEQUENCE_BASE + key * KEYBOARD_KEY_STATE_STRIDE) = next_frame;
        event += KEYBOARD_KEY_STATE_STRIDE;
    }
}

/*
 * Keyboard::inputFrame is private to hardware-event timestamps and the stock
 * autorepeat routine. Advance it on a wall-clock 30 Hz gate shared by normal,
 * extra, and loading-screen polls, but retain every physical hardware poll.
 */
static void THISCALL poll_keyboard_at_retail_rate(void *keyboard)
{
    g_keyboard_repeat_tick = keyboard_retail_tick_due();
    if (keyboard != NULL && g_keyboard_repeat_tick) {
        ++*(u32 *)((u8 *)keyboard + KEYBOARD_INPUT_FRAME);
    }
    if (g_original_keyboard_poll != NULL) {
        g_original_keyboard_poll(keyboard);
    }
}

static u8 THISCALL check_keyboard_repeat_at_retail_rate(void *keyboard)
{
    BOOL repeat_tick = g_keyboard_repeat_tick;
    g_keyboard_repeat_tick = FALSE;
    if (!repeat_tick) {
        /* Retail would first observe these events on the next 30 Hz tick. */
        defer_physical_key_timestamps(keyboard);
        return 0;
    }
    if (g_original_keyboard_check_repeat == NULL)
        return 0;
    return g_original_keyboard_check_repeat(keyboard);
}

static void log_mismatch(const char *name, u32 rva, const void *expected, size_t size)
{
    log_text("ERROR: runtime code mismatch at ");
    log_line(name);
    log_hex32("  RVA=", rva);
    if (size >= sizeof(u32)) {
        log_hex32("  actual first four bytes=", load_u32(game_address(g_game, rva)));
        log_hex32("  expected first four bytes=", load_u32(expected));
    }
}

/*
 * Check and write are intentionally one operation: the bytes resolved during
 * DllMain are checked again immediately before mutation, catching another
 * injector or an unsupported near-match without a separate verifier path.
 */
static void patch_bytes(PatchInstaller *installer, const char *name, u32 rva, const void *expected, const void *replacement, size_t size)
{
    void *destination = game_address(g_game, rva);
    if (!installer->ok)
        return;
    if (memcmp(destination, expected, size) != 0) {
        log_mismatch(name, rva, expected, size);
        installer->ok = FALSE;
        return;
    }
    if (!patch_transaction_write(&installer->transaction, destination, replacement, size)) {
        log_text("ERROR: could not write runtime patch at ");
        log_line(name);
        installer->ok = FALSE;
    }
}

static void expect_bytes(PatchInstaller *installer, const char *name, u32 rva, const void *expected, size_t size)
{
    if (!installer->ok)
        return;
    if (memcmp(game_address(g_game, rva), expected, size) != 0) {
        log_mismatch(name, rva, expected, size);
        installer->ok = FALSE;
    }
}

static void patch_pointer(PatchInstaller *installer, const char *name, u32 rva, const void *expected_target, const void *replacement_target)
{
    /* x86 absolute operands contain relocated virtual addresses, not RVAs. */
    u32 expected = (u32)(uintptr_t)expected_target;
    u32 replacement = (u32)(uintptr_t)replacement_target;
    patch_bytes(installer, name, rva, &expected, &replacement, sizeof(replacement));
}

static void patch_branch(PatchInstaller *installer, const char *name, const BranchSite *site, u8 opcode, const void *replacement,
                         size_t replacement_size)
{
    i32 displacement;
    i32 actual_target;
    u8 *instruction = game_address(g_game, site->instruction);

    if (!installer->ok)
        return;
    /* Validate both the opcode and decoded original destination. */
    if (instruction[0] == opcode) {
        memcpy(&displacement, instruction + 1u, sizeof(displacement));
        actual_target = (i32)(site->instruction + 5u) + displacement;
        if (actual_target >= 0 && (u32)actual_target == site->target) {
            if (!patch_transaction_write(&installer->transaction, instruction, replacement, replacement_size)) {
                log_text("ERROR: could not write runtime patch at ");
                log_line(name);
                installer->ok = FALSE;
            }
            return;
        }
    }
    log_text("ERROR: runtime branch mismatch at ");
    log_line(name);
    log_hex32("  RVA=", site->instruction);
    installer->ok = FALSE;
}

static void redirect_frame_read(PatchInstaller *installer, const char *name, u32 rva, BOOL preserves_edi)
{
    static const u8 virtual_call[] = {0x8B, 0x01, 0xFF, 0x50, 0x78};
    static const u8 virtual_call_with_push[] = {0x8B, 0x01, 0x57, 0xFF, 0x50, 0x78};
    u8 replacement[6] = {0xE8, 0, 0, 0, 0, 0};
    const u8 *expected = virtual_call;
    size_t size = sizeof(virtual_call);

    if (preserves_edi) {
        /* The tracer update has PUSH EDI between vtable load and virtual call. */
        expected = virtual_call_with_push;
        size = sizeof(virtual_call_with_push);
        replacement[0] = 0x57;
        replacement[1] = 0xE8;
        encode_rel32(&replacement[2], game_address(g_game, rva + 6u), get_retail_visual_frame);
    } else {
        /* ECX already contains GameClient* and the helper returns its value in EAX. */
        encode_rel32(&replacement[1], game_address(g_game, rva + 5u), get_retail_visual_frame);
    }
    patch_bytes(installer, name, rva, expected, replacement, size);
}

static void log_incoming_timing(void)
{
    const TimingLayout *timing = &g_game->timing;
    log_u32("Incoming client FPS=", load_u32(game_address(g_game, timing->client_fps)));
    log_u32("Incoming W3D milliseconds/client-frame=", load_u32(game_address(g_game, timing->w3d_milliseconds_per_frame)));
    log_hex32("Incoming client-FPS float bits=", load_u32(game_address(g_game, timing->client_fps_float)));
    log_hex32("Incoming audio milliseconds/client-frame bits=", load_u32(game_address(g_game, timing->audio_milliseconds_per_frame)));
    log_hex32("Incoming visual seconds/client-frame bits=", load_u32(game_address(g_game, timing->visual_seconds_per_frame)));
}

static void install_continuous_visuals(PatchInstaller *installer)
{
    const VisualLayout *visual = &g_game->visual;
    void *retail_step = game_address(g_game, visual->retail_step);

    /* These systems integrate motion continuously and therefore need 1/targetFPS. */
    patch_pointer(installer, "camera visual-step operand", visual->camera_step_operand, retail_step, &g_visual_client_step);
    patch_pointer(installer, "laser visual-step operand", visual->laser_step_operand, retail_step, &g_visual_client_step);
    patch_pointer(installer, "scripted-model visual-step operand", visual->model_step_operand, retail_step, &g_visual_client_step);
}

static void install_keyboard_timing(PatchInstaller *installer)
{
    static const u8 frame_increment[] = {0xFF, 0x86, 0x28, 0x0E, 0x00, 0x00};
    static const u8 frame_increment_patch[] = {0x90, 0x90, 0x90, 0x90, 0x90, 0x90};
    const KeyboardLayout *keyboard = &g_game->keyboard;
    u8 poll_patch[5] = {0xE8, 0, 0, 0, 0};
    u8 repeat_patch[5] = {0xE8, 0, 0, 0, 0};

    g_original_keyboard_poll = (KeyboardPollFn)game_address(g_game, keyboard->hardware_poll.target);
    g_original_keyboard_check_repeat = (KeyboardCheckRepeatFn)game_address(g_game, keyboard->check_repeat.target);

    encode_rel32(&poll_patch[1], game_address(g_game, keyboard->hardware_poll.instruction + 5u), poll_keyboard_at_retail_rate);
    encode_rel32(&repeat_patch[1], game_address(g_game, keyboard->check_repeat.instruction + 5u), check_keyboard_repeat_at_retail_rate);

    patch_bytes(installer, "keyboard private-frame increment", keyboard->input_frame_increment, frame_increment, frame_increment_patch,
                sizeof(frame_increment));
    patch_branch(installer, "keyboard hardware-poll call", &keyboard->hardware_poll, 0xE8, poll_patch, sizeof(poll_patch));
    patch_branch(installer, "keyboard autorepeat call", &keyboard->check_repeat, 0xE8, repeat_patch, sizeof(repeat_patch));
}

static void install_audio_timing(PatchInstaller *installer)
{
    const AudioLayout *audio = &g_game->audio;
    void *update_function = game_address(g_game, audio->update_function);

    g_original_audio_update = (AudioUpdateFn)update_function;
    patch_pointer(installer, "SageAudioManager update vtable entry", audio->update_vtable_entry, update_function, update_audio_at_retail_rate);
}

static void patch_entry_jump(PatchInstaller *installer, const char *name, u32 function_rva, const void *target)
{
    static const u8 expected[] = {0x80, 0x7C, 0x24, 0x08, 0x00};
    u8 replacement[sizeof(expected)] = {0xE9, 0, 0, 0, 0};

    encode_rel32(&replacement[1], game_address(g_game, function_rva + 5u), target);
    patch_bytes(installer, name, function_rva, expected, replacement, sizeof(replacement));
}

/* Native conversion's callers can retain other XMM registers. Return the
 * calculated float as bits behind a complete FP guard, then load exactly one
 * result onto the restored x87 stack in the explicit machine entry. */
static u32 __attribute__((used, noinline)) variable_audio_delta_bits(u32 current, u32 previous)
{
    u8 saved[527];
    void *aligned = (void *)(((uintptr_t)saved + 15u) & ~(uintptr_t)15u);
    __asm__ __volatile__("fxsave (%0)" ::"r"(aligned) : "memory");
    struct kwfps_render_snapshot *snapshot=render_clock_current();
    struct sg_clock local;
    struct sg_clock *clock=&g_frame_clock;
    if (snapshot) {local=snapshot->clock;clock=&local;}
    sg_clock_sample(clock, current);
    u32 frames = current - previous;
    uint64_t ticks = frames <= 0x7fffffffu && frames <= clock->frame ? sg_clock_span(clock, frames) : 0;
    float value = (float)((double)ticks * 1000.0 / (double)SG_TIMEBASE);
    u32 bits;
    memcpy(&bits, &value, 4);
    __asm__ __volatile__("fxrstor (%0)" ::"r"(aligned) : "memory");
    return bits;
}
static float STDCALL __attribute__((naked)) variable_audio_delta(u32 current __attribute__((unused)), u32 previous __attribute__((unused)))
{
    __asm__ volatile("pushl 8(%esp)\n\tpushl 8(%esp)\n\t"
                     "call " FPS_ASM_SYMBOL(variable_audio_delta_bits) "\n\taddl $8,%esp\n\t"
                                                                       "pushl %eax\n\tflds (%esp)\n\taddl $4,%esp\n\tret $8\n\t");
}
static void install_variable_audio_clock(PatchInstaller *installer)
{
    if (!g_config->stall_guard || !installer->ok)
        return;
    u32 site = g_game->audio.frame_delta_block;
    u8 expected[43], replacement[43];
    memcpy(expected, g_game->audio.frame_delta_expected, sizeof(expected));
    /* Discovery proved the entire block before any patch was published. */
    memset(replacement, 0x90, sizeof(replacement));
    replacement[0] = 0xFF;
    replacement[1] = 0x76;
    replacement[2] = 0x38; /* previous */
    replacement[3] = 0x50;
    replacement[4] = 0xE8; /* current in EAX */
    encode_rel32(replacement + 5, game_address(g_game, site + 9u), variable_audio_delta);
    replacement[9] = 0xD9;
    replacement[10] = 0x5D;
    replacement[11] = 0xFC;
    patch_bytes(installer, "continuous frame-delta clock", site, expected, replacement, sizeof(replacement));
}

static void install_camera_timing(PatchInstaller *installer)
{
    static const u8 camera_adjust_instruction[] = {0xD8, 0x8F, 0x14, 0x0B, 0x00, 0x00};
    static const u8 shake_instruction[] = {0xF3, 0x0F, 0x59, 0x05};
    const CameraInputLayout *camera = &g_game->camera_input;
    void *view;
    void **vtable;
    void **scroll_entry;
    uintptr_t module_base;
    uintptr_t entry_address;
    u32 entry_rva;
    void *scroll_function;

    if (!installer->ok)
        return;

    /*
     * Runtime configuration is reached after W3DView construction. Resolve
     * its actual derived-class vtable rather than assuming a fixed .rdata RVA,
     * then prove that slot 0x14 still points at the signature-found scrollBy.
     */
    view = active_w3d_view();
    if (view == NULL) {
        log_line("ERROR: live W3DView pointer is null");
        installer->ok = FALSE;
        return;
    }
    vtable = *(void ***)view;
    scroll_entry = &vtable[W3D_VIEW_SCROLL_BY_SLOT];
    module_base = (uintptr_t)g_game->module;
    entry_address = (uintptr_t)scroll_entry;
    if (entry_address < module_base || entry_address - module_base > g_game->pe_size_of_image - sizeof(void *)) {
        log_line("ERROR: W3DView scrollBy vtable entry is outside the game image");
        installer->ok = FALSE;
        return;
    }
    entry_rva = (u32)(entry_address - module_base);
    scroll_function = game_address(g_game, camera->scroll_by_function);
    g_original_scroll_by = (W3DViewScrollByFn)scroll_function;
    patch_pointer(installer, "W3DView scrollBy vtable entry", entry_rva, scroll_function, scroll_by_at_retail_speed);

    /*
     * Only the held-key behaviors are replaced. The mouse-wheel handler keeps
     * calling the stock zoomIn/zoomOut methods once per physical wheel detent.
     */
    patch_entry_jump(installer, "held zoom-in behavior", camera->zoom_in_behavior_function, held_zoom_in_at_retail_speed);
    patch_entry_jump(installer, "held zoom-out behavior", camera->zoom_out_behavior_function, held_zoom_out_at_retail_speed);

    /* The live GlobalData fields are changed later, after all code writes succeed. */
    expect_bytes(installer, "camera height-adjust instruction", camera->camera_adjust_instruction, camera_adjust_instruction,
                 sizeof(camera_adjust_instruction));

    /* Preserve the retail 30 Hz camera-shake half-life at the raised client rate. */
    expect_bytes(installer, "camera shake damping instruction", camera->shake_decay_operand - sizeof(shake_instruction), shake_instruction,
                 sizeof(shake_instruction));
    patch_pointer(installer, "camera shake damping operand", camera->shake_decay_operand, game_address(g_game, camera->retail_shake_decay),
                  &g_camera_shake_decay);
}

static void install_frame_authored_effects(PatchInstaller *installer)
{
    const VisualLayout *visual = &g_game->visual;

    /* Keep all stored and compared timestamps in the same synthetic domain. */
    redirect_frame_read(installer, "tracer reset frame read", visual->tracer_reset_frame_call, FALSE);
    redirect_frame_read(installer, "tracer update frame read", visual->tracer_update_frame_call, TRUE);
    redirect_frame_read(installer, "cloud-effect frame read", visual->cloud_frame_call, FALSE);
    redirect_frame_read(installer, "Anim2D timestamp frame read", visual->anim2d_timestamp_frame_call, FALSE);
    redirect_frame_read(installer, "Anim2D update frame read", visual->anim2d_update_frame_call, FALSE);
}

static void install_particle_and_cursor_timing(PatchInstaller *installer)
{
    static const u8 gpu_opcode[] = {0x0F, 0xAF, 0x05};
    static const u8 radius_opcode[] = {0xD8, 0x0D};
    const VisualLayout *visual = &g_game->visual;
    u8 particle_patch[5] = {0xE8, 0, 0, 0, 0};

    /* Gate only CPU simulation; W3D buffer preparation remains per-client-frame. */
    encode_rel32(&particle_patch[1], game_address(g_game, visual->particle_simulation.instruction + 5u), update_particles_at_retail_rate);
    patch_branch(installer, "FX particle simulation call", &visual->particle_simulation, 0xE8, particle_patch, sizeof(particle_patch));

    expect_bytes(installer, "GPU particle expiry instruction", visual->gpu_particle_fps_instruction, gpu_opcode, sizeof(gpu_opcode));
    patch_pointer(installer, "GPU particle client-FPS operand", visual->gpu_particle_fps_operand, game_address(g_game, g_game->timing.client_fps),
                  &g_retail_visual_fps);

    /* Radius decal periods are milliseconds, so convert with targetFPS/1000. */
    expect_bytes(installer, "radius-cursor throb instruction", visual->radius_cursor_fps_instruction, radius_opcode, sizeof(radius_opcode));
    patch_pointer(installer, "radius-cursor frames-per-millisecond operand", visual->radius_cursor_fps_operand,
                  game_address(g_game, visual->retail_frames_per_millisecond), &g_client_frames_per_millisecond);
}

static void install_phase_scheduler(PatchInstaller *installer)
{
    static const u8 batch_expected[] = {0x8D, 0x47, 0xFF, 0x0F, 0xAF, 0xC1, 0x99, 0x6A, 0x06, 0x5E, 0xF7,
                                        0xFE, 0x40, 0x6B, 0xC0, 0x06, 0x99, 0xF7, 0xF9, 0x8B, 0xF0, 0x46};
    static const u8 interpolation_expected[] = {0xF3, 0x0F, 0x2A, 0x41, 0x40};
    static const u8 flush_template[] = {0xA1, 0,    0,    0,    0,    0x33, 0xD2, 0xF7, 0x35, 0,    0,    0,    0,
                                        0x6A, 0x06, 0x8B, 0xC8, 0x58, 0x99, 0xF7, 0xF9, 0x5F, 0x8B, 0xC8, 0x8B, 0x45,
                                        0x08, 0x99, 0xF7, 0xF9, 0x85, 0xD2, 0x75, 0x05, 0xE8, 0,    0,    0,    0};
    const SchedulerLayout *scheduler = &g_game->scheduler;
    u8 batch_patch[sizeof(batch_expected)];
    u8 interpolation_patch[sizeof(interpolation_expected)] = {0xE9, 0, 0, 0, 0};
    u8 flush_expected[sizeof(flush_template)];
    u8 flush_patch[sizeof(flush_template)];
    u32 batch_rva = scheduler->phase_batch_block;
    u32 interpolation_rva = scheduler->phase_interpolation_function;
    u32 flush_rva = scheduler->client_slice_flush.instruction - 34u;

    /*
     * Original register contract at KW 1.02 Steam VA 0x006560A6:
     *   EDI = first phase already dispatched, ECX = targetFPS / 15.
     * The following loop expects ESI to contain the exclusive phase limit.
     * __stdcall preserves EDI and cleans the two pushed arguments.
     */
    memset(batch_patch, 0x90, sizeof(batch_patch));
    batch_patch[0] = 0x51;
    batch_patch[1] = 0x57;
    batch_patch[2] = 0xE8;
    encode_rel32(&batch_patch[3], game_address(g_game, batch_rva + 7u), get_phase_batch_limit);
    batch_patch[7] = 0x8B;
    batch_patch[8] = 0xF0;
    /* Remaining bytes are NOPs; execution rejoins at the original +22. */

    /*
     * Tail-jump through the native-register-preserving entry. Its RET returns
     * directly to the leaf's original caller with all original GPRs intact.
     */
    encode_rel32(&interpolation_patch[1], game_address(g_game, interpolation_rva + 5u), update_phase_interpolation);

    memcpy(flush_expected, flush_template, sizeof(flush_expected));
    encode_u32(&flush_expected[1], (u32)(uintptr_t)game_address(g_game, g_game->timing.client_fps));
    encode_u32(&flush_expected[9], (u32)(uintptr_t)game_address(g_game, g_game->timing.logic_fps));
    encode_rel32(&flush_expected[35], game_address(g_game, flush_rva + 39u), game_address(g_game, scheduler->client_slice_flush.target));

    /*
     * At KW 1.02 Steam VA 0x005EF10F, [EBP+8] is the current phase and the
     * function's saved EDI is still on the stack. The replacement asks whether
     * this phase ends the current client slice, restores EDI at the original
     * point, and conditionally calls the decoded original sub_6DE5B1 target.
     */
    memset(flush_patch, 0x90, sizeof(flush_patch));
    flush_patch[0] = 0xFF;
    flush_patch[1] = 0x75;
    flush_patch[2] = 0x08;
    flush_patch[3] = 0xE8;
    encode_rel32(&flush_patch[4], game_address(g_game, flush_rva + 8u), is_client_slice_end);
    flush_patch[8] = 0x5F;
    flush_patch[9] = 0x85;
    flush_patch[10] = 0xC0;
    flush_patch[11] = 0x74;
    flush_patch[12] = 0x05;
    flush_patch[13] = 0xE8;
    encode_rel32(&flush_patch[14], game_address(g_game, flush_rva + 18u), game_address(g_game, scheduler->client_slice_flush.target));
    /* The trailing NOPs rejoin at +39 with the original stack already restored. */

    patch_bytes(installer, "logic-phase batching block", batch_rva, batch_expected, batch_patch, sizeof(batch_patch));
    patch_bytes(installer, "logic-phase interpolation function", interpolation_rva, interpolation_expected, interpolation_patch,
                sizeof(interpolation_patch));
    patch_bytes(installer, "client-slice Drawable flush block", flush_rva, flush_expected, flush_patch, sizeof(flush_patch));
}

static void install_w3d_clock(PatchInstaller *installer)
{
    static const u8 special_template[] = {0xA1, 0, 0, 0, 0, 0x03, 0x05, 0, 0, 0, 0, 0x50, 0xA3, 0, 0, 0, 0};
    static const u8 normal_template[] = {0xA1, 0, 0, 0, 0, 0x0F, 0xAF, 0xC6, 0x01, 0x05, 0, 0, 0, 0, 0xFF, 0x35, 0, 0, 0, 0};
    const W3DClockLayout *clock = &g_game->w3d_clock;
    u32 accumulated = (u32)(uintptr_t)game_address(g_game, g_game->timing.w3d_accumulated_time_ms);
    u32 live_step = (u32)(uintptr_t)game_address(g_game, g_game->timing.w3d_milliseconds_per_frame);
    u8 special_expected[sizeof(special_template)];
    u8 normal_expected[sizeof(normal_template)];
    u8 special_patch[sizeof(special_template)];
    u8 normal_patch[sizeof(normal_template)];

    /*
     * Both overwritten blocks end immediately before an existing
     * W3D_SetCurrentTimeMs call. advance_w3d_time is __stdcall, returns the new
     * accumulated time in EAX, and cleans its one argument; PUSH EAX restores
     * the original setter's stack argument.
     */
    memcpy(special_expected, special_template, sizeof(special_expected));
    encode_u32(&special_expected[1], accumulated);
    encode_u32(&special_expected[7], live_step);
    encode_u32(&special_expected[13], accumulated);
    memset(special_patch, 0x90, sizeof(special_patch));
    special_patch[0] = 0x6A;
    special_patch[1] = 0x01;
    special_patch[2] = 0xE8;
    encode_rel32(&special_patch[3], game_address(g_game, clock->special_advance_block + 7u), advance_w3d_time);
    special_patch[7] = 0x50;

    /* ESI is the normal path's client-frame delta and is callee-saved. */
    memcpy(normal_expected, normal_template, sizeof(normal_expected));
    encode_u32(&normal_expected[1], live_step);
    encode_u32(&normal_expected[10], accumulated);
    encode_u32(&normal_expected[16], accumulated);
    memset(normal_patch, 0x90, sizeof(normal_patch));
    normal_patch[0] = 0x56;
    normal_patch[1] = 0xE8;
    encode_rel32(&normal_patch[2], game_address(g_game, clock->normal_advance_block + 6u), advance_w3d_time);
    normal_patch[6] = 0x50;

    patch_bytes(installer, "special W3D time advance", clock->special_advance_block, special_expected, special_patch, sizeof(special_patch));
    patch_bytes(installer, "normal W3D time advance", clock->normal_advance_block, normal_expected, normal_patch, sizeof(normal_patch));
}

static void install_frame_limiter(PatchInstaller *installer)
{
    static const u8 display_branch[] = {0x7D, 0x13};
    static const u8 display_patch[] = {0xEB, 0x13};
    static const u8 interval_template[] = {0xDB, 0x86, 0x64, 0x01, 0x00, 0x00, 0x8B, 0xD8, 0xD8, 0x0D, 0, 0, 0,
                                           0,    0xD8, 0x3D, 0,    0,    0,    0,    0xE8, 0,    0,    0, 0};
    const PacingLayout *pacing = &g_game->pacing;
    u8 interval_expected[sizeof(interval_template)];
    u8 interval_patch[sizeof(interval_template)];

    /* Remove the independent 29 ms presentation wait but retain its timestamp update. */
    patch_bytes(installer, "display limiter branch", pacing->display_limiter_branch, display_branch, display_patch, sizeof(display_patch));

    memcpy(interval_expected, interval_template, sizeof(interval_expected));
    encode_u32(&interval_expected[10], (u32)(uintptr_t)game_address(g_game, pacing->network_scale));
    encode_u32(&interval_expected[16], (u32)(uintptr_t)game_address(g_game, pacing->milliseconds_per_logic_frame));
    encode_rel32(&interval_expected[21], game_address(g_game, pacing->limiter_interval_block + sizeof(interval_expected)),
                 game_address(g_game, pacing->limiter_conversion_target));

    memset(interval_patch, 0x90, sizeof(interval_patch));
    interval_patch[0] = 0x8B;
    interval_patch[1] = 0xD8; /* Preserve timeGetTime() in EBX. */
    interval_patch[2] = 0x56; /* GameEngine * from ESI. */
    interval_patch[3] = 0xE8;
    encode_rel32(&interval_patch[4], game_address(g_game, pacing->limiter_interval_block + 8u), get_retail_limiter_interval);
    patch_bytes(installer, "retail frame-limiter interval", pacing->limiter_interval_block, interval_expected, interval_patch,
                sizeof(interval_patch));
}

BOOL game_patches_install(const GameLayout *game, const FpsConfig *config)
{
    PatchInstaller installer;

    /* Bootstrap and session hooks can both arrive; code bytes are patched once. */
    if (g_installed)
        return TRUE;
    if (game == NULL || config == NULL || !select_camera_rate_constants(config->target_fps)) {
        return FALSE;
    }
    g_game = game;
    g_config = config;
    log_incoming_timing();

    g_visual_client_step = 1.0f / (float)config->target_fps;
    g_client_frames_per_millisecond = (float)config->target_fps / 1000.0f;
    patch_transaction_init(&installer.transaction);
    installer.ok = TRUE;

    install_continuous_visuals(&installer);
    install_keyboard_timing(&installer);
    install_audio_timing(&installer);
    install_variable_audio_clock(&installer);
    install_camera_timing(&installer);
    install_frame_authored_effects(&installer);
    install_particle_and_cursor_timing(&installer);
    install_phase_scheduler(&installer);
    install_w3d_clock(&installer);
    install_frame_limiter(&installer);

    /* No live timing globals have been changed yet, so rollback is complete. */
    if (!installer.ok)
        goto rollback;

    g_installed = TRUE;
    log_line("FPS patch installed successfully");
    return TRUE;

rollback:
    log_line("ERROR: patch installation failed; rolling back static patches");
    patch_transaction_rollback(&installer.transaction);
    return FALSE;
}

static void apply_live_camera_settings(void)
{
    u8 *global_data;
    float *camera_adjust;
    float *keyboard_rotate;

    if (g_game == NULL || g_config == NULL)
        return;
    global_data = *(u8 **)game_address(g_game, g_game->timing.global_data_pointer);
    if (global_data == NULL)
        return;

    camera_adjust = (float *)(global_data + GLOBAL_DATA_CAMERA_ADJUST_SPEED);
    keyboard_rotate = (float *)(global_data + GLOBAL_DATA_KEYBOARD_CAMERA_ROTATE_SPEED);

    /*
     * A session/configuration reload may restore authored GlobalData values.
     * Capture a changed incoming value, but do not mistake our own previously
     * applied coefficient for a new retail baseline.
     */
    if (!g_camera_settings_captured || load_u32(camera_adjust) != load_u32(&g_applied_camera_adjust_speed)) {
        g_retail_camera_adjust_speed = *camera_adjust;
    }
    if (!g_camera_settings_captured || load_u32(keyboard_rotate) != load_u32(&g_applied_keyboard_rotate_speed)) {
        g_retail_keyboard_rotate_speed = *keyboard_rotate;
    }

    g_applied_camera_adjust_speed = normalize_camera_adjust_speed(g_retail_camera_adjust_speed, active_client_fps());
    g_applied_keyboard_rotate_speed = g_retail_keyboard_rotate_speed * g_camera_scroll_scale;
    *camera_adjust = g_applied_camera_adjust_speed;
    *keyboard_rotate = g_applied_keyboard_rotate_speed;
    g_camera_settings_captured = TRUE;
}

void game_patches_reset_state(void)
{
    if (!render_clock_source_barrier()) return;
    if (g_render_clock_session!=UINT32_MAX) ++g_render_clock_session;
    if (g_config != NULL) {
        sg_reset(&g_stall, g_config->target_fps);
        sg_clock_reset(&g_frame_clock, g_config->target_fps);
        g_guard_particle_fraction = g_guard_audio_fraction = SG_TIMEBASE - SG_TIMEBASE * g_retail_visual_fps / g_config->target_fps;
        (void)select_camera_rate_constants(g_config->target_fps);
        g_visual_client_step = 1.0f / (float)g_config->target_fps;
        g_client_frames_per_millisecond = (float)g_config->target_fps / 1000.0f;
        /* Seed so particle simulation runs on the first client frame of a session. */
        g_particle_update_accumulator = g_config->target_fps - g_retail_visual_fps;
        /* Seed so audio service runs before the first logic-phase slice. */
        g_audio_update_accumulator = g_config->target_fps - g_retail_visual_fps;
        g_w3d_time_remainder = 0;
        g_limiter_interval_remainder = 0;
        g_limiter_interval_divisor = 0;
        g_diag_started = FALSE;
        g_diag_start = g_diag_limiter_calls = g_diag_phases = g_diag_cycles = 0;
        g_diag_phase_mask = g_diag_bad_phase = 0;
        reset_keyboard_clock();
        /* First direct reader gets floor(990/FPS); the hook distributes remainder. */
        *(u32 *)game_address(g_game, g_game->timing.w3d_milliseconds_per_frame) = W3D_RETAIL_MILLISECONDS_PER_SECOND / g_config->target_fps;
        apply_live_camera_settings();
    }
}

/* Only called at the first interpolation point of the next native phase cycle.
 * No phases are invoked here. Native dispatch and readiness control remain in
 * charge. Preserve the private leaf's complete FP environment around powf and
 * frame-clock sampling; the enclosing entry retains every GPR. */
static void stall_apply_pending(void *engine_pointer)
{
    u8 saved[527];
    void *aligned = (void *)(((uintptr_t)saved + 15u) & ~(uintptr_t)15u);
    __asm__ __volatile__("fxsave (%0)" ::"r"(aligned) : "memory");
#ifdef _WIN32
    DWORD saved_error = GetLastError();
#endif
    if (timeGetTime() - g_stall.previous >= 500u)
        sg_gap(&g_stall);
    u32 rate = g_stall.pending;
    u8 *engine = engine_pointer;
    u8 *global_data = *(u8 **)game_address(g_game, g_game->timing.global_data_pointer);
    if (rate >= SG_MIN_FPS && rate <= g_stall.requested && (rate + 15u == g_stall.active || rate == g_stall.active + 15u) && global_data &&
        render_clock_source_barrier()) {
        frame_clock_sample_current();
        if (sg_clock_change(&g_frame_clock, rate)) {
            sg_commit(&g_stall);
            const TimingLayout *timing = &g_game->timing;
            *(u32 *)game_address(g_game, timing->client_fps) = rate;
            *(float *)game_address(g_game, timing->client_fps_float) = (float)rate;
            *(float *)game_address(g_game, timing->audio_milliseconds_per_frame) = 1000.0f / (float)rate;
            *(float *)game_address(g_game, timing->visual_seconds_per_frame) = 1.0f / (float)rate;
            *(u32 *)(global_data + GLOBAL_DATA_FPS_LIMIT) = rate;
            *(u32 *)(engine + ENGINE_MAX_UPDATE_FPS) = rate;
            *(u32 *)(engine + ENGINE_NOMINAL_CLIENT_FRAMES_PER_LOGIC_TICK) = rate / LOGIC_FPS;
            *(u32 *)(engine + ENGINE_PACING_UPDATE_MULTIPLIER) = rate / LOGIC_FPS;
            g_visual_client_step = 1.0f / (float)rate;
            g_client_frames_per_millisecond = (float)rate / 1000.0f;
            (void)select_camera_rate_constants(rate);
            apply_live_camera_settings();
            *(u32 *)game_address(g_game, timing->w3d_milliseconds_per_frame) =
                (g_w3d_time_remainder + (SG_TIMEBASE / rate) * W3D_RETAIL_MILLISECONDS_PER_SECOND) / SG_TIMEBASE;
        }
    }
#ifdef _WIN32
    SetLastError(saved_error);
#endif
    __asm__ __volatile__("fxrstor (%0)" ::"r"(aligned) : "memory");
}
