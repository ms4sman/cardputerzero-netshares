/*
 * SPDX-License-Identifier: MIT
 */

#include "confirm_dialog.h"

#include "asset_manager.h"
#include "base_viewmodel.h"
#include "keys.h"
#include "system_sounds.h"
#include "theme.h"

#include <utility>

namespace view::widgets {
namespace {

constexpr int32_t kPanelWidth   = 258;
constexpr int32_t kPanelHeight  = 122;
constexpr int32_t kButtonHeight = 23;
constexpr uint32_t kPanelColor  = 0x474747;
constexpr uint32_t kCancelColor = 0x6D6D6D;

lv_obj_t* make_button(lv_obj_t* parent, const lv_font_t* font, lv_obj_t** label_out) {
    auto* button = lv_obj_create(parent);
    lv_obj_remove_style_all(button);
    lv_obj_set_size(button, LV_SIZE_CONTENT, kButtonHeight);
    lv_obj_set_style_min_width(button, 96, 0);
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

    // Message (up to two lines, e.g. an error) and the item's name, centred
    // together above the buttons.
    auto* text_area = lv_obj_create(panel);
    lv_obj_remove_style_all(text_area);
    lv_obj_set_size(text_area, kPanelWidth - 24, kPanelHeight - kButtonHeight - 22);
    lv_obj_align(text_area, LV_ALIGN_TOP_MID, 0, 6);
    lv_obj_set_flex_flow(text_area, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(text_area, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(text_area, 4, 0);
    lv_obj_clear_flag(text_area, LV_OBJ_FLAG_SCROLLABLE);

    const auto* prompt_font = assets_.load_standard_font(12);
    prompt_ = lv_label_create(text_area);
    lv_obj_set_width(prompt_, kPanelWidth - 24);
    lv_obj_set_style_max_height(prompt_, lv_font_get_line_height(prompt_font) * 2, 0);
    lv_label_set_long_mode(prompt_, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(prompt_, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(prompt_, prompt_font, 0);
    lv_obj_set_style_text_color(prompt_, lv_color_hex(0xBCBCBC), 0);

    const auto* subject_font = assets_.load_standard_font(14, app::StandardFontWeight::Bold);
    subject_ = lv_label_create(text_area);
    lv_obj_set_size(subject_, kPanelWidth - 24, lv_font_get_line_height(subject_font));
    lv_label_set_long_mode(subject_, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(subject_, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(subject_, subject_font, 0);
    lv_obj_set_style_text_color(subject_, lv_color_white(), 0);

    // In place of the subject: a code such as a key fingerprint, in
    // monospace, on up to two lines (the caller breaks them).
    const auto* code_font = assets_.load_mono_font(12);
    code_ = lv_label_create(text_area);
    lv_obj_set_width(code_, kPanelWidth - 24);
    lv_obj_set_style_max_height(code_, lv_font_get_line_height(code_font) * 2, 0);
    lv_label_set_long_mode(code_, LV_LABEL_LONG_CLIP);
    lv_obj_set_style_text_align(code_, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(code_, code_font, 0);
    lv_obj_set_style_text_color(code_, lv_color_white(), 0);
    lv_obj_add_flag(code_, LV_OBJ_FLAG_HIDDEN);

    // A third choice, on Tab (set_alternative()): a detail line (where a
    // download goes) and the hint, each one line, cut at the end.
    alternative_detail_ = lv_label_create(text_area);
    lv_obj_set_size(alternative_detail_, kPanelWidth - 24, lv_font_get_line_height(prompt_font));
    lv_label_set_long_mode(alternative_detail_, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(alternative_detail_, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(alternative_detail_, prompt_font, 0);
    lv_obj_set_style_text_color(alternative_detail_, lv_color_hex(0xBCBCBC), 0);
    lv_obj_add_flag(alternative_detail_, LV_OBJ_FLAG_HIDDEN);

    alternative_ = lv_label_create(text_area);
    lv_obj_set_size(alternative_, kPanelWidth - 24, lv_font_get_line_height(prompt_font));
    lv_label_set_long_mode(alternative_, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(alternative_, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(alternative_, prompt_font, 0);
    lv_obj_set_style_text_color(alternative_, lv_color_hex(0x8E8E8E), 0);
    lv_obj_add_flag(alternative_, LV_OBJ_FLAG_HIDDEN);

    // Buttons sized to their labels ("Enter: OK" to "Enter: Download"),
    // centred as a row; with Cancel hidden, OK sits in the middle.
    auto* buttons = lv_obj_create(panel);
    lv_obj_remove_style_all(buttons);
    lv_obj_set_size(buttons, kPanelWidth - 16, kButtonHeight);
    lv_obj_align(buttons, LV_ALIGN_BOTTOM_MID, 0, -12);
    lv_obj_set_flex_flow(buttons, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(buttons, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(buttons, 10, 0);
    lv_obj_clear_flag(buttons, LV_OBJ_FLAG_SCROLLABLE);

    auto* button_font = assets_.load_standard_font(12, app::StandardFontWeight::Bold);
    lv_obj_t* cancel_label = nullptr;
    cancel_button_ = make_button(buttons, button_font, &cancel_label);
    lv_obj_set_style_bg_color(cancel_button_, lv_color_hex(kCancelColor), 0);
    lv_obj_set_style_text_color(cancel_label, lv_color_hex(0xF3F3F3), 0);
    lv_label_set_text(cancel_label, "Esc: Cancel");

    confirm_button_ = make_button(buttons, button_font, &confirm_label_);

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
    } else {
        lv_obj_add_flag(cancel_button_, LV_OBJ_FLAG_HIDDEN);
    }

    lv_label_set_text(prompt_, prompt.c_str());
    lv_obj_add_flag(code_, LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(subject_, subject.c_str());
    if (subject.empty()) {
        lv_obj_add_flag(subject_, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_remove_flag(subject_, LV_OBJ_FLAG_HIDDEN);
    }
    const std::string text = "Enter: " + confirm_label;
    lv_label_set_text(confirm_label_, text.c_str());
    lv_obj_set_style_bg_color(confirm_button_, destructive ? colors.danger : colors.primary, 0);
    lv_obj_set_style_text_color(confirm_label_, destructive ? lv_color_hex(0xFFECEC) : colors.on_primary, 0);

    on_confirm_ = std::move(on_confirm);
    on_alternative_ = nullptr;
    lv_obj_add_flag(alternative_detail_, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(alternative_, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(core_obj_);
    lv_obj_remove_flag(core_obj_, LV_OBJ_FLAG_HIDDEN);
}

void ConfirmDialog::show_code(const std::string& prompt,
                              const std::string& code,
                              const std::string& confirm_label,
                              bool destructive,
                              std::function<void()> on_confirm,
                              bool show_cancel) {
    show(prompt, "", confirm_label, destructive, std::move(on_confirm), show_cancel);
    lv_label_set_text(code_, code.c_str());
    lv_obj_remove_flag(code_, LV_OBJ_FLAG_HIDDEN);
}

void ConfirmDialog::set_alternative(const std::string& detail, const std::string& hint,
                                    std::function<void()> on_tab) {
    if (!core_obj_) {
        return;
    }
    on_alternative_ = std::move(on_tab);
    lv_label_set_text(alternative_detail_, detail.c_str());
    if (detail.empty()) {
        lv_obj_add_flag(alternative_detail_, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_remove_flag(alternative_detail_, LV_OBJ_FLAG_HIDDEN);
    }
    lv_label_set_text(alternative_, hint.c_str());
    lv_obj_remove_flag(alternative_, LV_OBJ_FLAG_HIDDEN);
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
        on_alternative_ = nullptr;
        if (callback) {
            callback();
        }
    } else if (key == LV_KEY_ESC) {
        hide();
        on_confirm_ = nullptr;
        on_alternative_ = nullptr;
    } else if (key == platform::kKeyTab && on_alternative_) {
        platform::play_sound(platform::Sound::Select);
        hide();
        auto callback = std::move(on_alternative_);
        on_alternative_ = nullptr;
        on_confirm_ = nullptr;
        callback();
    }
    return true;
}

} // namespace view::widgets
