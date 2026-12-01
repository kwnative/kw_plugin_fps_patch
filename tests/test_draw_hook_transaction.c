/* SPDX-FileCopyrightText: 2026 N.Leiten
 * SPDX-License-Identifier: LicenseRef-KW-Game-Plugin */
#include "../src/runtime/draw_hook_transaction.h"
#include <assert.h>
#include <stdio.h>

struct mock_host {
    unsigned calls, restores, fail_at, fail_rollback, logged;
    uintptr_t addresses[3];
    unsigned char originals[3][4], replacements[3][4];
};
static uint32_t KWF_CALL mock_write(void *owner, uintptr_t address, const void *before, const void *after, uint32_t size)
{
    struct mock_host *mock = owner;
    ++mock->calls;
    if (mock->calls == mock->fail_at || (mock->fail_rollback && mock->calls > mock->fail_at)) return KWF_CONFLICT;
    if (memcmp((void *)address, before, size)) return KWF_CONFLICT;
    assert(size == 4 && mock->calls <= 3);
    mock->addresses[mock->calls - 1] = address;
    memcpy(mock->originals[mock->calls - 1], before, size);
    memcpy(mock->replacements[mock->calls - 1], after, size);
    memcpy((void *)address, after, size);
    return KWF_OK;
}
static uint32_t KWF_CALL mock_restore(void *owner, uintptr_t address, uint32_t size)
{
    struct mock_host *mock = owner;
    ++mock->restores;
    if (mock->fail_rollback) return KWF_CONFLICT;
    for (unsigned i = 0; i < 3; ++i) {
        if (mock->addresses[i] == address && size == 4 && !memcmp((void *)address, mock->replacements[i], size)) {
            memcpy((void *)address, mock->originals[i], size);
            return KWF_OK;
        }
    }
    return KWF_CONFLICT;
}
static void KWF_CALL mock_log(void *owner, const char *message)
{
    struct mock_host *mock = owner;
    assert(message && *message);
    ++mock->logged;
}

int main(void)
{
    unsigned char memory[12] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
    const unsigned char original[12] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
    const unsigned char replacement[4] = {42, 43, 44, 45};
    struct mock_host mock = {0};
    struct kwf_host host = {0};
    struct kwf_context context = {0};
    struct fps_draw_hook_edit edits[3] = {
        {(uintptr_t)memory, original, replacement, 4},
        {(uintptr_t)(memory + 4), original + 4, replacement, 4},
        {(uintptr_t)(memory + 8), original + 8, replacement, 4}
    };
    unsigned char branch[9];
    uint32_t displacement;
    assert(fps_draw_hook_encode_branch(branch, sizeof(branch), 0x1000u, 0x2000u, 0));
    memcpy(&displacement, branch + 1, sizeof(displacement));
    assert(branch[0] == 0xe9 && displacement == 0xffbu && branch[5] == 0x90 && branch[8] == 0x90);
    assert(fps_draw_hook_encode_branch(branch, 5, 0x2000u, 0x1000u, 1));
    memcpy(&displacement, branch + 1, sizeof(displacement));
    assert(branch[0] == 0xe8 && displacement == (uint32_t)-0x1005);
    assert(!fps_draw_hook_encode_branch(branch, 4, 0x1000u, 0x2000u, 0));
    assert(!fps_draw_hook_encode_branch(branch, 5, UINT32_MAX - 4u, 0x1000u, 0));
    assert(!fps_draw_hook_encode_branch(branch, 5, 0x1000u, 0, 0));
    host.write = mock_write; host.restore = mock_restore; host.log = mock_log; context.host = &host; context.owner = &mock;
    assert(fps_draw_hooks_apply(&context, edits, 3) == KWF_OK && mock.calls == 3);
    assert(!memcmp(memory, replacement, 4) && !memcmp(memory + 8, replacement, 4));
    memcpy(memory, original, sizeof(memory)); mock.calls = 0; mock.fail_at = 2;
    assert(fps_draw_hooks_apply(&context, edits, 3) == KWF_CONFLICT && mock.calls == 2 && mock.restores == 1);
    assert(!memcmp(memory, original, sizeof(memory)) && !mock.logged);
    mock.calls = 0; mock.restores = 0; mock.fail_rollback = 1;
    assert(fps_draw_hooks_apply(&context, edits, 3) == KWF_ERROR && mock.logged == 1);
    memcpy(memory, original, sizeof(memory)); mock.calls = 0; mock.fail_at = 0; mock.fail_rollback = 0;
    memory[9] = 99;
    assert(fps_draw_hooks_apply(&context, edits, 3) == KWF_CONFLICT && mock.calls == 0);
    memory[9] = original[9]; edits[1].address = (uintptr_t)(memory + 2);
    assert(fps_draw_hooks_apply(&context, edits, 3) == KWF_CONFLICT && mock.calls == 0);
    assert(fps_draw_hooks_apply(NULL, edits, 3) == KWF_ERROR);
    puts("PASS draw hook transaction preflight, rollback and overlap rejection");
    return 0;
}
