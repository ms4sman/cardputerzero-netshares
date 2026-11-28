/*
 * SPDX-License-Identifier: MIT
 */

#include "confirm_dialog.h"

#include "asset_manager.h"
#include "base_viewmodel.h"
#include "theme.h"

#include <utility>

namespace view::widgets {
namespace {

constexpr int32_t kPanelWidth   = 258;
constexpr int32_t kPanelHeight  = 108;
constexpr int32_t kButtonHeight = 23;
constexpr uint32_t kPanelColor  = 0x474747;
constexpr uint32_t kCancelColor = 0x6D6D6D;

lv_obj_t* make_button(lv_obj_t* parent, const lv_font_t* font, lv_obj_t** label_out) {
    auto* button = lv_obj_create(parent);
    lv_obj_remove_style_all(button);
    lv_obj_set_height(button, kButtonHeight);
    lv_obj_set_style_radius(button, 5, 0);
    lv_obj_set_style_bg_opa(button, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_hor(button, 10, 0);
    lv_obj_clear_flag(button, LV_OBJ_FLAG_SCROLLABLE);

    auto* label = lv_label_create(button);
    lv_obj_set_style_text_font(label, font, 0);
    lv_obj_center(label);
    *label_out = label;
    return button;
}

} // namespace

ConfirmDialog::ConfirmDialog(lv_obj_t* parent, viewmodel::BaseViewModel& view_model, app::AssetManager& assets)
    : BaseWidgets(parent), view_model_(view_model), assets_(assets) {}

void ConfirmDialog::build() {
    if (core_obj_) {
        return;
    }

    // Full-screen dimmed backdrop.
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
    lv_obj_set_style_text_font(prompt_, assets_.load_standard_font(12), 0);
    lv_obj_set_style_text_color(prompt_, lv_color_hex(0xBCBCBC), 0);
    lv_obj_align(prompt_, LV_ALIGN_TOP_MID, 0, 12);

    subject_ = lv_label_create(panel);
    lv_obj_set_width(subject_, kPanelWidth - 24);
    lv_label_set_long_mode(subject_, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(subject_, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(subject_, assets_.load_standard_font(14, app::StandardFontWeight::Bold), 0);
    lv_obj_set_style_text_color(subject_, lv_color_white(), 0);
    lv_obj_align(subject_, LV_ALIGN_TOP_MID, 0, 34);

    auto* button_font = assets_.load_standard_font(12, app::StandardFontWeight::Bold);
    lv_obj_t* cancel_label = nullptr;
    cancel_button_ = make_button(panel, button_font, &cancel_label);
    lv_obj_set_width(cancel_button_, 100);
    lv_obj_set_style_bg_color(cancel_button_, lv_color_hex(kCancelColor), 0);
    lv_obj_set_style_text_color(cancel_label, lv_color_hex(0xF3F3F3), 0);
    lv_label_set_text(cancel_label, "Esc: Cancel");
    lv_obj_align(cancel_button_, LV_ALIGN_BOTTOM_LEFT, 16, -12);

    confirm_button_ = make_button(panel, button_font, &confirm_label_);
    lv_obj_set_width(confirm_button_, 106);
    lv_obj_align(confirm_button_, LV_ALIGN_BOTTOM_RIGHT, -16, -12);

    hide();
}

void ConfirmDialog::show(const std::string& prompt,
                         const std::string& subject,
                         const std::string& confirm_label,
                         bool destructive,
                         std::function<void()> on_confirm,
                         bool show_cancel) {
    if (!core_obj_) {
        build();
    }
    const auto colors = palette(view_model_.is_dark_mode());
    if (show_cancel) {
        lv_obj_remove_flag(cancel_button_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_align(confirm_button_, LV_ALIGN_BOTTOM_RIGHT, -16, -12);
    } else {
        lv_obj_add_flag(cancel_button_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_align(confirm_button_, LV_ALIGN_BOTTOM_MID, 0, -12);
    }

    lv_label_set_text(prompt_, prompt.c_str());
    lv_label_set_text(subject_, subject.c_str());
    const std::string text = "Enter: " + confirm_label;
    lv_label_set_text(confirm_label_, text.c_str());
    lv_obj_set_style_bg_color(confirm_button_, destructive ? colors.danger : colors.primary, 0);
    lv_obj_set_style_text_color(confirm_label_, destructive ? lv_color_hex(0xFFECEC) : colors.on_primary, 0);

    on_confirm_ = std::move(on_confirm);
    lv_obj_move_foreground(core_obj_);
    lv_obj_remove_flag(core_obj_, LV_OBJ_FLAG_HIDDEN);
}

void ConfirmDialog::hide() {
    if (core_obj_ && lv_obj_is_valid(core_obj_)) {
        lv_obj_add_flag(core_obj_, LV_OBJ_FLAG_HIDDEN);
    }
}

bool ConfirmDialog::visible() const {
    return core_obj_ && lv_obj_is_valid(core_obj_) && !lv_obj_has_flag(core_obj_, LV_OBJ_FLAG_HIDDEN);
}

bool ConfirmDialog::handle_key(uint32_t key) {
    if (!visible()) {
        return false;
    }
    if (key == LV_KEY_ENTER) {
        hide();
        // Move the callback out first: it may destroy this dialog's screen.
        auto callback = std::move(on_confirm_);
        on_confirm_ = nullptr;
        if (callback) {
            callback();
        }
    } else if (key == LV_KEY_ESC) {
        hide();
        on_confirm_ = nullptr;
    }
    return true;
}

} // namespace view::widgets
