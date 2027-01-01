// NCM-OUI GUI 主题：Windows 11 Fluent 风格浅色 / 深色调色板。
#pragma once

#include <stdint.h>

struct Palette {
    bool dark;
    uint32_t window;
    uint32_t chrome;
    uint32_t surface;
    uint32_t surface_soft;
    uint32_t elevated;
    uint32_t hover;
    uint32_t pressed;
    uint32_t border_subtle;
    uint32_t border;
    uint32_t border_strong;
    uint32_t text;
    uint32_t muted;
    uint32_t disabled;
    uint32_t primary;
    uint32_t primary_hover;
    uint32_t primary_pressed;
    uint32_t on_accent;
    uint32_t selection;
    uint32_t selection_border;
    uint32_t success;
    uint32_t success_bg;
    uint32_t warning;
    uint32_t warning_bg;
    uint32_t danger;
    uint32_t danger_bg;
    uint32_t scrim;
    uint32_t shadow;
};

inline const Palette &palette_for(bool dark)
{
    static const Palette light = {
        false,
        0xFFF3F3F3, 0xFFF3F3F3, 0xFFFFFFFF, 0xFFF7F7F7, 0xFFF7F7F7,
        0xFFEFEFEF, 0xFFE5E5E5, 0xFFE5E5E5, 0xFFD1D1D1, 0xFFA9A9A9,
        0xFF1A1A1A, 0xFF5D5D5D, 0xFFA5A5A5, 0xFF60CDFF, 0xFF4FBAE8,
        0xFF3AA5D6, 0xFF000000, 0xFFCCE4F7, 0xFF99C6EA,
        0xFF0F7B0F, 0xFFDFF6DD, 0xFF9D5D00, 0xFFFFF4CE,
        0xFFC42B1C, 0xFFFDE7E9, 0x59000000, 0x33000000,
    };
    static const Palette darkPalette = {
        true,
        0xFF202020, 0xFF202020, 0xFF2B2B2B, 0xFF262626, 0xFF383838,
        0xFF3F3F3F, 0xFF333333, 0xFF3A3A3A, 0xFF545454, 0xFF767676,
        0xFFFFFFFF, 0xFFC5C5C5, 0xFF8A8A8A, 0xFF60CDFF, 0xFF7BD8FF,
        0xFF4FB9E6, 0xFF000000, 0xFF1F3A4D, 0xFF3D6A8C,
        0xFF6CCB5F, 0xFF2E3D25, 0xFFFCE100, 0xFF433519,
        0xFFFF99A4, 0xFF442726, 0x80000000, 0x66000000,
    };
    return dark ? darkPalette : light;
}
