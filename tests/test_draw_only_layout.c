/* SPDX-FileCopyrightText: 2026 N.Leiten
 * SPDX-License-Identifier: LicenseRef-KW-Game-Plugin */
/* Offline mapped-image fixture; never executes game code. */
#include "../src/runtime/draw_only_layout.h"
#include <stdio.h>
#include <stdlib.h>

static int rejected_after_mutation(GameLayout *game, u32 rva)
{
    struct fps_draw_only_layout out, sentinel;
    memset(&sentinel, 0xa5, sizeof(sentinel)); out = sentinel;
    u8 saved = game->module[rva]; game->module[rva] ^= 0x01u;
    BOOL accepted = fps_draw_only_resolve_encoded(game, 0x400000u, &out);
    game->module[rva] = saved;
    return !accepted && !memcmp(&out, &sentinel, sizeof(out));
}

static int rejected_duplicate_position(GameLayout *game, u32 original, u32 spline)
{
    IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER *)game->module;
    IMAGE_NT_HEADERS32 *nt = (IMAGE_NT_HEADERS32 *)(game->module + dos->e_lfanew);
    IMAGE_SECTION_HEADER *sections = IMAGE_FIRST_SECTION(nt);
    const u32 length = 0xa4u;
    for (u32 i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
        IMAGE_SECTION_HEADER *section = sections + i;
        u32 start = section->VirtualAddress, size = section->Misc.VirtualSize, run = 0;
        if (!(section->Characteristics & IMAGE_SCN_MEM_EXECUTE) || start > game->pe_size_of_image ||
            size > game->pe_size_of_image - start) continue;
        for (u32 n = 0; n < size; ++n) {
            run = game->module[start+n] == 0 ? run + 1u : 0u;
            if (run < length) continue;
            u32 copy = start + n + 1u - length;
            memcpy(game->module + copy, game->module + original, length);
            i32 displacement = (i32)((int64_t)spline - ((int64_t)copy + 0x24 + 0x74));
            memcpy(game->module + copy + 0x24u + 0x70u, &displacement, sizeof(displacement));
            struct fps_draw_only_layout out, sentinel;
            memset(&sentinel, 0xa5, sizeof(sentinel)); out = sentinel;
            BOOL accepted = fps_draw_only_resolve_encoded(game, 0x400000u, &out);
            memset(game->module + copy, 0, length);
            return !accepted && !memcmp(&out, &sentinel, sizeof(out));
        }
    }
    /* Some protected builds have no sufficiently large zero-filled text
     * padding. Temporarily replace a disjoint region in the private mapping,
     * first verifying that all original sites still resolve, then restore it. */
    for (u32 i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
        IMAGE_SECTION_HEADER *section = sections + i;
        u32 start = section->VirtualAddress, size = section->Misc.VirtualSize;
        if (!(section->Characteristics & IMAGE_SCN_MEM_EXECUTE) || start > game->pe_size_of_image ||
            size > game->pe_size_of_image - start) continue;
        for (u32 offset = 0x400u; offset <= 0x4000u && offset + length <= size; offset += 0x400u) {
            u32 copy = start + size - offset - length;
            unsigned char saved[0xa4]; memcpy(saved, game->module + copy, length);
            memset(game->module + copy, 0, length);
            struct fps_draw_only_layout existing;
            if (!fps_draw_only_resolve_encoded(game, 0x400000u, &existing)) {
                memcpy(game->module + copy, saved, length); continue;
            }
            memcpy(game->module + copy, game->module + original, length);
            i32 displacement = (i32)((int64_t)spline - ((int64_t)copy + 0x24 + 0x74));
            memcpy(game->module + copy + 0x24u + 0x70u, &displacement, sizeof(displacement));
            struct fps_draw_only_layout out, sentinel;
            memset(&sentinel, 0xa5, sizeof(sentinel)); out = sentinel;
            BOOL accepted = fps_draw_only_resolve_encoded(game, 0x400000u, &out);
            memcpy(game->module + copy, saved, length);
            return !accepted && !memcmp(&out, &sentinel, sizeof(out));
        }
    }
    return 0;
}

static int rejected_duplicate_draw_slot(GameLayout *game, const struct fps_draw_only_layout *layout)
{
    IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER *)game->module;
    IMAGE_NT_HEADERS32 *nt = (IMAGE_NT_HEADERS32 *)(game->module + dos->e_lfanew);
    IMAGE_SECTION_HEADER *sections = IMAGE_FIRST_SECTION(nt);
    const u32 length = 28u;
    for (u32 i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
        IMAGE_SECTION_HEADER *section = sections + i;
        u32 start = section->VirtualAddress, size = section->Misc.VirtualSize;
        if (!(section->Characteristics & IMAGE_SCN_MEM_READ) ||
            (section->Characteristics & (IMAGE_SCN_MEM_WRITE | IMAGE_SCN_MEM_EXECUTE)) ||
            start > game->pe_size_of_image || size > game->pe_size_of_image - start) continue;
        for (u32 n = (4u - (start & 3u)) & 3u; n + length <= size; n += 4u) {
            unsigned char zero[28] = {0};
            if (memcmp(game->module + start + n, zero, length)) continue;
            memcpy(game->module + start + n, game->module + layout->display_draw_slot - 12u, length);
            struct fps_draw_only_layout out, sentinel;
            memset(&sentinel, 0xa5, sizeof(sentinel)); out = sentinel;
            BOOL accepted = fps_draw_only_resolve_encoded(game, 0x400000u, &out);
            memset(game->module + start + n, 0, length);
            return !accepted && !memcmp(&out, &sentinel, sizeof(out));
        }
    }
    return 0;
}

int main(int argc, char **argv)
{
    if (argc != 10) return 2;
    u32 expected[8];
    for (unsigned i = 0; i < 8; ++i) {
        char *end = NULL; unsigned long value = strtoul(argv[i+2], &end, 0);
        if (!end || *end || value > UINT32_MAX) return 2;
        expected[i] = (u32)value;
    }
    FILE *file = fopen(argv[1], "rb");
    if (!file || fseek(file, 0, SEEK_END)) return 2;
    long length = ftell(file);
    if (length < 4096 || fseek(file, 0, SEEK_SET)) return 2;
    u8 *raw = malloc((size_t)length);
    if (!raw || fread(raw, 1, (size_t)length, file) != (size_t)length) return 2;
    fclose(file);
    const IMAGE_DOS_HEADER *dos = (const IMAGE_DOS_HEADER *)raw;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew < 0 ||
        (uint64_t)dos->e_lfanew + sizeof(IMAGE_NT_HEADERS32) > (uint64_t)length) return 2;
    const IMAGE_NT_HEADERS32 *nt = (const IMAGE_NT_HEADERS32 *)(raw + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE || nt->OptionalHeader.ImageBase != 0x400000u ||
        nt->OptionalHeader.SizeOfHeaders > (u32)length) return 2;
    u32 size = nt->OptionalHeader.SizeOfImage;
    u8 *image = VirtualAlloc(NULL, size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (!image) return 77;
    memcpy(image, raw, nt->OptionalHeader.SizeOfHeaders);
    const IMAGE_SECTION_HEADER *sections = IMAGE_FIRST_SECTION(nt);
    if ((const u8 *)(sections + nt->FileHeader.NumberOfSections) > raw + length) return 2;
    for (u32 i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
        u32 at = sections[i].VirtualAddress, bytes = sections[i].SizeOfRawData, source = sections[i].PointerToRawData;
        if (at > size || bytes > size - at || source > (u32)length || bytes > (u32)length - source) return 2;
        memcpy(image + at, raw + source, bytes);
    }
    for (unsigned i = 0; i < 8; ++i) if (expected[i] >= size) return 2;
    if (expected[0] < 0x18u || expected[2] > size - 0x69u || expected[4] > size - 14u || expected[5] > size - 5u) return 2;
    GameLayout game; memset(&game, 0, sizeof(game));
    game.module = image; game.pe_size_of_image = size;
    game.scheduler.phase_batch_block = expected[0] - 0x18u;
    if (expected[3] < 31u) return 2;
    game.timing.game_client_pointer = load_u32(image + expected[3] - 12u) - 0x400000u;
    game.timing.game_engine_pointer = load_u32(image + expected[2] + 0x65u) - 0x400000u;
    game.w3d_clock.normal_advance_block = expected[4];
    game.timing.w3d_milliseconds_per_frame = load_u32(image + expected[4] + 1u) - 0x400000u;
    game.timing.w3d_accumulated_time_ms = load_u32(image + expected[4] + 10u) - 0x400000u;
    game.visual.particle_simulation.instruction = expected[5];
    i32 particle_rel; memcpy(&particle_rel, image + expected[5] + 1u, sizeof(particle_rel));
    game.visual.particle_simulation.target = (u32)((int64_t)expected[5] + 5 + particle_rel);
    struct fps_draw_only_layout layout;
    if (!fps_draw_only_resolve_encoded(&game, 0x400000u, &layout) || layout.phase != expected[0] || layout.camera_call != expected[1] ||
        layout.position_entry != expected[2] || layout.matrix_cache != expected[3] || layout.clock_advance != expected[4] ||
        layout.particle_call != expected[5] || layout.terrain_tracks_call + 5u != expected[4] ||
        layout.display_draw != expected[6] || layout.display_draw_slot != expected[7]) {
        fputs("draw-only layout failed\n", stderr); return 1;
    }
    u32 matrix_entry = UINT32_MAX;
    if (!fps_draw_only_resolve_matrix_entry_encoded(&game, 0x400000u, &layout, &matrix_entry) ||
        matrix_entry != layout.matrix_cache - 31u) { fputs("matrix entry discovery failed\n", stderr); return 1; }
    u8 saved_entry = image[matrix_entry]; image[matrix_entry] ^= 1u;
    u32 rejected_entry = UINT32_MAX;
    if (fps_draw_only_resolve_matrix_entry_encoded(&game, 0x400000u, &layout, &rejected_entry) || rejected_entry != UINT32_MAX)
        { fputs("matrix entry corruption accepted\n", stderr); return 1; }
    image[matrix_entry] = saved_entry;
    const u32 sites[] = {layout.phase, layout.camera_call, layout.position_entry, layout.matrix_cache, layout.clock_advance,
                         layout.particle_call, layout.terrain_tracks_call, layout.terrain_tracks_target, layout.display_draw};
    const char *names[] = {"phase", "camera", "position", "matrix", "clock", "particle", "tracks call", "tracks target",
                           "display draw"};
    for (unsigned i = 0; i < sizeof(sites) / sizeof(sites[0]); ++i)
        if (!rejected_after_mutation(&game, sites[i])) { fprintf(stderr, "%s corruption accepted or output changed\n", names[i]); return 1; }
    if (!rejected_duplicate_position(&game, layout.position_entry, layout.position_spline)) {
        fputs("duplicate position candidate accepted or no isolated padding available\n", stderr); return 1;
    }
    if (!rejected_duplicate_draw_slot(&game, &layout)) {
        fputs("duplicate draw slot accepted or no isolated padding available\n", stderr); return 1;
    }
    /* An upstream wrapper may already occupy the slot. Discovery must still
     * locate it; deciding whether to coexist belongs to the hook owner. */
    u32 saved_slot = load_u32(game.module + layout.display_draw_slot), altered_slot = 0x12345678u;
    memcpy(game.module + layout.display_draw_slot, &altered_slot, sizeof(altered_slot));
    struct fps_draw_only_layout wrapped;
    if (!fps_draw_only_resolve_encoded(&game, 0x400000u, &wrapped) || wrapped.display_draw_slot != layout.display_draw_slot ||
        wrapped.display_draw != layout.display_draw) { fputs("wrapped draw slot was not discoverable\n", stderr); return 1; }
    memcpy(game.module + layout.display_draw_slot, &saved_slot, sizeof(saved_slot));
    printf("PASS phase=%08x camera=%08x position=%08x matrix=%08x clock=%08x particle=%08x\n", layout.phase,
           layout.camera_call, layout.position_entry, layout.matrix_cache, layout.clock_advance, layout.particle_call);
    VirtualFree(image, 0, MEM_RELEASE); free(raw); return 0;
}
