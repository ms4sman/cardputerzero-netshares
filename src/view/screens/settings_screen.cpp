/*
 * SPDX-License-Identifier: MIT
 */

#include "settings_screen.h"

#include "asset_manager.h"
#include "keys.h"
#include "settings.h"
#include "text_fit.h"
#include "theme.h"
#include "toast.h"
#include "ui_const.h"

#include <utility>

namespace screen {
namespace {

constexpr int32_t kRowHeight  = 40;
constexpr int32_t kRowGap     = 3;
constexpr int32_t kRowMargin  = 4;
constexpr int32_t kTextX      = 10;
constexpr int32_t kRowWidth   = view::kScreenWidth - kRowMargin * 2;
constexpr int32_t kTextWidth  = kRowWidth - kTextX * 2;

std::string home_path(const std::string& path) {
    return model::display_path(path, model::home_dir());
}

} // namespace

SettingsScreen::SettingsScreen(ScreenContext context) : BaseScreen(context) {}

void SettingsScreen::build_content(lv_obj_t* content) {
    view_model().set_title("Settings");

    add_row(
        content, "Download folder",
        [this]() { return home_path(view_model().download_dir()); },
        [this]() { change_download_dir(); });

    key_bar().set_hints({{"Enter", "Change"}, {"Esc", "Back"}});
    refresh();
    select(0);
}

void SettingsScreen::add_row(lv_obj_t* content,
                             std::string name,
                             std::function<std::string()> value,
                             std::function<void()> change) {
    const auto colors = view::palette(view_model().is_dark_mode());
    const int32_t y = kRowGap + static_cast<int32_t>(rows_.size()) * (kRowHeight + kRowGap);

    Row row;
    row.name = std::move(name);
    row.value = std::move(value);
    row.change = std::move(change);

    row.box = lv_obj_create(content);
    lv_obj_remove_style_all(row.box);
    lv_obj_set_pos(row.box, kRowMargin, y);
    lv_obj_set_size(row.box, kRowWidth, kRowHeight);
    lv_obj_set_style_radius(row.box, 5, 0);
    lv_obj_set_style_bg_color(row.box, colors.selection, 0);
    lv_obj_clear_flag(row.box, LV_OBJ_FLAG_SCROLLABLE);

    // Fixed one-line heights: with automatic height LVGL wraps long text.
    const auto* name_font = assets().load_standard_font(13);
    row.name_label = lv_label_create(row.box);
    lv_obj_set_style_text_font(row.name_label, name_font, 0);
    lv_obj_set_size(row.name_label, kTextWidth, lv_font_get_line_height(name_font));
    lv_label_set_long_mode(row.name_label, LV_LABEL_LONG_CLIP);
    lv_label_set_text(row.name_label, row.name.c_str());
    lv_obj_set_pos(row.name_label, kTextX, 3);

    const auto* value_font = assets().load_standard_font(12);
    row.value_label = lv_label_create(row.box);
    lv_obj_set_style_text_font(row.value_label, value_font, 0);
    lv_obj_set_style_text_color(row.value_label, colors.text_disabled, 0);
    lv_obj_set_size(row.value_label, kTextWidth, lv_font_get_line_height(value_font));
    lv_label_set_long_mode(row.value_label, LV_LABEL_LONG_CLIP);
    lv_obj_set_pos(row.value_label, kTextX, 21);

    rows_.push_back(std::move(row));
}

void SettingsScreen::refresh() {
    for (auto& row : rows_) {
        // Long paths keep their end (the folder's own name) visible.
        view::set_text_keep_end(row.value_label, row.value(), kTextWidth);
    }
}

void SettingsScreen::select(std::size_t index) {
    if (rows_.empty()) {
        return;
    }
    selected_ = index < rows_.size() ? index : rows_.size() - 1;
    const auto colors = view::palette(view_model().is_dark_mode());
    for (std::size_t i = 0; i < rows_.size(); ++i) {
        const bool on = i == selected_;
        lv_obj_set_style_bg_opa(rows_[i].box, on ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        lv_obj_set_style_text_color(rows_[i].name_label, on ? colors.text : colors.text_disabled, 0);
    }
}

bool SettingsScreen::handle_key(uint32_t key, platform::KeyPhase phase) {
    if (phase == platform::KeyPhase::LongPress) {
        return false;
    }
    if (platform::is_up(key, false)) {
        select(selected_ > 0 ? selected_ - 1 : 0);
        return true;
    }
    if (platform::is_down(key, false)) {
        select(selected_ + 1);
        return true;
    }
    if (phase != platform::KeyPhase::Press) {
        return false;
    }
    switch (key) {
        case LV_KEY_ENTER:
            if (selected_ < rows_.size() && rows_[selected_].change) {
                rows_[selected_].change();
            }
            return true;
        case LV_KEY_ESC:
            view_model().show_servers();
            return true;
        default:
            return false;
    }
}

void SettingsScreen::change_download_dir() {
    ask_text("Download folder (empty = default)", false,
             [this](const std::string& text) {
                 if (const auto error = view_model().set_download_dir(text); !error.empty()) {
                     inform(error, text);
                     return;
                 }
                 refresh();
                 toast().show("Downloads go to " + home_path(view_model().download_dir()),
                              view::widgets::ToastTone::Success, 3000);
             },
             home_path(view_model().download_dir()));
}

view::widgets::HelpContent SettingsScreen::help() const {
    return {"Settings",
            {
                {"F / X", "Move up / down"},
                {"Enter", "Change the setting"},
                {"Esc", "Back to servers"},
                {"~ in a path", "Your home folder"},
                {"Empty folder", "Use ~/Downloads/NetShares"},
            }};
}

} // namespace screen
