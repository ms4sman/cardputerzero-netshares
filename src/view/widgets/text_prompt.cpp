/*
 * SPDX-License-Identifier: MIT
 */

#include "text_prompt.h"

#include "asset_manager.h"
#include "base_viewmodel.h"
#include "keys.h"
#include "theme.h"

#include <utility>

namespace view::widgets {
namespace {

constexpr int32_t kPanelWidth  = 280;
constexpr int32_t kPanelHeight = 100;
constexpr uint32_t kPanelColor = 0x474747;

} // namespace

TextPrompt::TextPrompt(lv_obj_t* parent, viewmodel::BaseViewModel& view_model, app::AssetManager& assets)
    : BaseWidgets(parent), view_model_(view_model), assets_(assets) {}

void TextPrompt::build() {
    if (core_obj_) {
        return;
    }
    const auto colors = palette(view_model_.is_dark_mode());

    core_obj_ = lv_obj_create(parent_);
    lv_obj_remove_style_all(core_obj_);
    lv_obj_set_size(core_obj_, kScreenWidth, kScreenHeight);
    lv_obj_set_style_bg_color(core_obj_, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(core_obj_, LV_OPA_60, 0);
    lv_obj_clear_flag(core_obj_, LV_OBJ_FLAG_SCROLLABLE);

    auto* panel = lv_obj_create(core_obj_);
    lv_obj_remove_style_all(panel);
    lv_obj_set_size(panel, kPanelWidth, kPanelHeight);
    lv_obj_center(panel);
    lv_obj_set_style_radius(panel, 14, 0);
    lv_obj_set_style_bg_opa(panel, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(panel, lv_color_hex(kPanelColor), 0);
    lv_obj_clear_flag(panel, LV_OBJ_FLAG_SCROLLABLE);

    prompt_ = lv_label_create(panel);
    lv_obj_set_width(prompt_, kPanelWidth - 24);
    lv_label_set_long_mode(prompt_, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(prompt_, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(prompt_, assets_.load_standard_font(12), 0);
    lv_obj_set_style_text_color(prompt_, lv_color_hex(0xDDDDDD), 0);
    lv_obj_align(prompt_, LV_ALIGN_TOP_MID, 0, 12);

    input_ = lv_textarea_create(panel);
    lv_textarea_set_one_line(input_, true);
    lv_textarea_set_max_length(input_, 128);
    lv_obj_set_size(input_, kPanelWidth - 32, 24);
    lv_obj_align(input_, LV_ALIGN_TOP_MID, 0, 34);
    lv_obj_set_style_text_font(input_, assets_.load_standard_font(13), 0);
    lv_obj_set_style_text_color(input_, colors.text, 0);
    lv_obj_set_style_bg_color(input_, colors.bar, 0);
    lv_obj_set_style_bg_opa(input_, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(input_, 1, 0);
    lv_obj_set_style_border_color(input_, colors.primary, 0);
    lv_obj_set_style_radius(input_, 4, 0);
    lv_obj_set_style_pad_hor(input_, 6, 0);
    lv_obj_set_style_pad_ver(input_, 3, 0);
    lv_obj_set_scrollbar_mode(input_, LV_SCROLLBAR_MODE_OFF);
    lv_obj_remove_flag(input_, LV_OBJ_FLAG_CLICK_FOCUSABLE);
    lv_obj_add_state(input_, LV_STATE_FOCUSED);  // shows the cursor

    auto* hint = lv_label_create(panel);
    lv_label_set_text(hint, "Enter: OK     Esc: Cancel");
    lv_obj_set_style_text_font(hint, assets_.load_standard_font(12, app::StandardFontWeight::Bold), 0);
    lv_obj_set_style_text_color(hint, colors.primary, 0);
    lv_obj_align(hint, LV_ALIGN_BOTTOM_MID, 0, -10);

    hide();
}

void TextPrompt::show(const std::string& prompt,
                      bool password,
                      std::function<void(const std::string&)> on_submit,
                      const std::string& initial) {
    if (!core_obj_) {
        build();
    }
    lv_label_set_text(prompt_, prompt.c_str());
    lv_textarea_set_password_mode(input_, password);
    lv_textarea_set_text(input_, initial.c_str());
    lv_textarea_set_cursor_pos(input_, LV_TEXTAREA_CURSOR_LAST);
    on_submit_ = std::move(on_submit);
    lv_obj_move_foreground(core_obj_);
    lv_obj_remove_flag(core_obj_, LV_OBJ_FLAG_HIDDEN);
}

void TextPrompt::hide() {
    if (core_obj_ && lv_obj_is_valid(core_obj_)) {
        lv_obj_add_flag(core_obj_, LV_OBJ_FLAG_HIDDEN);
        if (input_) {
            lv_textarea_set_text(input_, "");  // don't leave a typed password around
        }
    }
}

bool TextPrompt::visible() const {
    return core_obj_ && lv_obj_is_valid(core_obj_) && !lv_obj_has_flag(core_obj_, LV_OBJ_FLAG_HIDDEN);
}

bool TextPrompt::handle_key(uint32_t key) {
    if (!visible()) {
        return false;
    }
    switch (key) {
        case LV_KEY_ENTER: {
            const std::string text = lv_textarea_get_text(input_);
            auto callback = std::move(on_submit_);
            on_submit_ = nullptr;
            hide();
            if (callback) {
                callback(text);
            }
            break;
        }
        case LV_KEY_ESC:
            on_submit_ = nullptr;
            hide();
            break;
        case LV_KEY_BACKSPACE:
            lv_textarea_delete_char(input_);
            break;
        case LV_KEY_DEL:
            lv_textarea_delete_char_forward(input_);
            break;
        case LV_KEY_LEFT:
            lv_textarea_cursor_left(input_);
            break;
        case LV_KEY_RIGHT:
            lv_textarea_cursor_right(input_);
            break;
        default:
            if (platform::is_printable(key)) {
                lv_textarea_add_char(input_, key);
            }
            break;
    }
    return true;
}

} // namespace view::widgets
