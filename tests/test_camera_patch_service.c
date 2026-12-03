/* SPDX-FileCopyrightText: 2026 N.Leiten
 * SPDX-License-Identifier: LicenseRef-KW-Game-Plugin */
/* Maps private engine examples; never starts or executes the game. */
#include "../src/runtime/draw_only_layout.h"
#include "patch_tools_fixture.h"
#include <stdio.h>
#include <stdlib.h>
static void check_image(const char *path)
{
    FILE *file = fopen(path, "rb");
    assert(file && !fseek(file, 0, SEEK_END));
    long length = ftell(file);
    assert(length > 4096 && length <= 256 * 1024 * 1024 && !fseek(file, 0, SEEK_SET));
    u8 *raw = malloc((size_t)length);
    assert(raw && fread(raw, 1, (size_t)length, file) == (size_t)length);
    fclose(file);
    const IMAGE_DOS_HEADER *dos = (const IMAGE_DOS_HEADER *)raw;
    assert(dos->e_magic == IMAGE_DOS_SIGNATURE && dos->e_lfanew >= 0 && (uint64_t)dos->e_lfanew + sizeof(IMAGE_NT_HEADERS32) <= (uint64_t)length);
    const IMAGE_NT_HEADERS32 *nt = (const IMAGE_NT_HEADERS32 *)(raw + dos->e_lfanew);
    assert(nt->Signature == IMAGE_NT_SIGNATURE && nt->OptionalHeader.ImageBase == 0x400000u);
    u32 size = nt->OptionalHeader.SizeOfImage, headers = nt->OptionalHeader.SizeOfHeaders;
    assert(size && size <= 256 * 1024 * 1024 && headers <= size && headers <= (u32)length);
    u8 *image = VirtualAlloc(NULL, size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    assert(image);
    memcpy(image, raw, headers);
    const IMAGE_SECTION_HEADER *sections = IMAGE_FIRST_SECTION(nt);
    assert((const u8 *)(sections + nt->FileHeader.NumberOfSections) <= raw + headers);
    for (u32 i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
        u32 at = sections[i].VirtualAddress, bytes = sections[i].SizeOfRawData, offset = sections[i].PointerToRawData;
        assert(at <= size && bytes <= size - at && offset <= (u32)length && bytes <= (u32)length - offset);
        memcpy(image + at, raw + offset, bytes);
    }
    GameLayout game = {0};
    game.module = image;
    game.pe_size_of_image = size;
    struct patch_fixture f = {0};
    f.bytes = image;
    f.length = size;
    struct kwf_host host;
    struct kwf_context context = fixture_context(&f, &host);
    struct fps_draw_camera_layout legacy, fallback, modern, sentinel;
    assert(fps_draw_only_resolve_camera_encoded(&game, 0x400000u, &legacy));
    assert(fps_draw_only_resolve_camera_encoded_for_plugin(&game, 0x400000u, &context, &fallback));
    assert(!memcmp(&legacy, &fallback, sizeof(legacy)) && !f.searches);
    f.mode = 1;
    assert(fps_draw_only_resolve_camera_encoded_for_plugin(&game, 0x400000u, &context, &modern));
    assert(!memcmp(&legacy, &modern, sizeof(legacy)) && f.searches == 2 && !f.legacy_calls);
    memset(&sentinel, 0xa5, sizeof(sentinel));
    modern = sentinel;
    f.mode = 2;
    assert(!fps_draw_only_resolve_camera_encoded_for_plugin(&game, 0x400000u, &context, &modern));
    assert(!memcmp(&sentinel, &modern, sizeof(modern)));
    f.mode = 1;
    image[legacy.zoom_site] ^= 1;
    assert(!fps_draw_only_resolve_camera_encoded_for_plugin(&game, 0x400000u, &context, &modern));
    assert(!memcmp(&sentinel, &modern, sizeof(modern)));
    image[legacy.zoom_site] ^= 1;
    game.camera_input.scroll_by_function = legacy.scroll_target + 1;
    assert(!fps_draw_only_resolve_camera_encoded_for_plugin(&game, 0x400000u, &context, &modern));
    game.camera_input.scroll_by_function = 0;
    int duplicate_checked = 0;
    for (u32 i = 0; i < nt->FileHeader.NumberOfSections && !duplicate_checked; ++i) {
        if (!(sections[i].Characteristics & IMAGE_SCN_MEM_EXECUTE) || sections[i].Misc.VirtualSize < 128u)
            continue;
        u32 at = sections[i].VirtualAddress + sections[i].Misc.VirtualSize - 128u;
        u8 saved[14];
        memcpy(saved, image + at, sizeof(saved));
        memcpy(image + at, image + legacy.zoom_site, sizeof(saved));
        struct fps_draw_camera_layout check;
        /* This location is disjoint from every camera routine in these images. */
        assert(at != legacy.zoom_site);
        assert(!fps_draw_only_resolve_camera_encoded_for_plugin(&game, 0x400000u, &context, &check));
        memcpy(image + at, saved, sizeof(saved));
        assert(fps_draw_only_resolve_camera_encoded_for_plugin(&game, 0x400000u, &context, &check));
        duplicate_checked = 1;
    }
    assert(duplicate_checked);
    printf("PASS camera SDK/legacy parity, stale/duplicate signatures and target checks: %s (scroll=%x zoom=%x)\n", path, legacy.scroll_target,
           legacy.zoom_site);
    kwf_registry_dispose(&f.registry);
    VirtualFree(image, 0, MEM_RELEASE);
    free(raw);
}
int main(int argc, char **argv)
{
    assert(argc > 1);
    for (int i = 1; i < argc; ++i)
        check_image(argv[i]);
    return 0;
}
