/* SPDX-FileCopyrightText: 2026 N.Leiten
 * SPDX-License-Identifier: LicenseRef-KW-Game-Plugin */
#ifndef KW_FPS_DRAW_HOOK_TRANSACTION_H
#define KW_FPS_DRAW_HOOK_TRANSACTION_H
#include "patch_service.h"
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

/* Prepare batches use the same exact snapshots as activation. This adapter's
 * bound is the existing private hook-plan capacity, not a loader registry cap. */
static inline uint32_t fps_draw_hooks_reserve(const struct kwf_context *context, const struct fps_draw_hook_edit *edits, unsigned count)
{
    if (!context || !context->host || !context->host->reserve || !edits || !count || count > 16u)
        return KWF_ERROR;
    const struct kwf_patch_tools *tools;
    uint32_t result = fps_patch_tools_get(context, &tools);
    if (result != KWF_OK)
        return result;
    struct kwf_patch_edit batch[16];
    for (unsigned i = 0; i < count; ++i) {
        if (!edits[i].address || !edits[i].before || !edits[i].after || !edits[i].size || edits[i].size > 48u ||
            edits[i].address > UINTPTR_MAX - edits[i].size)
            return KWF_ERROR;
        batch[i] = (struct kwf_patch_edit){sizeof(batch[i]), edits[i].size, edits[i].address, edits[i].before, edits[i].after};
    }
    if (tools) {
        struct kwf_patch_report report = {0};
        report.size = sizeof(report);
        return tools->reserve_batch(context->owner, batch, count, &report);
    }
    for (unsigned i = 0; i < count; ++i) {
        result = context->host->reserve(context->owner, edits[i].address, edits[i].size);
        if (result != KWF_OK)
            return result;
    }
    return KWF_OK;
}

static inline uint32_t fps_draw_hooks_apply(const struct kwf_context *context, const struct fps_draw_hook_edit *edits, unsigned count)
{
    unsigned i, j;
    if (!context || !context->host || !context->host->write || !context->host->restore || !edits || !count || count > 16u)
        return KWF_ERROR;
    const struct kwf_patch_tools *tools;
    uint32_t service_status = fps_patch_tools_get(context, &tools);
    if (service_status != KWF_OK)
        return service_status;
    if (tools) {
        struct kwf_patch_edit batch[16];
        for (i = 0; i < count; ++i) {
            if (edits[i].size > 48u)
                return KWF_ERROR;
            batch[i] = (struct kwf_patch_edit){sizeof(batch[i]), edits[i].size, edits[i].address, edits[i].before, edits[i].after};
        }
        struct kwf_patch_report report = {0};
        report.size = sizeof(report);
        uint32_t result = tools->transact(context->owner, batch, count, KWF_PATCH_APPLY, &report);
        if (result == KWF_PATCH_ROLLBACK_INCOMPLETE && context->host->log)
            context->host->log(context->owner, "ERROR: loader reports incomplete draw hook rollback; owned code retained");
        return result;
    }
    /* Refuse stale or overlapping plans before making the first change. The
     * host's expected-byte comparison is still authoritative at each write. */
    for (i = 0; i < count; ++i) {
        const struct fps_draw_hook_edit *edit = &edits[i];
        if (!edit->address || !edit->before || !edit->after || !edit->size || edit->size > 48u || edit->address > UINTPTR_MAX - edit->size)
            return KWF_ERROR;
        for (j = 0; j < i; ++j) {
            const struct fps_draw_hook_edit *other = &edits[j];
            if (edit->address < other->address + other->size && other->address < edit->address + edit->size)
                return KWF_CONFLICT;
        }
        if (memcmp((const void *)edit->address, edit->before, edit->size))
            return KWF_CONFLICT;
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
                if (context->host->log)
                    context->host->log(context->owner, "ERROR: draw hook rollback failed");
                return KWF_ERROR;
            }
            return result;
        }
    }
    return KWF_OK;
}
#endif
