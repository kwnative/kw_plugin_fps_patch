/* SPDX-FileCopyrightText: 2026 N.Leiten
 * SPDX-License-Identifier: LicenseRef-KW-Game-Plugin */
#include "../src/runtime/draw_hook_transaction.h"
#include "patch_tools_fixture.h"
#include <stdio.h>
int main(void)
{
    for (uint32_t mode = 0; mode < 3; ++mode) {
        for (uint32_t failure = 0; failure <= 3; ++failure) {
            unsigned char bytes[12] = {0}, original[12] = {0}, replacement[4] = {1, 2, 3, 4};
            struct patch_fixture f = {0};
            f.bytes = bytes;
            f.length = sizeof(bytes);
            f.mode = mode;
            struct kwf_host host;
            struct kwf_context context = fixture_context(&f, &host);
            struct fps_draw_hook_edit edits[3];
            for (uint32_t i = 0; i < 3; ++i)
                edits[i] = (struct fps_draw_hook_edit){(uintptr_t)(bytes + 4 * i), original + 4 * i, replacement, 4};
            uint32_t status = fps_draw_hooks_reserve(&context, edits, 3);
            if (mode == 2) {
                assert(status == KWF_UNSUPPORTED && !f.legacy_calls && !f.registry.count);
                assert(fps_draw_hooks_apply(&context, edits, 3) == KWF_UNSUPPORTED && !f.writes);
                continue;
            }
            assert(status == KWF_OK && f.registry.count == 3);
            f.fail_at = failure;
            status = fps_draw_hooks_apply(&context, edits, 3);
            assert(status == (failure ? KWF_ERROR : KWF_OK));
            if (failure)
                assert(!memcmp(bytes, original, sizeof(bytes)));
            else
                assert(!memcmp(bytes, replacement, 4) && !memcmp(bytes + 8, replacement, 4));
            if (mode)
                assert(f.reservations == 1 && f.transactions == 1 && !f.legacy_calls);
            else
                assert(f.legacy_calls >= 4 && !f.reservations && !f.transactions);
            kwf_registry_dispose(&f.registry);
        }
    }
    unsigned char bytes[8] = {0}, original[8] = {0}, replacement[4] = {1, 2, 3, 4};
    struct patch_fixture f = {0};
    f.bytes = bytes;
    f.length = sizeof(bytes);
    f.mode = 1;
    struct kwf_host host;
    struct kwf_context context = fixture_context(&f, &host);
    struct fps_draw_hook_edit edits[] = {{(uintptr_t)bytes, original, replacement, 4}, {(uintptr_t)(bytes + 4), original + 4, replacement, 4}};
    bytes[4] = 9;
    assert(fps_draw_hooks_reserve(&context, edits, 2) == KWF_CONFLICT && !f.registry.count);
    bytes[4] = 0;
    assert(fps_draw_hooks_reserve(&context, edits, 2) == KWF_OK);
    bytes[4] = 9;
    assert(fps_draw_hooks_apply(&context, edits, 2) == KWF_CONFLICT && !f.writes && !f.legacy_calls);
    bytes[4] = 0;
    struct kwf_patch_info info = {0};
    info.size = sizeof(info);
    assert(fps_patch_find_owner(&context, (uintptr_t)bytes, 4, &info) == KWF_OK && !info.written);
    assert(fps_patch_find_owner(&context, (uintptr_t)bytes, 8, &info) == KWF_CONFLICT);
    f.fail_at = 2;
    f.corrupt = 1;
    assert(fps_draw_hooks_apply(&context, edits, 2) == KWF_PATCH_ROLLBACK_INCOMPLETE);
    assert(f.logged == 1 && bytes[0] == 0xee && f.registry.patches[0].written && !f.legacy_calls);
    assert(fps_patch_find_owner(&context, (uintptr_t)bytes, 4, &info) == KWF_CONFLICT);
    kwf_registry_dispose(&f.registry);
    puts("PASS FPS loader SDK selection, legacy fallback, preflight, rollback, ownership and malformed-service refusal");
    return 0;
}
