/*
 * SPDX-License-Identifier: MIT
 */

#include "about_screen.h"

#include "asset_manager.h"
#include "keys.h"
#include "theme.h"

#include <cstring>
#include <string>

#ifndef NETSHARES_VERSION
#define NETSHARES_VERSION "unknown"
#endif

namespace screen {
namespace {

constexpr const char* kSourceUrl = "https://github.com/ms4sman/cardputerzero-netshares";

constexpr int32_t kTextX     = 10;
constexpr int32_t kQrSize    = 98;
constexpr int32_t kQrPadding = 4;  // white quiet zone around the code, so phones can read it
constexpr int32_t kQrBox     = kQrSize + kQrPadding * 2;
constexpr int32_t kQrX       = view::kScreenWidth - kQrBox - 8;
constexpr int32_t kTextWidth = kQrX - kTextX - 4;

} // namespace

AboutScreen::AboutScreen(ScreenContext context) : BaseScreen(context) {}

void AboutScreen::build_content(lv_obj_t* content) {
    view_model().set_title("About");
    const auto colors = view::palette(view_model().is_dark_mode());

    int32_t y = 4;
    const auto add_line = [&](const std::string& text, const lv_font_t* font, lv_color_t color) {
        auto* label = lv_label_create(content);
        lv_obj_set_style_text_font(label, font, 0);
        lv_obj_set_style_text_color(label, color, 0);
        // Fixed one-line height: with automatic height LVGL wraps long text.
        lv_obj_set_size(label, kTextWidth, lv_font_get_line_height(font));
        lv_label_set_long_mode(label, LV_LABEL_LONG_DOT);
        lv_label_set_text(label, text.c_str());
        lv_obj_set_pos(label, kTextX, y);
        y += lv_font_get_line_height(font) + 1;
    };

    const auto* title_font = assets().load_standard_font(16, app::StandardFontWeight::Bold);
    const auto* font = assets().load_standard_font(12);
    add_line("NetShares", title_font, colors.primary);
    y += 2;
    add_line(std::string("Version ") + NETSHARES_VERSION, font, colors.text);
    add_line("MIT license, by ms4sman", font, colors.text);
    add_line("libsmb2, libssh (LGPL-2.1)", font, colors.text_disabled);
    add_line("curl, expat, OpenSSL, LVGL", font, colors.text_disabled);
    add_line("DejaVu fonts, Phosphor icons", font, colors.text_disabled);
    add_line("Source code: scan the QR", font, colors.text);

    auto* box = lv_obj_create(content);
    lv_obj_remove_style_all(box);
    lv_obj_set_size(box, kQrBox, kQrBox);
    lv_obj_set_pos(box, kQrX, (view::kContentHeight - kQrBox) / 2);
    lv_obj_set_style_bg_color(box, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(box, 3, 0);
    lv_obj_clear_flag(box, LV_OBJ_FLAG_SCROLLABLE);

    auto* qr = lv_qrcode_create(box);
    lv_qrcode_set_size(qr, kQrSize);
    lv_qrcode_set_dark_color(qr, lv_color_black());
    lv_qrcode_set_light_color(qr, lv_color_white());
    lv_qrcode_update(qr, kSourceUrl, static_cast<uint32_t>(std::strlen(kSourceUrl)));
    lv_obj_center(qr);

    key_bar().set_hints({{"Esc", "Back"}});
}

bool AboutScreen::handle_key(uint32_t key, platform::KeyPhase phase) {
    if (key == LV_KEY_ESC && phase == platform::KeyPhase::Press) {
        view_model().show_settings();
        return true;
    }
    return false;
}

view::widgets::HelpContent AboutScreen::help() const {
    return {"About NetShares",
            {
                {"Esc", "Back to settings"},
                {"QR code", "Opens the source on GitHub"},
                {"Source", "github.com/ms4sman/"},
                {"", "cardputerzero-netshares"},
                {"Notices", "/usr/share/doc/netshares"},
            }};
}

} // namespace screen
