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

// "1 server" / "3 servers".
std::string count_text(std::size_t count, const char* one, const char* many) {
    return std::to_string(count) + " " + (count == 1 ? one : many);
}

} // namespace

SettingsScreen::SettingsScreen(ScreenContext context) : BaseScreen(context) {}

void SettingsScreen::build_content(lv_obj_t* content) {
    view_model().set_title("Settings");

    list_ = lv_obj_create(content);
    lv_obj_remove_style_all(list_);
    lv_obj_set_size(list_, view::kScreenWidth, view::kContentHeight);
    lv_obj_set_flex_flow(list_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_ver(list_, kRowGap, 0);
    lv_obj_set_style_pad_hor(list_, kRowMargin, 0);
    lv_obj_set_style_pad_row(list_, kRowGap, 0);
    lv_obj_set_scroll_dir(list_, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(list_, LV_SCROLLBAR_MODE_OFF);

    add_row("Download folder", "Change", [this]() { return home_path(view_model().download_dir()); },
            [this]() { change_download_dir(); });
    add_row("Upload picker opens in", "Change", [this]() { return home_path(view_model().upload_dir()); },
            [this]() { change_upload_dir(); });
    add_row("When a file already exists", "Change",
            [this]() {
                const auto choice = view_model().existing_files();
                return choice == model::ExistingFiles::Ask ? std::string("Ask each time")
                                                           : std::string(model::existing_files_label(choice));
            },
            [this]() { choose_existing_files(); });
    add_row("Forget saved passwords", "Forget",
            [this]() {
                const std::size_t count = view_model().saved_password_count();
                return count == 0 ? std::string("None saved") : count_text(count, "server", "servers") + " with one";
            },
            [this]() { confirm_forget_passwords(); });
    add_row("Forget server keys and certificates", "Forget",
            [this]() {
                const std::size_t count = view_model().saved_host_key_count();
                return count == 0 ? std::string("None saved") : std::to_string(count) + " saved";
            },
            [this]() { confirm_forget_host_keys(); });
    add_row("About NetShares", "Open", []() { return std::string("Version, license, source code"); },
            [this]() { view_model().show_about(); });

    refresh();
    select(0);
}

void SettingsScreen::add_row(std::string name,
                             std::string hint,
                             std::function<std::string()> value,
                             std::function<void()> change) {
    const auto colors = view::palette(view_model().is_dark_mode());

    Row row;
    row.name = std::move(name);
    row.hint = std::move(hint);
    row.value = std::move(value);
    row.change = std::move(change);

    row.box = lv_obj_create(list_);
    lv_obj_remove_style_all(row.box);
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
    lv_obj_scroll_to_view(rows_[selected_].box, LV_ANIM_ON);
    key_bar().set_hints({{"Enter", rows_[selected_].hint}, {"Esc", "Back"}});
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

void SettingsScreen::change_upload_dir() {
    ask_text("Upload picker folder (empty = ~)", false,
             [this](const std::string& text) {
                 if (const auto error = view_model().set_upload_dir(text); !error.empty()) {
                     inform(error, text);
                     return;
                 }
                 refresh();
                 toast().show("Uploads start in " + home_path(view_model().upload_dir()),
                              view::widgets::ToastTone::Success, 3000);
             },
             home_path(view_model().upload_dir()));
}

void SettingsScreen::choose_existing_files() {
    const auto current = view_model().existing_files();
    const auto item = [this, current](const char* icon, const char* label, model::ExistingFiles choice) {
        view::widgets::MenuItem menu_item;
        menu_item.icon = icon;
        menu_item.label = label;
        menu_item.state = choice == current ? "current" : "";
        menu_item.action = [this, choice]() {
            if (const auto error = view_model().set_existing_files(choice); !error.empty()) {
                toast().show(error, view::widgets::ToastTone::Error, 3200);
            }
            refresh();
        };
        return menu_item;
    };
    show_menu("When a file already exists",
              {
                  item(view::ICON_INFO, "Ask each time", model::ExistingFiles::Ask),
                  item(view::ICON_COPY, "Keep both", model::ExistingFiles::KeepBoth),
                  item(view::ICON_REFRESH, "Replace", model::ExistingFiles::Replace),
                  item(view::ICON_SKIP, "Skip", model::ExistingFiles::Skip),
              });
}

void SettingsScreen::confirm_forget_passwords() {
    const std::size_t count = view_model().saved_password_count();
    if (count == 0) {
        toast().show("No saved passwords");
        return;
    }
    confirm("Forget saved passwords? They'll be asked for on connect.", count_text(count, "server", "servers"),
            "Forget", true, [this]() {
                if (const auto error = view_model().forget_saved_passwords(); !error.empty()) {
                    toast().show("Forgotten, but couldn't save: " + error, view::widgets::ToastTone::Warning, 4000);
                } else {
                    toast().show("Saved passwords forgotten", view::widgets::ToastTone::Success);
                }
                refresh();
            });
}

void SettingsScreen::confirm_forget_host_keys() {
    const std::size_t count = view_model().saved_host_key_count();
    if (count == 0) {
        toast().show("No saved server keys");
        return;
    }
    confirm("Forget all saved server keys and certificates? Each server asks again.",
            std::to_string(count) + " saved", "Forget",
            true, [this]() {
                if (const auto error = view_model().forget_all_host_keys(); !error.empty()) {
                    toast().show(error, view::widgets::ToastTone::Error, 3200);
                } else {
                    toast().show("Server keys forgotten", view::widgets::ToastTone::Success);
                }
                refresh();
            });
}

view::widgets::HelpContent SettingsScreen::help() const {
    return {"Settings",
            {
                {"F / X", "Move up / down"},
                {"Enter", "Change it (or forget, open)"},
                {"Esc", "Back to servers"},
                {"~ in a path", "Your home folder"},
                {"Empty folder", "Back to the default"},
                {"Server keys", "~/.ssh/known_hosts is kept"},
            }};
}

} // namespace screen
