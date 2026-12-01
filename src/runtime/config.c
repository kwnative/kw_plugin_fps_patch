/* SPDX-FileCopyrightText: 2026 N.Leiten
 * SPDX-License-Identifier: LicenseRef-KW-Game-Plugin
 */
#include "config.h"
#include <errno.h>
#include <wchar.h>

void config_set_defaults(FpsConfig *config)
{
    config->enabled = TRUE;
    config->valid = TRUE;
    config->target_fps = 150;
    config->logging = FALSE;
    config->diagnostics = FALSE;
    config->stall_guard = TRUE;
    config->draw_only = TRUE;
}

BOOL config_load(FpsConfig *config, const wchar_t *path)
{
    DWORD attributes;
    wchar_t renderer[32], fps_text[64], *end;
    unsigned long long fps;
    if (config == NULL || path == NULL)
        return FALSE;
    attributes = GetFileAttributesW(path);
    if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
        return FALSE;
    }

    /* A TRUE return means the INI existed, not that every setting was valid. */
    config->enabled = GetPrivateProfileIntW(L"fps_patch", L"enabled", config->enabled, path) != 0;
    GetPrivateProfileStringW(L"fps_patch", L"renderer", L"draw_only", renderer, 32, path);
    if (!_wcsicmp(renderer, L"draw_only")) config->draw_only = TRUE;
    else if (!_wcsicmp(renderer, L"legacy")) config->draw_only = FALSE;
    else config->valid = FALSE;
    GetPrivateProfileStringW(L"fps_patch", L"target_fps", L"150", fps_text, 64, path);
    errno = 0;
    end = NULL;
    fps = wcstoull(fps_text, &end, 10);
    if (fps_text[0] < L'0' || fps_text[0] > L'9' || !end || *end || fps < 45u) config->valid = FALSE;
    if (errno == ERANGE || fps > (config->draw_only ? 150u : 90u)) fps = config->draw_only ? 150u : 90u;
    if (!config->draw_only && fps % 15u != 0u) config->valid = FALSE;
    config->target_fps = config->valid ? (u32)fps : 0u;
    config->logging = GetPrivateProfileIntW(L"fps_patch", L"logging", config->logging, path) != 0;
    config->diagnostics = GetPrivateProfileIntW(L"fps_patch", L"diagnostics", config->diagnostics, path) != 0;
    config->stall_guard = GetPrivateProfileIntW(L"fps_patch", L"stall_guard", config->stall_guard, path) != 0;
    return TRUE;
}
