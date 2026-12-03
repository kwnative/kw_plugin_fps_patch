/* SPDX-FileCopyrightText: 2026 N.Leiten
 * SPDX-License-Identifier: LicenseRef-KW-Game-Plugin */
#ifndef KW_FPS_PATCH_TOOLS_FIXTURE_H
#define KW_FPS_PATCH_TOOLS_FIXTURE_H
/* Test-only linkage to the loader implementation. Release plugin code uses
 * only the public SDK service, never a private copy of the broker. */
#include "src/core/patch_tools.h"
#include <assert.h>
#include <string.h>
struct patch_fixture {
    struct kwf_registry registry;
    unsigned char *bytes;
    uint32_t length, mode, writes, fail_at, corrupt, legacy_calls, logged;
    uint32_t searches, inspections, reservations, transactions;
};
static uint32_t fixture_read_memory(void *context, uintptr_t address, void *bytes, uint32_t length)
{
    struct patch_fixture *f = context;
    uintptr_t base = (uintptr_t)f->bytes;
    if (address < base || address - base > f->length || length > f->length - (address - base))
        return KWF_ERROR;
    memcpy(bytes, (const void *)address, length);
    return KWF_OK;
}
static uint32_t fixture_write_memory(void *context, uintptr_t address, const void *expected, const void *replacement, uint32_t length)
{
    struct patch_fixture *f = context;
    unsigned char current[KWF_PATCH_BYTES];
    ++f->writes;
    if (f->writes == f->fail_at) {
        if (f->corrupt)
            f->bytes[0] = 0xee;
        return KWF_ERROR;
    }
    if (length > sizeof(current) || fixture_read_memory(context, address, current, length) != KWF_OK)
        return KWF_ERROR;
    if (memcmp(current, expected, length))
        return KWF_CONFLICT;
    memcpy((void *)address, replacement, length);
    return KWF_OK;
}
static struct kwf_patch_memory fixture_memory(struct patch_fixture *f)
{
    return (struct kwf_patch_memory){f, fixture_read_memory, fixture_write_memory};
}
static uint32_t KWF_CALL fixture_read(void *owner, uintptr_t address, uint32_t length, uint32_t view, void *bytes)
{
    struct patch_fixture *f = owner;
    struct kwf_patch_memory memory = fixture_memory(f);
    return kwf_patch_read(&f->registry, &memory, address, length, view, bytes);
}
static uint32_t KWF_CALL fixture_inspect(void *owner, uintptr_t address, uint32_t length, uint32_t index, struct kwf_patch_record *record)
{
    struct patch_fixture *f = owner;
    ++f->inspections;
    struct kwf_patch_memory memory = fixture_memory(f);
    uint32_t provider;
    uint32_t result = kwf_patch_inspect(&f->registry, &memory, address, length, index, record, &provider);
    if (result == KWF_OK) {
        record->provider_id = "fixture";
        record->provider_state = 1;
    }
    return result;
}
static uint32_t KWF_CALL fixture_find(void *owner, const struct kwf_patch_search *search, struct kwf_patch_match *match)
{
    struct patch_fixture *f = owner;
    ++f->searches;
    struct kwf_patch_memory memory = fixture_memory(f);
    return kwf_patch_find_unique(&f->registry, &memory, search, match);
}
static uint32_t KWF_CALL fixture_section(void *owner, const struct kwf_patch_image *image, uint32_t rva, uint32_t length, uint32_t required,
                                         uint32_t forbidden, struct kwf_patch_section *section)
{
    struct patch_fixture *f = owner;
    struct kwf_patch_memory memory = fixture_memory(f);
    return kwf_patch_section_find(&f->registry, &memory, image, rva, length, required, forbidden, section);
}
static uint32_t KWF_CALL fixture_reserve_batch(void *owner, const struct kwf_patch_edit *edits, uint32_t count, struct kwf_patch_report *report)
{
    struct patch_fixture *f = owner;
    ++f->reservations;
    struct kwf_patch_memory memory = fixture_memory(f);
    return kwf_patch_reserve_batch(&f->registry, &memory, 1, edits, count, report);
}
static uint32_t KWF_CALL fixture_transact(void *owner, const struct kwf_patch_edit *edits, uint32_t count, uint32_t operation,
                                          struct kwf_patch_report *report)
{
    struct patch_fixture *f = owner;
    ++f->transactions;
    struct kwf_patch_memory memory = fixture_memory(f);
    return kwf_patch_transact(&f->registry, &memory, 1, edits, count, operation, report);
}
static const struct kwf_patch_tools fixture_tools = {
    sizeof(fixture_tools), 1, fixture_read, fixture_inspect, fixture_find, fixture_section, fixture_reserve_batch, fixture_transact};
static const void *KWF_CALL fixture_service(void *owner, const char *id, uint32_t major)
{
    struct patch_fixture *f = owner;
    if (major != 1 || strcmp(id, KWF_PATCH_TOOLS_SERVICE) || !f->mode)
        return NULL;
    if (f->mode == 2) {
        static const struct kwf_patch_tools malformed = {0};
        return &malformed;
    }
    return &fixture_tools;
}
static uint32_t KWF_CALL fixture_legacy_reserve(void *owner, uintptr_t address, uint32_t length)
{
    struct patch_fixture *f = owner;
    ++f->legacy_calls;
    uint32_t status = kwf_reserve(&f->registry, 1, address, length);
    if (status == KWF_OK)
        memcpy(kwf_patch_find(&f->registry, 1, address, length)->original, (const void *)address, length);
    return status;
}
static uint32_t KWF_CALL fixture_legacy_write(void *owner, uintptr_t address, const void *expected, const void *replacement, uint32_t length)
{
    struct patch_fixture *f = owner;
    ++f->legacy_calls;
    struct kwf_patch_edit edit = {sizeof(edit), length, address, expected, replacement};
    struct kwf_patch_report report = {0};
    report.size = sizeof(report);
    struct kwf_patch_memory memory = fixture_memory(f);
    return kwf_patch_transact(&f->registry, &memory, 1, &edit, 1, KWF_PATCH_APPLY, &report);
}
static uint32_t KWF_CALL fixture_legacy_restore(void *owner, uintptr_t address, uint32_t length)
{
    struct patch_fixture *f = owner;
    ++f->legacy_calls;
    struct kwf_patch *p = kwf_patch_find(&f->registry, 1, address, length);
    if (!p)
        return KWF_CONFLICT;
    struct kwf_patch_edit edit = {sizeof(edit), length, address, p->original, p->replacement};
    struct kwf_patch_report report = {0};
    report.size = sizeof(report);
    struct kwf_patch_memory memory = fixture_memory(f);
    return kwf_patch_transact(&f->registry, &memory, 1, &edit, 1, KWF_PATCH_RESTORE, &report);
}
static void KWF_CALL fixture_log(void *owner, const char *text)
{
    struct patch_fixture *f = owner;
    assert(text && *text);
    ++f->logged;
}
static struct kwf_context fixture_context(struct patch_fixture *f, struct kwf_host *host)
{
    memset(host, 0, sizeof(*host));
    host->size = sizeof(*host);
    host->reserve = fixture_legacy_reserve;
    host->write = fixture_legacy_write;
    host->restore = fixture_legacy_restore;
    host->service = fixture_service;
    host->log = fixture_log;
    struct kwf_context context = {0};
    context.size = sizeof(context);
    context.owner = f;
    context.host = host;
    context.game_image = (uintptr_t)f->bytes;
    context.game_image_size = f->length;
    return context;
}
#endif
