/* SPDX-FileCopyrightText: 2026 N.Leiten
 * SPDX-License-Identifier: LicenseRef-KW-Game-Plugin */
#ifndef KW_FPS_PATCH_SERVICE_H
#define KW_FPS_PATCH_SERVICE_H
#include <kwf/patch_tools.h>
#include <kwf/patch_query.h>

/* A missing service selects the established ABI 1.0 path. An advertised but
 * malformed service must fail closed rather than bypassing its checks. */
static inline uint32_t fps_patch_tools_get(const struct kwf_context *context, const struct kwf_patch_tools **out)
{
    if (!context || !context->host || !out)
        return KWF_ERROR;
    *out = NULL;
    if (!context->host->service)
        return KWF_OK;
    const struct kwf_patch_tools *tools = context->host->service(context->owner, KWF_PATCH_TOOLS_SERVICE, KWF_PATCH_TOOLS_VERSION);
    if (!tools)
        return KWF_OK;
    if (tools->size < sizeof(*tools) || tools->version != KWF_PATCH_TOOLS_VERSION || !tools->read || !tools->inspect || !tools->find_unique ||
        !tools->section || !tools->reserve_batch || !tools->transact)
        return KWF_UNSUPPORTED;
    *out = tools;
    return KWF_OK;
}
/* Preserve patch-query's one-overlap contract while checking live integrity
 * whenever the newer service can supply it. Inspection does not authorize
 * chaining a foreign replacement; the caller must validate that separately. */
static inline uint32_t fps_patch_find_owner(const struct kwf_context *context, uintptr_t address, uint32_t length, struct kwf_patch_info *info)
{
    if (!info || info->size < sizeof(*info))
        return KWF_ERROR;
    const struct kwf_patch_tools *tools;
    uint32_t result = fps_patch_tools_get(context, &tools);
    if (result != KWF_OK)
        return result;
    if (tools) {
        struct kwf_patch_record record = {0}, next = {0};
        record.size = sizeof(record);
        next.size = sizeof(next);
        result = tools->inspect(context->owner, address, length, 0, &record);
        if (result != KWF_OK)
            return result;
        if (record.integrity == KWF_PATCH_FOREIGN_BYTES)
            return KWF_CONFLICT;
        result = tools->inspect(context->owner, address, length, 1, &next);
        if (result == KWF_OK)
            return KWF_CONFLICT;
        if (result != KWF_UNSUPPORTED)
            return result;
        *info = (struct kwf_patch_info){sizeof(*info), record.length, record.written, record.provider_state, record.address, record.provider_id};
        return KWF_OK;
    }
    const struct kwf_patch_query *query = context->host->service ? context->host->service(context->owner, KWF_PATCH_QUERY_SERVICE, 1) : NULL;
    if (!query || query->size < offsetof(struct kwf_patch_query, find) + sizeof(query->find) || query->version != 1 || !query->find)
        return KWF_UNSUPPORTED;
    return query->find(context->owner, address, length, info);
}
#endif
