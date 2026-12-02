/* SPDX-FileCopyrightText: 2026 N.Leiten
 * SPDX-License-Identifier: LicenseRef-KW-Game-Plugin */
#include "draw_camera_bridge.h"
#include "draw_camera_motion.h"
#include <kwengine/hook_context.h>

typedef int (__attribute__((thiscall)) *camera_scroll_fn)(void *, const float *);
typedef void (__attribute__((thiscall)) *camera_update_fn)(void *);
static camera_scroll_fn original_scroll;
static camera_update_fn original_pitch, original_rebuild;
static void **view_global;
static fps_camera_parts_fn requested_parts;
static const volatile uint32_t *camera_pass_start;
static struct fps_camera_scroll scroll;
static struct fps_camera_zoom zoom;
static uint32_t scroll_pass;
static uint32_t scroll_calls, zoom_calls, zoom_entries, extra_steps;
static DWORD owner;
static uintptr_t zoom_continue __attribute__((used));

static int camera_current(void *view) { return view && view_global && *view_global == view; }
static int __attribute__((thiscall)) camera_scroll(void *view, const float *delta)
{
    if (!original_scroll) return 0;
    if (!delta || !camera_current(view) || (owner && owner != GetCurrentThreadId())) return original_scroll(view, delta);
    if (!owner) owner = GetCurrentThreadId();
    struct kwengine_hook_context saved;
    kwengine_hook_context_save(&saved);
    float part[2];
    int split = fps_camera_scroll_begin(&scroll, (uintptr_t)view, delta, requested_parts(),
                                        scroll.pending && scroll_pass == *camera_pass_start, part);
    if (split) ++scroll_calls;
    scroll_pass = *camera_pass_start;
    kwengine_hook_context_restore(&saved);
    return original_scroll(view, split ? part : delta);
}
static void __attribute__((used, noinline)) camera_zoom_split(void *view, float delta, float *value)
{
    /* The x86 entry has already saved the floating-point context; avoid a
     * second FXSAVE on every native height adjustment. */
    DWORD saved_error = GetLastError();
    ++zoom_entries;
    if (!value) goto done;
    if (!owner && camera_current(view)) owner = GetCurrentThreadId();
    if (!camera_current(view) || (owner && owner != GetCurrentThreadId()) ||
        !fps_camera_zoom_begin(&zoom, (uintptr_t)view, *value, -delta, requested_parts(), value)) *value -= delta;
    else ++zoom_calls;
done:
    SetLastError(saved_error);
}
uint32_t fps_camera_bridge_zoom_entries(void) { return zoom_entries; }
#define CAMERA_S1(x) #x
#define CAMERA_S(x) CAMERA_S1(x)
#define CAMERA_SYMBOL(x) CAMERA_S(__USER_LABEL_PREFIX__) #x
static void __attribute__((naked)) camera_zoom_entry(void)
{
    __asm__ volatile("pushfl\n\tpushal\n\tsubl $544,%esp\n\t"
                     "leal 15(%esp),%eax\n\tandl $-16,%eax\n\tfxsave (%eax)\n\t"
                     "movss %xmm2,528(%esp)\n\tleal 528(%esp),%eax\n\tpushl %eax\n\t"
                     "pushl -12(%ebp)\n\tleal -172(%ebx),%eax\n\tpushl %eax\n\t"
                     "call " CAMERA_SYMBOL(camera_zoom_split) "\n\taddl $12,%esp\n\t"
                     "leal 15(%esp),%eax\n\tandl $-16,%eax\n\tfxrstor (%eax)\n\t"
                     "movss 528(%esp),%xmm2\n\taddl $544,%esp\n\tpopal\n\tpopfl\n\t"
                     "movl (%esi),%eax\n\tmovl %esi,%ecx\n\tmovss %xmm2,-112(%ebx)\n\t"
                     "jmp *" CAMERA_SYMBOL(zoom_continue) "\n\t");
}
BOOL fps_camera_bridge_configure(uintptr_t scroll_target, uintptr_t pitch, uintptr_t rebuild, uintptr_t global,
                                 uintptr_t continuation, const volatile uint32_t *pass_start, fps_camera_parts_fn parts)
{
    if (!scroll_target || !pitch || !rebuild || !global || !continuation || !pass_start || !parts || original_scroll) return FALSE;
    original_scroll = (camera_scroll_fn)scroll_target; original_pitch = (camera_update_fn)pitch;
    original_rebuild = (camera_update_fn)rebuild; view_global = (void **)global;
    zoom_continue = continuation; camera_pass_start = pass_start; requested_parts = parts;
    return TRUE;
}
uintptr_t fps_camera_bridge_scroll_target(void) { return (uintptr_t)camera_scroll; }
uintptr_t fps_camera_bridge_zoom_target(void) { return (uintptr_t)camera_zoom_entry; }
static void camera_apply_zoom(void *view, int drain)
{
    if (!camera_current(view)) { fps_camera_zoom_cancel(&zoom); return; }
    float *value = (float *)((unsigned char *)view + 0x3cu), next;
    if (!fps_camera_zoom_take(&zoom, (uintptr_t)view, *value, drain, &next)) return;
    float *height = (float *)((unsigned char *)view + 0x50u);
    const float *factor = (const float *)((unsigned char *)view + 0x23dcu);
    const float *offset = (const float *)((unsigned char *)view + 0x54u);
    *height = *value * *factor - *offset;
    *value = next;
    original_pitch(view); original_rebuild(view);
}
static void camera_apply_scroll(void *view, int drain)
{
    if (!camera_current(view)) { fps_camera_scroll_cancel(&scroll); return; }
    float part[2];
    if (fps_camera_scroll_take(&scroll, (uintptr_t)view, drain, part)) (void)original_scroll(view, part);
}
void fps_camera_bridge_before_native(void)
{
    if ((!scroll.pending && !zoom.pending) || !view_global || !owner || owner != GetCurrentThreadId()) return;
    struct kwengine_hook_context saved;
    kwengine_hook_context_save(&saved);
    void *view = *view_global;
    if (scroll_pass != *camera_pass_start) camera_apply_scroll(view, 1);
    camera_apply_zoom(view, 1);
    kwengine_hook_context_restore(&saved);
}
void fps_camera_bridge_before_extra(void)
{
    if ((!scroll.pending && !zoom.pending) || !view_global || !owner || owner != GetCurrentThreadId()) return;
    struct kwengine_hook_context saved;
    kwengine_hook_context_save(&saved);
    void *view = *view_global;
    if ((scroll.view == (uintptr_t)view && scroll.pending) || (zoom.view == (uintptr_t)view && zoom.pending)) ++extra_steps;
    camera_apply_scroll(view, 0); camera_apply_zoom(view, 0);
    kwengine_hook_context_restore(&saved);
}
void fps_camera_bridge_cancel(void)
{
    fps_camera_scroll_cancel(&scroll);
    fps_camera_zoom_cancel(&zoom);
}
void fps_camera_bridge_counts(uint32_t *scroll_count, uint32_t *zoom_count, uint32_t *extra_count)
{
    if (scroll_count) *scroll_count = scroll_calls;
    if (zoom_count) *zoom_count = zoom_calls;
    if (extra_count) *extra_count = extra_steps;
}
