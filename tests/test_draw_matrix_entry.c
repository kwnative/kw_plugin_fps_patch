/* SPDX-FileCopyrightText: 2026 N.Leiten
 * SPDX-License-Identifier: LicenseRef-KW-Game-Plugin */
/* Discover an entry point in mapped PE files without executing game code. */
#include "../src/runtime/draw_only_layout.h"
#include <stdio.h>
#include <stdlib.h>

int main(int argc, char **argv)
{
    if (argc != 2 && argc != 3) return 2;
    char *end = NULL;
    unsigned long long cache = argc == 3 ? strtoull(argv[2], &end, 0) : 0;
    if (argc == 3 && (!end || *end || cache < 31u || cache > UINT32_MAX)) return 2;
    FILE *f = fopen(argv[1], "rb");
    if (!f || fseek(f, 0, SEEK_END)) return 2;
    long length = ftell(f);
    if (length < 4096 || fseek(f, 0, SEEK_SET)) return 2;
    u8 *raw = malloc((size_t)length);
    if (!raw || fread(raw, 1, (size_t)length, f) != (size_t)length) return 2;
    fclose(f);
    const IMAGE_DOS_HEADER *dos = (const IMAGE_DOS_HEADER *)raw;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew < 0 ||
        (uint64_t)dos->e_lfanew + sizeof(IMAGE_NT_HEADERS32) > (uint64_t)length) return 2;
    const IMAGE_NT_HEADERS32 *nt = (const IMAGE_NT_HEADERS32 *)(raw + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE || nt->OptionalHeader.ImageBase != 0x400000u ||
        nt->OptionalHeader.SizeOfHeaders > (u32)length || cache >= nt->OptionalHeader.SizeOfImage) return 2;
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
    GameLayout game = {0};
    game.module = image; game.pe_size_of_image = size;
    struct fps_draw_camera_layout camera;
    if (!fps_draw_only_resolve_camera_encoded(&game, 0x400000u, &camera)) {
        fputs("camera discovery failed\n", stderr); return 1;
    }
    struct fps_draw_camera_layout rejected_camera, sentinel_camera;
    memset(&sentinel_camera, 0xa5, sizeof(sentinel_camera)); rejected_camera = sentinel_camera;
    image[camera.zoom_site] ^= 1u;
    if (fps_draw_only_resolve_camera_encoded(&game, 0x400000u, &rejected_camera) ||
        memcmp(&rejected_camera, &sentinel_camera, sizeof(rejected_camera))) return 1;
    image[camera.zoom_site] ^= 1u;
    image[camera.scroll_slot] ^= 1u;
    if (fps_draw_only_resolve_camera_encoded(&game, 0x400000u, &rejected_camera) ||
        memcmp(&rejected_camera, &sentinel_camera, sizeof(rejected_camera))) return 1;
    image[camera.scroll_slot] ^= 1u;
    image[camera.zoom_pitch] ^= 1u;
    if (fps_draw_only_resolve_camera_encoded(&game, 0x400000u, &rejected_camera) ||
        memcmp(&rejected_camera, &sentinel_camera, sizeof(rejected_camera))) return 1;
    image[camera.zoom_pitch] ^= 1u;
    image[camera.camera_rebuild] ^= 1u;
    if (fps_draw_only_resolve_camera_encoded(&game, 0x400000u, &rejected_camera) ||
        memcmp(&rejected_camera, &sentinel_camera, sizeof(rejected_camera))) return 1;
    image[camera.camera_rebuild] ^= 1u;
    printf("PASS camera scroll=%08lx slot=%08lx zoom=%08lx pitch=%08lx rebuild=%08lx\n",
           (unsigned long)camera.scroll_target, (unsigned long)camera.scroll_slot, (unsigned long)camera.zoom_site,
           (unsigned long)camera.zoom_pitch, (unsigned long)camera.camera_rebuild);
    if (argc == 2) { VirtualFree(image, 0, MEM_RELEASE); free(raw); return 0; }
    u32 tilt_call = UINT32_MAX, tilt_target = UINT32_MAX;
    if (!fps_draw_only_resolve_tilt(&game, &tilt_call, &tilt_target)) return 1;
    image[tilt_call] ^= 1u;
    u32 bad_call = UINT32_MAX, bad_target = UINT32_MAX;
    if (fps_draw_only_resolve_tilt(&game, &bad_call, &bad_target) || bad_call != UINT32_MAX || bad_target != UINT32_MAX)
        return 1;
    image[tilt_call] ^= 1u;
    printf("PASS vehicle tilt call RVA=%08lx target=%08lx, corrupted call rejected\n",
           (unsigned long)tilt_call, (unsigned long)tilt_target);
    game.timing.game_client_pointer = load_u32(image + cache - 12u) - 0x400000u;
    struct fps_draw_only_layout layout = {0}; layout.matrix_cache = (u32)cache;
    u32 entry = UINT32_MAX;
    if (!fps_draw_only_resolve_matrix_entry_encoded(&game, 0x400000u, &layout, &entry) || entry != cache - 31u) return 1;
    image[entry] ^= 1u;
    u32 rejected = UINT32_MAX;
    if (fps_draw_only_resolve_matrix_entry_encoded(&game, 0x400000u, &layout, &rejected) || rejected != UINT32_MAX) return 1;
    image[entry] ^= 1u;
    image[entry + 19u] ^= 1u;
    if (fps_draw_only_resolve_matrix_entry_encoded(&game, 0x400000u, &layout, &rejected) || rejected != UINT32_MAX) return 1;
    image[entry + 19u] ^= 1u;
    if (image[entry + 3u] == 0xffu && image[entry + 4u] == 0x25u) {
        u32 slot = load_u32(image + entry + 5u);
        memset(image + entry + 5u, 0, 4u);
        if (fps_draw_only_resolve_matrix_entry_encoded(&game, 0x400000u, &layout, &rejected) || rejected != UINT32_MAX)
            return 1;
        memcpy(image + entry + 5u, &slot, sizeof(slot));
        u32 slot_rva = slot - 0x400000u, target = load_u32(image + slot_rva);
        memset(image + slot_rva, 0, sizeof(target));
        if (fps_draw_only_resolve_matrix_entry_encoded(&game, 0x400000u, &layout, &rejected) || rejected != UINT32_MAX)
            return 1;
        memcpy(image + slot_rva, &target, sizeof(target));
    }
    printf("PASS matrix entry RVA=%08lx, corrupted entry rejected\n", (unsigned long)entry);
    VirtualFree(image, 0, MEM_RELEASE); free(raw);
    return 0;
}
