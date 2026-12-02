/* SPDX-FileCopyrightText: 2026 N.Leiten
 * SPDX-License-Identifier: LicenseRef-KW-Game-Plugin */
#include "../src/runtime/draw_camera_bridge.c"
#include <stdio.h>

static unsigned char view[0x2450] __attribute__((aligned(16)));
static void *active_view = view;
static unsigned calls, pitch_calls, rebuild_calls;
static float moved[2];
static unsigned parts(void) { return 4; }
static int __attribute__((thiscall)) fake_scroll(void *v, const float *d)
{
    if (v != view || !d) return 0;
    moved[0] += d[0]; moved[1] += d[1]; ++calls;
    return 7;
}
static void __attribute__((thiscall)) fake_pitch(void *v) { if (v == view) ++pitch_calls; }
static void __attribute__((thiscall)) fake_rebuild(void *v) { if (v == view) ++rebuild_calls; }
static float fixture_delta __attribute__((used)) = 12, fixture_zoom __attribute__((used)) = 100;
static uint32_t fixture_object __attribute__((used)) = 0x12345678u;
static uint32_t fixture_eax __attribute__((used)), fixture_ecx __attribute__((used)), fixture_flags __attribute__((used));
static uint32_t fixture_xmm0 __attribute__((used)), fixture_xmm7 __attribute__((used));
static float fixture_x87 __attribute__((used));
static uint32_t fixture_mxcsr_before __attribute__((used)), fixture_mxcsr_after __attribute__((used));
static uint32_t fixture_pass = 100;
static void __attribute__((naked, used)) zoom_return(void)
{
    __asm__ volatile("movss %xmm2," CAMERA_SYMBOL(fixture_zoom) "\n\t"
                     "movl %eax," CAMERA_SYMBOL(fixture_eax) "\n\t"
                     "movl %ecx," CAMERA_SYMBOL(fixture_ecx) "\n\t"
                     "movd %xmm0," CAMERA_SYMBOL(fixture_xmm0) "\n\t"
                     "movd %xmm7," CAMERA_SYMBOL(fixture_xmm7) "\n\t"
                     "pushfl\n\tpopl " CAMERA_SYMBOL(fixture_flags) "\n\tret\n\t");
}
static void __attribute__((naked, noinline)) invoke_zoom(void)
{
    __asm__ volatile("pushl %ebp\n\tpushl %ebx\n\tpushl %esi\n\t"
                     "movl $" CAMERA_SYMBOL(fixture_delta) "+12,%ebp\n\t"
                     "movl $" CAMERA_SYMBOL(view) "+172,%ebx\n\t"
                     "movl $" CAMERA_SYMBOL(fixture_object) ",%esi\n\t"
                     "movl $0x3f800000,%eax\n\tmovd %eax,%xmm0\n\t"
                     "movl $0x40000000,%eax\n\tmovd %eax,%xmm7\n\t"
                     "fld1\n\tstmxcsr " CAMERA_SYMBOL(fixture_mxcsr_before) "\n\t"
                     "movss " CAMERA_SYMBOL(fixture_zoom) ",%xmm2\n\tstc\n\t"
                     "call " CAMERA_SYMBOL(camera_zoom_entry) "\n\t"
                     "fstps " CAMERA_SYMBOL(fixture_x87) "\n\tstmxcsr " CAMERA_SYMBOL(fixture_mxcsr_after) "\n\t"
                     "popl %esi\n\tpopl %ebx\n\tpopl %ebp\n\tret\n\t");
}
int main(void)
{
    if (!fps_camera_bridge_configure((uintptr_t)fake_scroll, (uintptr_t)fake_pitch, (uintptr_t)fake_rebuild,
                                     (uintptr_t)&active_view, (uintptr_t)zoom_return, &fixture_pass, parts)) return 1;
    SetLastError(4321);
    fps_camera_bridge_before_native(); fps_camera_bridge_before_extra();
    if (calls || pitch_calls || rebuild_calls || GetLastError() != 4321) return 1;
    float d[2] = {12, -8};
    SetLastError(4321);
    if (camera_scroll(view, d) != 7 || moved[0] != 3 || moved[1] != -2 || GetLastError() != 4321) return 1;
    fps_camera_bridge_before_native();
    for (unsigned i = 0; i < 3; ++i) fps_camera_bridge_before_extra();
    if (moved[0] != 12 || moved[1] != -8 || calls != 4) return 1;
    if (camera_scroll(view, d) != 7 || moved[0] != 15) return 1;
    ++fixture_pass;
    fps_camera_bridge_before_native();
    if (moved[0] != 15 || moved[1] != -10) return 1; /* New input remains pending despite timestamp rollover. */
    ++fixture_pass;
    fps_camera_bridge_before_native();
    if (moved[0] != 24 || moved[1] != -16) return 1; /* skipped draws drain at the next pass */
    *(float *)(view + 0x3c) = 100;
    *(float *)(view + 0x23dc) = 2;
    *(float *)(view + 0x54) = 3;
    SetLastError(8765);
    invoke_zoom();
    if (fixture_zoom != 97 || *(float *)(view + 0x3c) != 97 || fixture_eax != fixture_object ||
        fixture_ecx != (uintptr_t)&fixture_object || !(fixture_flags & 1u) ||
        fixture_xmm0 != 0x3f800000u || fixture_xmm7 != 0x40000000u || fixture_x87 != 1.0f ||
        fixture_mxcsr_before != fixture_mxcsr_after || GetLastError() != 8765) return 1;
    fps_camera_bridge_before_native();
    if (*(float *)(view + 0x3c) != 97) return 1; /* Keep newly captured zoom for the extra draws. */
    for (unsigned i = 0; i < 3; ++i) fps_camera_bridge_before_extra();
    if (*(float *)(view + 0x3c) != 88 || pitch_calls != 3 || rebuild_calls != 3) return 1;
    struct fps_camera_diagnostics diag;
    fps_camera_bridge_diagnostics(&diag);
    if (diag.scroll_split < 1 || diag.zoom_split < 1 || diag.extra_calls < 6 || diag.extra_pending < 6 || diag.extra_wrong_thread) return 1;
    fixture_zoom = 100;
    invoke_zoom();
    *(float *)(view + 0x3c) = 93; /* A separate zoom operation owns the new value. */
    fps_camera_bridge_before_extra();
    if (*(float *)(view + 0x3c) != 93 || pitch_calls != 3 || rebuild_calls != 3 || zoom.pending) return 1;
    fixture_zoom = 100;
    invoke_zoom();
    fps_camera_bridge_before_native();
    if (*(float *)(view + 0x3c) != 97) return 1;
    fps_camera_bridge_before_native();
    if (*(float *)(view + 0x3c) != 88 || zoom.pending) return 1; /* No extra draw: drain on a later native draw. */
    if (camera_scroll(view, d) != 7 || moved[0] != 27) return 1;
    active_view = NULL;
    fps_camera_bridge_before_extra();
    if (scroll.pending || moved[0] != 27) return 1;
    active_view = view;
    if (camera_scroll(view, d) != 7 || moved[0] != 30) return 1;
    fps_camera_bridge_cancel();
    fps_camera_bridge_before_extra();
    if (scroll.pending || moved[0] != 30) return 1;
    puts("PASS camera bridge x86 call, scroll conservation and zoom rebuild");
    return 0;
}
