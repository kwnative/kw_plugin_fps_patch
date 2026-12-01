/* SPDX-FileCopyrightText: 2026 N.Leiten
 * SPDX-License-Identifier: LicenseRef-KW-Game-Plugin */
#ifndef KW_FPS_DRAW_HOOK_TRANSACTION_H
#define KW_FPS_DRAW_HOOK_TRANSACTION_H
#include <kwf/plugin.h>
#include <string.h>

/* Call only after discovery has validated every memory span and the host has
 * reserved all ranges. Edits contain only branch encodings to compiled plugin
 * functions or data-slot pointers. The caller retains before/after storage for
 * the duration of this call. */
struct fps_draw_hook_edit {
    uintptr_t address;
    const void *before, *after;
    uint32_t size;
};

/* x86 rel32 arithmetic wraps modulo 2^32. Only branch instructions and NOP
 * padding are emitted here; the called behavior is compiled C/assembly. */
static inline int fps_draw_hook_encode_branch(unsigned char *out, uint32_t size, uintptr_t site,
                                              uintptr_t target, int call)
{
    uint32_t displacement;
    if (!out || size < 5u || size > 48u || site > UINT32_MAX - 5u || target > UINT32_MAX || !target)
        return 0;
    memset(out, 0x90, size);
    out[0] = call ? 0xe8u : 0xe9u;
    displacement = (uint32_t)target - ((uint32_t)site + 5u);
    memcpy(out + 1, &displacement, sizeof(displacement));
    return 1;
}

static inline uint32_t fps_draw_hooks_apply(const struct kwf_context *context,
                                             const struct fps_draw_hook_edit *edits, unsigned count)
{
    unsigned i, j;
    if (!context || !context->host || !context->host->write || !context->host->restore || !edits || !count || count > 16u)
        return KWF_ERROR;
    /* Refuse stale or overlapping plans before making the first change. The
     * host's expected-byte comparison is still authoritative at each write. */
    for (i = 0; i < count; ++i) {
        const struct fps_draw_hook_edit *edit = &edits[i];
        if (!edit->address || !edit->before || !edit->after || !edit->size || edit->size > 48u ||
            edit->address > UINTPTR_MAX - edit->size) return KWF_ERROR;
        for (j = 0; j < i; ++j) {
            const struct fps_draw_hook_edit *other = &edits[j];
            if (edit->address < other->address + other->size && other->address < edit->address + edit->size)
                return KWF_CONFLICT;
        }
        if (memcmp((const void *)edit->address, edit->before, edit->size)) return KWF_CONFLICT;
    }
    for (i = 0; i < count; ++i) {
        const struct fps_draw_hook_edit *edit = &edits[i];
        uint32_t result = context->host->write(context->owner, edit->address, edit->before, edit->after, edit->size);
        if (result != KWF_OK) {
            int rollback_failed = 0;
            while (i) {
                edit = &edits[--i];
                if (context->host->restore(context->owner, edit->address, edit->size) != KWF_OK)
                    rollback_failed = 1;
            }
            if (rollback_failed) {
                if (context->host->log) context->host->log(context->owner, "ERROR: draw hook rollback failed");
                return KWF_ERROR;
            }
            return result;
        }
    }
    return KWF_OK;
}
#endif
