/* SPDX-FileCopyrightText: 2026 N.Leiten
 * SPDX-License-Identifier: LicenseRef-KW-Game-Plugin */
#include "draw_only_layout.h"
#include "patch_service.h"
#include <limits.h>

struct scan_image {
    const u8 *base;
    u32 size;
    const IMAGE_SECTION_HEADER *sections;
    u32 count, encoded_base;
};

static int span(u32 at, u32 length, u32 size)
{
    return at <= size && length <= size - at;
}

static BOOL scan_open(const GameLayout *game, u32 encoded_base, struct scan_image *image)
{
    if (!game || !game->module || game->pe_size_of_image < sizeof(IMAGE_DOS_HEADER) || !image) return FALSE;
    const u8 *base = game->module;
    const IMAGE_DOS_HEADER *dos = (const IMAGE_DOS_HEADER *)base;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew < 0 ||
        !span((u32)dos->e_lfanew, sizeof(IMAGE_NT_HEADERS32), game->pe_size_of_image)) return FALSE;
    const IMAGE_NT_HEADERS32 *nt = (const IMAGE_NT_HEADERS32 *)(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE || nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR32_MAGIC ||
        nt->OptionalHeader.SizeOfImage != game->pe_size_of_image || !nt->FileHeader.NumberOfSections ||
        nt->FileHeader.NumberOfSections > 96u) return FALSE;
    const IMAGE_SECTION_HEADER *sections = IMAGE_FIRST_SECTION(nt);
    uintptr_t offset = (uintptr_t)sections - (uintptr_t)base;
    if ((uintptr_t)sections < (uintptr_t)base || offset > UINT32_MAX ||
        !span((u32)offset, (u32)nt->FileHeader.NumberOfSections * sizeof(*sections), game->pe_size_of_image)) return FALSE;
    if (encoded_base > UINT32_MAX - game->pe_size_of_image) return FALSE;
    image->base = base; image->size = game->pe_size_of_image; image->sections = sections;
    image->count = nt->FileHeader.NumberOfSections; image->encoded_base = encoded_base;
    return TRUE;
}

static BOOL section_has(const struct scan_image *image, u32 rva, u32 length, u32 flags)
{
    if (!span(rva, length, image->size)) return FALSE;
    for (u32 i = 0; i < image->count; ++i) {
        const IMAGE_SECTION_HEADER *section = image->sections + i;
        u32 start = section->VirtualAddress, length_in_image = section->Misc.VirtualSize;
        if ((section->Characteristics & flags) != flags || !span(start, length_in_image, image->size) || rva < start) continue;
        if (span(rva - start, length, length_in_image)) return TRUE;
    }
    return FALSE;
}

static BOOL absolute_data(const struct scan_image *image, u32 address, u32 *rva)
{
    if (address < image->encoded_base) return FALSE;
    u32 at = address - image->encoded_base;
    if (!section_has(image, at, 4, IMAGE_SCN_MEM_READ | IMAGE_SCN_MEM_WRITE)) return FALSE;
    *rva = at; return TRUE;
}

static BOOL relative_call(const struct scan_image *image, u32 instruction, u32 *target)
{
    if (!section_has(image, instruction, 5, IMAGE_SCN_MEM_READ | IMAGE_SCN_MEM_EXECUTE) || image->base[instruction] != 0xe8) return FALSE;
    i32 displacement; memcpy(&displacement, image->base + instruction + 1u, sizeof(displacement));
    int64_t value = (int64_t)instruction + 5 + displacement;
    if (value < 0 || value > UINT32_MAX || !section_has(image, (u32)value, 8, IMAGE_SCN_MEM_READ | IMAGE_SCN_MEM_EXECUTE)) return FALSE;
    *target = (u32)value; return TRUE;
}

static BOOL resolve_camera_encoded(const GameLayout *game, u32 encoded_base, const struct kwf_context *context,
                                    struct fps_draw_camera_layout *out)
{
    struct scan_image image;
    struct fps_draw_camera_layout result = {0};
    if (!out || !scan_open(game, encoded_base, &image)) return FALSE;
    u32 scroll_count = 0, zoom_count = 0, slot_count = 0;
    const struct kwf_patch_tools *tools = NULL;
    if (context && fps_patch_tools_get(context, &tools) != KWF_OK) return FALSE;
    if (tools) {
        /* Instruction signatures remain plugin-owned. Only generic uniqueness
         * and section traversal move into the optional loader service. */
        static const unsigned char scroll_pattern[44] = {
            0x55, 0x8b, 0xec, 0xa1, 0, 0, 0, 0,
            0x83, 0xec, 0x64, 0x80, 0xb8, 0xcc, 0, 0, 0, 0, 0x53, 0x8b, 0xd9, 0x74, 0x0d,
            0x80, 0x7b, 0x44, 0, 0x74, 0x07, 0x33, 0xc0, 0xe9, 0, 0, 0, 0,
            0x80, 0xbb, 0xf1, 0x24, 0, 0, 0, 0x75
        };
        unsigned char scroll_mask[44];
        memset(scroll_mask, 255, sizeof(scroll_mask));
        memset(scroll_mask + 4, 0, 4);
        memset(scroll_mask + 32, 0, 4);
        static const unsigned char zoom_pattern[] = "\xf3\x0f\x5c\x55\xf4\x8b\x06\x8b\xce\xf3\x0f\x11\x53\x90";
        struct kwf_patch_search search = {0};
        search.size = sizeof(search);
        search.image = (struct kwf_patch_image){sizeof(search.image), image.size, KWF_PATCH_CURRENT, (uintptr_t)image.base};
        search.required_sections = KWF_SECTION_READ | KWF_SECTION_EXECUTE;
        search.pattern = scroll_pattern;
        search.mask = scroll_mask;
        search.length = sizeof(scroll_pattern);
        struct kwf_patch_match match = {0};
        match.size = sizeof(match);
        if (tools->find_unique(context->owner, &search, &match) != KWF_OK) return FALSE;
        result.scroll_target = match.rva;
        search.pattern = zoom_pattern;
        search.mask = NULL;
        search.length = sizeof(zoom_pattern) - 1u;
        if (tools->find_unique(context->owner, &search, &match) != KWF_OK) return FALSE;
        result.zoom_site = match.rva;
        scroll_count = zoom_count = 1;
    } else {
        for (u32 i = 0; i < image.count; ++i) {
            const IMAGE_SECTION_HEADER *s = image.sections + i;
            u32 at = s->VirtualAddress, size = s->Misc.VirtualSize;
            if (!span(at, size, image.size) || !(s->Characteristics & IMAGE_SCN_MEM_READ)) continue;
            if ((s->Characteristics & IMAGE_SCN_MEM_EXECUTE) && size >= 44u) {
                for (u32 n = 0; n <= size - 44u; ++n) {
                    const u8 *p = image.base + at + n;
                    if (!memcmp(p, "\x55\x8b\xec\xa1", 4) &&
                        !memcmp(p + 8, "\x83\xec\x64\x80\xb8\xcc\x00\x00\x00\x00\x53\x8b\xd9\x74\x0d", 15) &&
                        !memcmp(p + 23, "\x80\x7b\x44\x00\x74\x07\x33\xc0\xe9", 9) &&
                        !memcmp(p + 36, "\x80\xbb\xf1\x24\x00\x00\x00\x75", 8)) {
                        result.scroll_target = at + n; ++scroll_count;
                    }
                    if (!memcmp(p, "\xf3\x0f\x5c\x55\xf4\x8b\x06\x8b\xce\xf3\x0f\x11\x53\x90", 14)) {
                        result.zoom_site = at + n; ++zoom_count;
                    }
                }
            }
        }
    }
    if (scroll_count != 1 || zoom_count != 1 ||
        (game->camera_input.scroll_by_function && game->camera_input.scroll_by_function != result.scroll_target)) return FALSE;
    u32 pitch_count = 0, rebuild_count = 0;
    for (u32 n = 14; n < 0x300u && span(result.zoom_site, n + 12u, image.size); ++n) {
        u32 at = result.zoom_site + n, target;
        const u8 *p = image.base + at;
        if (!memcmp(p, "\x8d\xbb\x54\xff\xff\xff\x8b\xcf\xe8", 9) && relative_call(&image, at + 8u, &target)) {
            result.zoom_pitch = target; ++pitch_count;
        }
        if (!memcmp(p, "\x8b\xcf\xe8", 3) && !memcmp(p + 7, "\x80\x7d\xfe\x00", 4) &&
            relative_call(&image, at + 2u, &target)) { result.camera_rebuild = target; ++rebuild_count; }
    }
    if (pitch_count != 1 || rebuild_count != 1 || encoded_base > UINT32_MAX - result.scroll_target ||
        !section_has(&image, result.zoom_pitch, 17u, IMAGE_SCN_MEM_READ | IMAGE_SCN_MEM_EXECUTE) ||
        memcmp(image.base + result.zoom_pitch, "\x55\x8b\xec\xa1", 4u) ||
        memcmp(image.base + result.zoom_pitch + 8u, "\x83\xec\x0c\x85\xc0\x57\x8b\xf9", 8u) ||
        (game->timing.global_data_pointer &&
         (game->timing.global_data_pointer > UINT32_MAX - encoded_base ||
          load_u32(image.base + result.zoom_pitch + 4u) != encoded_base + game->timing.global_data_pointer)) ||
        !section_has(&image, result.camera_rebuild, 14u, IMAGE_SCN_MEM_READ | IMAGE_SCN_MEM_EXECUTE) ||
        memcmp(image.base + result.camera_rebuild, "\x55\x8b\xec\x83\xec\x3c\x53\x8b\xd9\x6a\x01", 11u)) return FALSE;
    u32 wanted = encoded_base + result.scroll_target;
    for (u32 i = 0; i < image.count; ++i) {
        const IMAGE_SECTION_HEADER *s = image.sections + i;
        u32 at = s->VirtualAddress, size = s->Misc.VirtualSize;
        if ((s->Characteristics & (IMAGE_SCN_MEM_READ | IMAGE_SCN_MEM_WRITE | IMAGE_SCN_MEM_EXECUTE)) != IMAGE_SCN_MEM_READ ||
            !span(at, size, image.size)) continue;
        for (u32 n = 0; n + 4u <= size; n += 4u) {
            if (load_u32(image.base + at + n) == wanted) { result.scroll_slot = at + n; ++slot_count; }
        }
    }
    if (slot_count != 1) return FALSE;
    if (tools) {
        const u32 rvas[] = {result.scroll_target, result.zoom_site, result.zoom_pitch, result.camera_rebuild, result.scroll_slot};
        const u32 lengths[] = {44u, 14u, 17u, 14u, 4u};
        struct kwf_patch_image mapped = {sizeof(mapped), image.size, KWF_PATCH_CURRENT, (uintptr_t)image.base};
        for (unsigned i = 0; i < 5u; ++i) {
            struct kwf_patch_section section = {0};
            section.size = sizeof(section);
            u32 required = KWF_SECTION_READ | (i < 4u ? KWF_SECTION_EXECUTE : 0u);
            u32 forbidden = i < 4u ? 0u : KWF_SECTION_EXECUTE | KWF_SECTION_WRITE;
            if (tools->section(context->owner, &mapped, rvas[i], lengths[i], required, forbidden, &section) != KWF_OK)
                return FALSE;
        }
    }
    *out = result;
    return TRUE;
}

BOOL fps_draw_only_resolve_camera(const GameLayout *game, struct fps_draw_camera_layout *out)
{
    if (!game || (uintptr_t)game->module > UINT32_MAX) return FALSE;
    return resolve_camera_encoded(game, (u32)(uintptr_t)game->module, NULL, out);
}
BOOL fps_draw_only_resolve_camera_for_plugin(const GameLayout *game, const struct kwf_context *context,
                                             struct fps_draw_camera_layout *out)
{
    if (!game || !context || (uintptr_t)game->module > UINT32_MAX || context->game_image != (uintptr_t)game->module ||
        context->game_image_size != game->pe_size_of_image) return FALSE;
    return resolve_camera_encoded(game, (u32)(uintptr_t)game->module, context, out);
}
#ifdef KWFPS_LAYOUT_TESTING
BOOL fps_draw_only_resolve_camera_encoded_for_plugin(const GameLayout *game, u32 encoded_base, const struct kwf_context *context,
                                                     struct fps_draw_camera_layout *out)
{
    return resolve_camera_encoded(game, encoded_base, context, out);
}
BOOL fps_draw_only_resolve_camera_encoded(const GameLayout *game, u32 encoded_base, struct fps_draw_camera_layout *out)
{
    return resolve_camera_encoded(game, encoded_base, NULL, out);
}
#endif

BOOL fps_draw_only_resolve_tilt(const GameLayout *game, u32 *call_rva, u32 *target_rva)
{
    struct scan_image image;
    if (!call_rva || !target_rva || !scan_open(game, 0, &image)) return FALSE;
    u32 matches = 0, found_call = 0, found_target = 0;
    for (u32 i = 0; i < image.count; ++i) {
        const IMAGE_SECTION_HEADER *section = image.sections + i;
        u32 at = section->VirtualAddress, size = section->Misc.VirtualSize;
        if ((section->Characteristics & (IMAGE_SCN_MEM_READ | IMAGE_SCN_MEM_EXECUTE)) !=
            (IMAGE_SCN_MEM_READ | IMAGE_SCN_MEM_EXECUTE) || !span(at, size, image.size) || size < 40u) continue;
        for (u32 n = 0; n <= size - 40u; ++n) {
            const u8 *p = image.base + at + n;
            if (memcmp(p, "\x0f\x57\xc0\x8d\x45\xf0\x50\x8b\xce", 9) ||
                memcmp(p + 9, "\xf3\x0f\x11\x45\xf0\xf3\x0f\x11\x45\xf4", 10) ||
                memcmp(p + 19, "\xf3\x0f\x11\x45\xf8\xf3\x0f\x11\x45\xfc", 10) ||
                p[29] != 0xe8 || memcmp(p + 34, "\x84\xc0\x0f\x84", 4)) continue;
            u32 target;
            if (!relative_call(&image, at + n + 29u, &target) ||
                !section_has(&image, target, 13u, IMAGE_SCN_MEM_READ | IMAGE_SCN_MEM_EXECUTE) ||
                memcmp(image.base + target, "\x55\x8b\xec\x51\x57\x8b\xf9\x8b\x87\x40\x01\x00\x00", 13)) continue;
            ++matches; found_call = at + n + 29u; found_target = target;
        }
    }
    if (matches != 1u) return FALSE;
    *call_rva = found_call; *target_rva = found_target;
    return TRUE;
}

static BOOL resolve_encoded(const GameLayout *game, u32 encoded_base, struct fps_draw_only_layout *out)
{
    struct scan_image image;
    struct fps_draw_only_layout result = {0};
    if (!out || !scan_open(game, encoded_base, &image) || game->scheduler.phase_batch_block > image.size - 0x21u) return FALSE;
    if (!section_has(&image, game->timing.game_engine_pointer, 4, IMAGE_SCN_MEM_READ | IMAGE_SCN_MEM_WRITE) ||
        !section_has(&image, game->timing.w3d_milliseconds_per_frame, 4, IMAGE_SCN_MEM_READ | IMAGE_SCN_MEM_WRITE) ||
        !section_has(&image, game->timing.w3d_accumulated_time_ms, 4, IMAGE_SCN_MEM_READ | IMAGE_SCN_MEM_WRITE)) return FALSE;
    const u8 *base = image.base;
    result.phase = game->scheduler.phase_batch_block + 0x18u;
    if (!section_has(&image, result.phase, 9, IMAGE_SCN_MEM_READ | IMAGE_SCN_MEM_EXECUTE) ||
        memcmp(base + result.phase, "\xff\x45\x40\x8b\x0d", 5) ||
        !absolute_data(&image, load_u32(base + result.phase + 5u), &result.logic_global)) return FALSE;

    u32 display_matches = 0, camera_matches = 0, position_matches = 0, tracks_matches = 0;
    for (u32 i = 0; i < image.count; ++i) {
        const IMAGE_SECTION_HEADER *section = image.sections + i;
        u32 at = section->VirtualAddress, size = section->Misc.VirtualSize;
        if ((section->Characteristics & (IMAGE_SCN_MEM_READ | IMAGE_SCN_MEM_EXECUTE)) != (IMAGE_SCN_MEM_READ | IMAGE_SCN_MEM_EXECUTE) ||
            !span(at, size, image.size) || size < 0x80u) continue;
        for (u32 n = 0; n <= size - 0x80u; ++n) {
            const u8 *p = base + at + n;
            if (p[0] == 0x8b && !memcmp(p, "\x8b\x4d\xf0\x89\x48\x48\x8b\x0d", 8) &&
                !memcmp(p + 12, "\x8b\x01\xff\x50\x30\x8b\xcf\xe8", 8)) {
                u32 global;
                if (absolute_data(&image, load_u32(p + 8), &global)) { ++display_matches; result.display_global = global; }
            }
            if (p[0] == 0xa1 && !memcmp(p + 5, "\x33\xdb\x80\xb8\xf5\x0b\x00\x00\x01\x74\x0f\x8b\x0d", 13) &&
                !memcmp(p + 0x16, "\x3b\xcb\x74\x05\xe8", 5) && p[0x1f] == 0xa1 &&
                load_u32(p + 0x20) == encoded_base + game->timing.w3d_milliseconds_per_frame &&
                !memcmp(p + 0x24, "\x0f\xaf\xc6\x01\x05", 5) &&
                load_u32(p + 0x29) == encoded_base + game->timing.w3d_accumulated_time_ms) {
                u32 global, manager, target;
                if (absolute_data(&image, load_u32(p + 1), &global) && absolute_data(&image, load_u32(p + 0x12), &manager) &&
                    relative_call(&image, at + n + 0x1au, &target) && section_has(&image, target, 14, IMAGE_SCN_MEM_READ | IMAGE_SCN_MEM_EXECUTE) &&
                    !memcmp(base + target, "\x51\x51\xa1", 3) && !memcmp(base + target + 7, "\x56\x57\x8b\xf9\x8b\x77\x0c", 7)) {
                    ++tracks_matches; result.terrain_tracks_call = at + n + 0x1au; result.terrain_tracks_target = target;
                }
            }
            if (p[0] == 0xa1 && load_u32(p + 1) == encoded_base + result.logic_global &&
                !memcmp(p + 5, "\x80\xb8\x3c\x01\x00\x00\x00\x75", 8) &&
                !memcmp(p + 14, "\x80\xb8\x3d\x01\x00\x00\x00\x75", 8) &&
                !memcmp(p + 23, "\x8d\x8b\x54\xff\xff\xff\xe8", 7) && p[34] == 0x84 && p[35] == 0xc0 && p[36] == 0x74) {
                u32 target;
                if (relative_call(&image, at + n + 29u, &target)) {
                    ++camera_matches; result.camera_call = at + n + 29u; result.camera_target = target;
                }
            }
            if (n >= 0x24u && p[0] == 0x39 && !memcmp(p, "\x39\x9e\x30\x01\x00\x00\x74", 7) &&
                !memcmp(p + 8, "\xf6\x86\x44\x01\x00\x00\x80", 7) &&
                !memcmp(p - 0x24, "\x56\x57\x8b\xf1\x33\xff\x39\xbe\x40\x01\x00\x00", 12) &&
                p[0x40] == 0xa1 && load_u32(p + 0x41) == encoded_base + game->timing.game_engine_pointer &&
                !memcmp(p + 0x45, "\xd9\x40\x48", 3) && p[0x6f] == 0xe8) {
                u32 target;
                if (relative_call(&image, at + n + 0x6fu, &target)) {
                    ++position_matches; result.position_entry = at + n - 0x24u; result.position_spline = target;
                }
            }
        }
    }
    if (display_matches != 1 || camera_matches != 1 || position_matches != 1 || tracks_matches != 1 ||
        result.terrain_tracks_call + 5u != game->w3d_clock.normal_advance_block) return FALSE;

    /* Resolve the display method containing the validated track/clock path,
     * then its vtable slot using neighboring methods. The slot itself may
     * already contain an external wrapper; the caller must validate its
     * current owner before forwarding or replacing it. */
    u32 draw_matches = 0, slot_matches = 0;
    u32 draw_begin = result.terrain_tracks_call > 0x400u ? result.terrain_tracks_call - 0x400u : 0;
    for (u32 at = draw_begin; at < result.terrain_tracks_call; ++at) {
        if (!section_has(&image, at, 16, IMAGE_SCN_MEM_READ | IMAGE_SCN_MEM_EXECUTE)) continue;
        const u8 *p = base + at;
        u32 global;
        if (!memcmp(p, "\x55\x8b\xec\x83\xec\x2c\xa1", 7) &&
            !memcmp(p + 11, "\x85\xc0\x57\x8b\xf9", 5) && absolute_data(&image, load_u32(p + 7), &global)) {
            ++draw_matches; result.display_draw = at;
        }
    }
    if (draw_matches != 1) return FALSE;
    for (u32 i = 0; i < image.count; ++i) {
        const IMAGE_SECTION_HEADER *section = image.sections + i;
        u32 start = section->VirtualAddress, size = section->Misc.VirtualSize;
        if (!(section->Characteristics & IMAGE_SCN_MEM_READ) ||
            (section->Characteristics & (IMAGE_SCN_MEM_WRITE | IMAGE_SCN_MEM_EXECUTE)) || !span(start, size, image.size)) continue;
        for (u32 n = ((4u - (start & 3u)) & 3u) + 12u; n + 16u <= size; n += 4u) {
            u32 slot = start + n, before = load_u32(base + slot - 12u), after = load_u32(base + slot + 4u);
            u32 first = load_u32(base + slot + 8u), second = load_u32(base + slot + 12u);
            if (before != after || before < encoded_base || first < encoded_base || second < encoded_base || first == second ||
                !section_has(&image, before - encoded_base, 1, IMAGE_SCN_MEM_READ | IMAGE_SCN_MEM_EXECUTE)) continue;
            first -= encoded_base; second -= encoded_base;
            if (!section_has(&image, first, 24, IMAGE_SCN_MEM_READ | IMAGE_SCN_MEM_EXECUTE) ||
                !section_has(&image, second, 24, IMAGE_SCN_MEM_READ | IMAGE_SCN_MEM_EXECUTE)) continue;
            const u8 *a = base + first, *b = base + second;
            static const u8 prefix[] = "\x55\x8b\xec\x83\xec\x14\x56\xff\x75\x08\x8b\xf1\xe8";
            static const u8 suffix[] = "\x83\xbe\x64\x01\x00\x00\x00";
            if (memcmp(a, prefix, sizeof(prefix) - 1u) || memcmp(b, prefix, sizeof(prefix) - 1u) ||
                memcmp(a + 17, suffix, sizeof(suffix) - 1u) || memcmp(b + 17, suffix, sizeof(suffix) - 1u)) continue;
            ++slot_matches; result.display_draw_slot = slot;
        }
    }
    if (slot_matches != 1) return FALSE;

    u32 matrix_matches = 0;
    for (u32 i = 0; i < image.count; ++i) {
        const IMAGE_SECTION_HEADER *section = image.sections + i;
        u32 at = section->VirtualAddress, size = section->Misc.VirtualSize;
        if ((section->Characteristics & (IMAGE_SCN_MEM_READ | IMAGE_SCN_MEM_EXECUTE)) != (IMAGE_SCN_MEM_READ | IMAGE_SCN_MEM_EXECUTE) ||
            !span(at, size, image.size) || size < 0x8fu) continue;
        for (u32 n = 8u; n <= size - 0x8fu; ++n) {
            const u8 *p = base + at + n;
            if (p[0] != 0x39 || memcmp(p - 8, "\x8b\x01\x53\xff\x50\x78\x8b\xd8", 8) ||
                memcmp(p, "\x39\x9e\x34\x01\x00\x00\x0f\x84", 8) || p[0x0c] != 0xa1 ||
                load_u32(p + 0x0d) != encoded_base + result.logic_global || p[0x5b] != 0xa1 ||
                load_u32(p + 0x5c) != encoded_base + game->timing.game_engine_pointer ||
                memcmp(p + 0x60, "\xd9\x40\x48", 3) || p[0x7a] != 0xe8 || p[0x8a] != 0xe8) continue;
            u32 blend, getter;
            if (relative_call(&image, at + n + 0x7au, &blend) && relative_call(&image, at + n + 0x8au, &getter) &&
                getter == result.position_entry) {
                ++matrix_matches; result.matrix_cache = at + n; result.matrix_blend = blend;
            }
        }
    }
    if (matrix_matches != 1 || !relative_call(&image, game->visual.particle_simulation.instruction, &result.particle_target) ||
        result.particle_target != game->visual.particle_simulation.target ||
        !section_has(&image, game->w3d_clock.normal_advance_block, 14, IMAGE_SCN_MEM_READ | IMAGE_SCN_MEM_EXECUTE)) return FALSE;
    result.particle_call = game->visual.particle_simulation.instruction;
    result.clock_advance = game->w3d_clock.normal_advance_block;
    const u8 *clock = base + result.clock_advance;
    if (clock[0] != 0xa1 || memcmp(clock + 5, "\x0f\xaf\xc6\x01\x05", 5) ||
        load_u32(clock + 1) != encoded_base + game->timing.w3d_milliseconds_per_frame ||
        load_u32(clock + 10) != encoded_base + game->timing.w3d_accumulated_time_ms) return FALSE;
    *out = result;
    return TRUE;
}

BOOL fps_draw_only_resolve(const GameLayout *game, struct fps_draw_only_layout *out)
{
    return game && (uintptr_t)game->module <= UINT32_MAX ? resolve_encoded(game, (u32)(uintptr_t)game->module, out) : FALSE;
}

static BOOL resolve_matrix_entry_encoded(const GameLayout *game, u32 encoded_base,
                                         const struct fps_draw_only_layout *layout, u32 *out)
{
    struct scan_image image;
    if (!layout || !out || !scan_open(game, encoded_base, &image) || layout->matrix_cache < 31u) return FALSE;
    u32 entry = layout->matrix_cache - 31u;
    if (!section_has(&image, entry, 37u, IMAGE_SCN_MEM_READ | IMAGE_SCN_MEM_EXECUTE)) return FALSE;
    const u8 *p = image.base + entry;
    static const u8 prefix[] = "\x56\x8b\xf1";
    static const u8 tail[] = "\x8b\x01\x53\xff\x50\x78\x8b\xd8\x39\x9e\x34\x01\x00\x00";
    if (memcmp(p, prefix, sizeof(prefix) - 1u) || memcmp(p + 17u, "\x8b\x0d", 2u) ||
        load_u32(p + 19u) != encoded_base + game->timing.game_client_pointer ||
        memcmp(p + 23u, tail, sizeof(tail) - 1u)) return FALSE;
    if (memcmp(p + 3u, "\x83\xbe\x40\x01\x00\x00\x00\x75\x05", 9u)) {
        u32 slot;
        if (memcmp(p + 3u, "\xff\x25", 2u) || load_u32(p + 5u) < encoded_base) return FALSE;
        slot = load_u32(p + 5u) - encoded_base;
        if (!section_has(&image, slot, 4u, IMAGE_SCN_MEM_READ)) return FALSE;
        u32 destination = load_u32(image.base + slot);
        if (destination < encoded_base || !section_has(&image, destination - encoded_base, 1u,
                                                        IMAGE_SCN_MEM_READ | IMAGE_SCN_MEM_EXECUTE)) return FALSE;
    }
    *out = entry;
    return TRUE;
}
BOOL fps_draw_only_resolve_matrix_entry(const GameLayout *game, const struct fps_draw_only_layout *layout, u32 *out)
{
    return game && (uintptr_t)game->module <= UINT32_MAX
               ? resolve_matrix_entry_encoded(game, (u32)(uintptr_t)game->module, layout, out) : FALSE;
}

#ifdef KWFPS_LAYOUT_TESTING
BOOL fps_draw_only_resolve_encoded(const GameLayout *game, u32 encoded_base, struct fps_draw_only_layout *out)
{
    return resolve_encoded(game, encoded_base, out);
}
BOOL fps_draw_only_resolve_matrix_entry_encoded(const GameLayout *game, u32 encoded_base,
                                                const struct fps_draw_only_layout *layout, u32 *out)
{
    return resolve_matrix_entry_encoded(game, encoded_base, layout, out);
}
#endif
