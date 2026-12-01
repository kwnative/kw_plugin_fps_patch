/* SPDX-FileCopyrightText: 2026 N.Leiten
 * SPDX-License-Identifier: LicenseRef-KW-Game-Plugin */
#include "../src/runtime/config.h"
#include <stdio.h>

int main(void)
{
    wchar_t directory[MAX_PATH], path[MAX_PATH];
    if (!GetTempPathW(MAX_PATH, directory) || !GetTempFileNameW(directory, L"fps", 0, path)) return 2;
    FpsConfig config;
    config_set_defaults(&config);
    if (!config.draw_only || config.target_fps != 150 || !config.stall_guard) return 1;
    if (!WritePrivateProfileStringW(L"fps_patch", L"renderer", L"legacy", path)) return 2;
    if (!config_load(&config, path) || !config.valid || config.draw_only || config.target_fps != 90) return 1;
    if (!WritePrivateProfileStringW(L"fps_patch", L"renderer", L"legacy", path) ||
        !WritePrivateProfileStringW(L"fps_patch", L"target_fps", L"75", path)) return 2;
    if (!config_load(&config, path) || !config.valid || config.draw_only || config.target_fps != 75) return 1;
    if (!WritePrivateProfileStringW(L"fps_patch", L"target_fps", L"999", path)) return 2;
    config_set_defaults(&config);
    if (!config_load(&config, path) || !config.valid || config.draw_only || config.target_fps != 90) return 1;
    if (!WritePrivateProfileStringW(L"fps_patch", L"renderer", L"draw_only", path)) return 2;
    config_set_defaults(&config);
    if (!config_load(&config, path) || !config.valid || !config.draw_only || config.target_fps != 150) return 1;
    if (!WritePrivateProfileStringW(L"fps_patch", L"target_fps", L"144", path)) return 2;
    config_set_defaults(&config);
    if (!config_load(&config, path) || !config.valid || config.target_fps != 144) return 1;
    if (!WritePrivateProfileStringW(L"fps_patch", L"target_fps", L"184467440737095516160000", path)) return 2;
    config_set_defaults(&config);
    if (!config_load(&config, path) || !config.valid || config.target_fps != 150) return 1;
    if (!WritePrivateProfileStringW(L"fps_patch", L"renderer", L"unknown", path)) return 2;
    config_set_defaults(&config);
    if (!config_load(&config, path) || config.valid) return 1;
    DeleteFileW(path);
    puts("PASS renderer config defaults, legacy selection and invalid-mode rejection");
    return 0;
}
