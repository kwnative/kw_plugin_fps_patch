/* SPDX-FileCopyrightText: 2026 N.Leiten
 * SPDX-License-Identifier: LicenseRef-KW-Game-Plugin */
/* Synthetic PE-independent plan test. Layout discovery is tested separately
 * against the supplied PE images; no engine code is executed here. */
#include "../src/runtime/draw_native_plan.h"
#include <stdio.h>
#include "patch_tools_fixture.h"

static struct fps_draw_only_layout fixture_layout;
BOOL fps_draw_only_resolve(const GameLayout *game, struct fps_draw_only_layout *out)
{
    if (!game || !out) return FALSE;
    *out = fixture_layout;
    return TRUE;
}
struct mock_patch { uintptr_t address; uint32_t size; unsigned char original[64], replacement[64]; int written; };
struct mock_host { struct mock_patch patches[16]; unsigned count, writes, restores, fail_write; };
static uint32_t KWF_CALL mock_reserve(void *owner, uintptr_t address, uint32_t size)
{
    struct mock_host *mock = owner;
    if (mock->count >= 16 || size > 64) return KWF_ERROR;
    struct mock_patch *patch = &mock->patches[mock->count++];
    patch->address = address; patch->size = size;
    memcpy(patch->original, (const void *)address, size);
    return KWF_OK;
}
static uint32_t KWF_CALL mock_write(void *owner, uintptr_t address, const void *expected, const void *replacement, uint32_t size)
{
    struct mock_host *mock = owner;
    ++mock->writes;
    if (mock->writes == mock->fail_write) return KWF_CONFLICT;
    for (unsigned i = 0; i < mock->count; ++i) {
        struct mock_patch *patch = &mock->patches[i];
        if (patch->address != address || patch->size != size || patch->written) continue;
        if (memcmp((const void *)address, expected, size) || memcmp(patch->original, expected, size)) return KWF_CONFLICT;
        memcpy((void *)address, replacement, size);
        memcpy(patch->replacement, replacement, size);
        patch->written = 1;
        return KWF_OK;
    }
    return KWF_CONFLICT;
}
static uint32_t KWF_CALL mock_restore(void *owner, uintptr_t address, uint32_t size)
{
    struct mock_host *mock = owner;
    ++mock->restores;
    for (unsigned i = 0; i < mock->count; ++i) {
        struct mock_patch *patch = &mock->patches[i];
        if (patch->address != address || patch->size != size || !patch->written) continue;
        if (memcmp((const void *)address, patch->replacement, size)) return KWF_CONFLICT;
        memcpy((void *)address, patch->original, size);
        patch->written = 0;
        return KWF_OK;
    }
    return KWF_CONFLICT;
}

int main(void)
{
    u8 *image = VirtualAlloc(NULL, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (!image) return 77;
    GameLayout game = {0}; game.module = image; game.pe_size_of_image = 4096;
    fixture_layout.particle_call = 32; fixture_layout.terrain_tracks_call = 64; fixture_layout.camera_call = 96;
    fixture_layout.display_draw_slot = 128; fixture_layout.clock_advance = 160; fixture_layout.position_entry = 192;
    fixture_layout.matrix_cache = 224; fixture_layout.phase = 256;
    image[32] = image[64] = image[96] = 0xe8; image[160] = 0xa1;
    memcpy(image + 192, "\x56\x57\x8b\xf1\x33\xff", 6);
    memcpy(image + 224, "\x39\x9e\x34\x01\x00\x00", 6);
    memcpy(image + 256, "\xff\x45\x40\x8b\x0d", 5);
    uint32_t original_slot = (uint32_t)(uintptr_t)(image + 320);
    memcpy(image + 128, &original_slot, sizeof(original_slot));
    u8 snapshot[4096]; memcpy(snapshot, image, sizeof(snapshot));
    struct kwf_host host = {0}; host.reserve = mock_reserve; host.write = mock_write; host.restore = mock_restore;
    struct mock_host mock = {0};
    struct kwf_context context = {0}; context.host = &host; context.owner = &mock;
    context.game_image = (uintptr_t)image; context.game_image_size = game.pe_size_of_image;
    uintptr_t destination = (uintptr_t)(image + 512);
    struct fps_draw_native_targets targets = {destination, destination, destination, destination,
                                               destination, destination, destination, destination};
    struct fps_draw_native_plan plan;
    if (fps_draw_native_plan_prepare(&plan, &context, &game, &fixture_layout, &targets, original_slot) != KWF_OK ||
        mock.count != 8 || memcmp(snapshot, image, sizeof(snapshot))) return 1;
    image[256] ^= 1u;
    if (fps_draw_native_plan_activate(&plan, &context) != KWF_CONFLICT || mock.writes || mock.restores) return 1;
    image[256] ^= 1u;
    mock.fail_write = 7;
    if (fps_draw_native_plan_activate(&plan, &context) != KWF_CONFLICT || mock.restores != 6 ||
        memcmp(snapshot, image, sizeof(snapshot))) return 1;
    mock.writes = mock.restores = mock.fail_write = 0;
    if (fps_draw_native_plan_activate(&plan, &context) != KWF_OK || mock.writes != 8 || image[256] != 0xe9 || image[32] != 0xe8)
        return 1;
    for (unsigned i = 8; i; --i)
        if (mock_restore(&mock, plan.edits[i - 1].address, plan.edits[i - 1].size) != KWF_OK) return 1;
    if (memcmp(snapshot, image, sizeof(snapshot))) return 1;
    memset(&mock, 0, sizeof(mock));
    if (fps_draw_native_plan_prepare(&plan, &context, &game, &fixture_layout, &targets, original_slot + 1u) != KWF_CONFLICT || mock.count)
        return 1;
    memcpy(image + 700, "\x56\x8b\xf1", 3);
    if (fps_draw_native_reserve_matrix_entry(&context, 700) != KWF_OK || mock.count != 1 ||
        mock.patches[0].address != (uintptr_t)(image + 700) || mock.patches[0].size != 31) return 1;
    memset(&mock, 0, sizeof(mock));
    image[703] = 0xff; image[704] = 0x25;
    uint32_t protected_slot = (uint32_t)(uintptr_t)(image + 1000);
    memcpy(image + 705, &protected_slot, 4);
    if (fps_draw_native_reserve_matrix_entry(&context, 700) != KWF_OK || mock.count != 2 ||
        mock.patches[1].address != (uintptr_t)(image + 1000) || mock.patches[1].size != 4) return 1;
    memset(&mock, 0, sizeof(mock));
    protected_slot = (uint32_t)(uintptr_t)(image + 710);
    memcpy(image + 705, &protected_slot, 4);
    if (fps_draw_native_reserve_matrix_entry(&context, 700) != KWF_CONFLICT || mock.count) return 1;
    memset(&mock, 0, sizeof(mock));
    image[600] = 0xe8;
    if (fps_draw_native_plan_prepare(&plan, &context, &game, &fixture_layout, &targets, original_slot) != KWF_OK ||
        fps_draw_native_plan_add_tilt(&plan, &context, 600, destination) != KWF_OK || plan.count != 9 ||
        plan.edits[7].address != (uintptr_t)(image + 600) || plan.edits[8].address != (uintptr_t)(image + 256)) return 1;
    mock.fail_write = 9;
    if (fps_draw_native_plan_activate(&plan, &context) != KWF_CONFLICT || mock.restores != 8 || image[600] != 0xe8) return 1;
    memset(&mock, 0, sizeof(mock));
    struct fps_draw_camera_layout camera = {0};
    camera.scroll_target = 1200; camera.scroll_slot = 1300; camera.zoom_site = 1400;
    camera.zoom_pitch = 1600; camera.camera_rebuild = 1700;
    memcpy(image + camera.scroll_target, "\x55\x8b\xec\xa1", 4);
    memcpy(image + camera.zoom_pitch, "\x55\x8b\xec\xa1", 4);
    memcpy(image + camera.camera_rebuild, "\x55\x8b\xec\x83\xec\x3c\x53\x8b\xd9\x6a\x01", 11);
    uint32_t scroll_original = (uint32_t)(uintptr_t)(image + camera.scroll_target);
    memcpy(image + camera.scroll_slot, &scroll_original, 4);
    memcpy(image + camera.zoom_site, "\xf3\x0f\x5c\x55\xf4\x8b\x06\x8b\xce\xf3\x0f\x11\x53\x90", 14);
    if (fps_draw_native_plan_prepare(&plan, &context, &game, &fixture_layout, &targets, original_slot) != KWF_OK ||
        fps_draw_native_plan_add_tilt(&plan, &context, 600, destination) != KWF_OK ||
        fps_draw_native_plan_add_camera(&plan, &context, &camera, destination, destination) != KWF_OK ||
        plan.count != 11 || mock.count != 14 || plan.edits[10].address != (uintptr_t)(image + 256)) return 1;
    mock.fail_write = 11;
    if (fps_draw_native_plan_activate(&plan, &context) != KWF_CONFLICT || mock.restores != 10 ||
        memcmp(image + camera.scroll_slot, &scroll_original, 4) || image[camera.zoom_site] != 0xf3) return 1;
    for (unsigned fail = 1; fail <= plan.count; ++fail) {
        mock.writes = mock.restores = 0; mock.fail_write = fail;
        if (fps_draw_native_plan_activate(&plan, &context) != KWF_CONFLICT || mock.writes != fail ||
            mock.restores != fail - 1u || memcmp(image + camera.scroll_slot, &scroll_original, 4) ||
            image[camera.zoom_site] != 0xf3 || image[256] != 0xff) return 1;
    }
    mock.writes = mock.restores = mock.fail_write = 0;
    image[camera.zoom_site] ^= 1u;
    if (fps_draw_native_plan_activate(&plan, &context) != KWF_CONFLICT || mock.writes || mock.restores) return 1;
    image[camera.zoom_site] ^= 1u;
    if (fps_draw_native_plan_activate(&plan, &context) != KWF_OK || mock.writes != 11 || image[256] != 0xe9 ||
        image[camera.zoom_site] != 0xe9) return 1;
    for (unsigned i = plan.count; i; --i)
        if (mock_restore(&mock, plan.edits[i - 1].address, plan.edits[i - 1].size) != KWF_OK) return 1;
    if (memcmp(image + camera.scroll_slot, &scroll_original, 4) || image[camera.zoom_site] != 0xf3 || image[256] != 0xff) return 1;
    struct patch_fixture modern = {0};
    modern.bytes = image;
    modern.length = 4096;
    modern.mode = 1;
    context = fixture_context(&modern, &host);
    if (fps_draw_native_plan_prepare(&plan, &context, &game, &fixture_layout, &targets, original_slot) != KWF_OK ||
        fps_draw_native_plan_add_tilt(&plan, &context, 600, destination) != KWF_OK ||
        fps_draw_native_plan_add_camera(&plan, &context, &camera, destination, destination) != KWF_OK ||
        modern.registry.count != 14 || modern.reservations != 3 || modern.writes || modern.legacy_calls) return 1;
    u8 ready[4096];
    memcpy(ready, image, sizeof(ready));
    for (unsigned fail = 1; fail <= plan.count; ++fail) {
        modern.writes = 0;
        modern.fail_at = fail;
        if (fps_draw_native_plan_activate(&plan, &context) != KWF_ERROR || memcmp(ready, image, sizeof(ready)) ||
            modern.legacy_calls) return 1;
    }
    modern.writes = modern.fail_at = 0;
    if (fps_draw_native_plan_activate(&plan, &context) != KWF_OK || modern.writes != 11 || image[256] != 0xe9) return 1;
    struct kwf_patch_edit restore[FPS_DRAW_NATIVE_MAX_HOOKS];
    for (unsigned i = 0; i < plan.count; ++i)
        restore[i] = (struct kwf_patch_edit){sizeof(restore[i]), plan.edits[i].size, plan.edits[i].address,
                                           plan.edits[i].before, plan.edits[i].after};
    struct kwf_patch_report report = {0};
    report.size = sizeof(report);
    if (fixture_transact(&modern, restore, plan.count, KWF_PATCH_RESTORE, &report) != KWF_OK ||
        memcmp(ready, image, sizeof(ready))) return 1;
    kwf_registry_dispose(&modern.registry);
    protected_slot = (uint32_t)(uintptr_t)(image + 1000);
    memcpy(image + 705, &protected_slot, 4);
    if (kwf_reserve(&modern.registry, 2, protected_slot, 4) != KWF_OK ||
        fps_draw_native_reserve_matrix_entry(&context, 700) != KWF_CONFLICT || modern.registry.count != 1) return 1;
    kwf_registry_dispose(&modern.registry);
    puts("PASS native hook plan: SDK/legacy paths, 11-site failure injection, all-or-none guards and slot ownership");
    VirtualFree(image, 0, MEM_RELEASE);
    return 0;
}
