/*
 * SPDX-License-Identifier: MIT
 */

#include "theme.h"

#include "ui_const.h"

namespace view {

ThemePalette palette(bool dark_mode) {
    if (dark_mode) {
        using namespace color::dark;
        return {
            lv_color_hex(kBackground), lv_color_hex(kSurface),   lv_color_hex(kBar),
            lv_color_hex(kButton),     lv_color_hex(kBorder),    lv_color_hex(kSelection),
            lv_color_hex(kText),       lv_color_hex(kTextMuted), lv_color_hex(kPrimary),
            lv_color_hex(kOnPrimary),  lv_color_hex(kInfo),      lv_color_hex(kSuccess),
            lv_color_hex(kWarning),    lv_color_hex(kError),     lv_color_hex(kDanger),
        };
    }

    using namespace color::light;
    return {
        lv_color_hex(kBackground), lv_color_hex(kSurface),   lv_color_hex(kBar),
        lv_color_hex(kButton),     lv_color_hex(kBorder),    lv_color_hex(kSelection),
        lv_color_hex(kText),       lv_color_hex(kTextMuted), lv_color_hex(kPrimary),
        lv_color_hex(kOnPrimary),  lv_color_hex(kInfo),      lv_color_hex(kSuccess),
        lv_color_hex(kWarning),    lv_color_hex(kError),     lv_color_hex(kDanger),
    };
}

void apply_lvgl_theme(lv_display_t* display, bool dark_mode, const lv_font_t* font) {
    if (!display) {
        return;
    }
    const auto colors = palette(dark_mode);
    lv_theme_t* theme = lv_theme_default_init(display, colors.primary, colors.info, dark_mode, font);
    lv_display_set_theme(display, theme);
}

} // namespace view
