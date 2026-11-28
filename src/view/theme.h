/*
 * SPDX-License-Identifier: MIT
 *
 * Screen layout and colour palette.
 */

#pragma once

#include "lvgl.h"

#include <array>

namespace view {

constexpr int kScreenWidth  = 320;
constexpr int kScreenHeight = 170;

// Top bar: screen title on the left, Wi-Fi/battery/clock on the right.
constexpr int kTitleBarHeight = 22;

// Bottom key bar. The CardputerZero key specification puts 22x22 icons for
// keys 4 to 8 centred at these x positions, at y = 153.
constexpr int kKeyBarTop    = 140;
constexpr int kKeyBarHeight = kScreenHeight - kKeyBarTop;
constexpr std::array<int, 5> kKeySlotCenterX = {49, 105, 161, 217, 273};
constexpr int kKeyIconCenterY = 153;
constexpr int kKeyIconSize    = 22;

// Everything between the title bar and the key bar.
constexpr int kContentTop    = kTitleBarHeight;
constexpr int kContentHeight = kKeyBarTop - kTitleBarHeight;

constexpr int kListRowHeight = 23;

struct ThemePalette {
    lv_color_t background;
    lv_color_t surface;
    lv_color_t bar;
    lv_color_t button;
    lv_color_t border;
    lv_color_t selection;
    lv_color_t text;
    lv_color_t text_disabled;  // muted text
    lv_color_t primary;
    lv_color_t on_primary;
    lv_color_t info;
    lv_color_t success;
    lv_color_t warning;
    lv_color_t error;
    lv_color_t danger;
};

ThemePalette palette(bool dark_mode);
void apply_lvgl_theme(lv_display_t* display, bool dark_mode, const lv_font_t* font = LV_FONT_DEFAULT);

} // namespace view
