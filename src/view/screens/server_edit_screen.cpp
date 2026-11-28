/*
 * SPDX-License-Identifier: MIT
 */

#include "server_edit_screen.h"

#include "asset_manager.h"
#include "theme.h"
#include "toast.h"
#include "ui_const.h"

#include <string>

namespace screen {
namespace {

constexpr int32_t kRowHeight   = 21;
constexpr int32_t kLabelX      = 8;
constexpr int32_t kLabelWidth  = 70;
constexpr int32_t kInputX      = kLabelX + kLabelWidth;
constexpr int32_t kInputWidth  = view::kScreenWidth - kInputX - 12;
constexpr uint32_t kMaxFieldLength = 128;

std::string text_of(lv_obj_t* textarea) {
    const char* text = textarea ? lv_textarea_get_text(textarea) : nullptr;
    return text ? text : "";
}

} // namespace

ServerEditScreen::ServerEditScreen(ScreenContext context) : BaseScreen(context) {}

void ServerEditScreen::build_content(lv_obj_t* content) {
    const bool adding = view_model().is_adding_server();
    view_model().set_title(adding ? "Add server" : "Edit server");
    const model::ServerConfig server = view_model().server_being_edited();
    guest_ = server.guest;

    auto* form = lv_obj_create(content);
    lv_obj_remove_style_all(form);
    lv_obj_set_size(form, view::kScreenWidth, view::kContentHeight);
    lv_obj_set_flex_flow(form, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_ver(form, 4, 0);
    lv_obj_set_style_pad_row(form, 3, 0);
    lv_obj_set_scroll_dir(form, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(form, LV_SCROLLBAR_MODE_OFF);

    build_text_field(form, Name, "Name", "optional", server.name, false);
    build_text_field(form, Host, "Host", "name or IP, e.g. tower", server.host, false);
    build_text_field(form, Share, "Share", "optional: list all shares", server.share, false);
    build_text_field(form, Username, "User", "", server.username, false);
    build_text_field(form, Password, "Password", "", server.password, true);
    build_text_field(form, Domain, "Domain", "optional", server.domain, false);
    build_guest_field(form);

    key_bar().set_hints({{"Tab", "Next"}, {"Enter", "Save"}, {"Esc", "Cancel"}});

    set_guest(guest_);
    focus(adding ? Host : Name);
}

void ServerEditScreen::build_text_field(lv_obj_t* form,
                                        Field field,
                                        const char* label_text,
                                        const char* placeholder,
                                        const std::string& value,
                                        bool password) {
    const auto colors = view::palette(view_model().is_dark_mode());

    auto* row = lv_obj_create(form);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, view::kScreenWidth, kRowHeight);
    lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);

    auto* label = lv_label_create(row);
    lv_label_set_text(label, label_text);
    lv_obj_set_style_text_font(label, assets().load_standard_font(12), 0);
    lv_obj_set_style_text_color(label, colors.text_disabled, 0);
    lv_obj_align(label, LV_ALIGN_LEFT_MID, kLabelX, 0);

    auto* input = lv_textarea_create(row);
    lv_textarea_set_one_line(input, true);
    lv_textarea_set_max_length(input, kMaxFieldLength);
    lv_textarea_set_password_mode(input, password);
    lv_textarea_set_placeholder_text(input, placeholder);
    lv_textarea_set_text(input, value.c_str());
    lv_obj_set_size(input, kInputWidth, kRowHeight);
    lv_obj_set_pos(input, kInputX, 0);
    lv_obj_set_style_text_font(input, assets().load_standard_font(13), 0);
    lv_obj_set_style_text_color(input, colors.text, 0);
    lv_obj_set_style_bg_color(input, colors.bar, 0);
    lv_obj_set_style_bg_opa(input, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(input, 1, 0);
    lv_obj_set_style_border_color(input, colors.bar, 0);
    lv_obj_set_style_border_color(input, colors.primary, LV_STATE_FOCUSED);
    lv_obj_set_style_radius(input, 4, 0);
    lv_obj_set_style_pad_hor(input, 6, 0);
    lv_obj_set_style_pad_ver(input, 2, 0);
    lv_obj_set_style_text_color(input, colors.text_disabled, LV_PART_TEXTAREA_PLACEHOLDER);
    lv_obj_set_scrollbar_mode(input, LV_SCROLLBAR_MODE_OFF);
    // Keys are fed in by handle_key(), not through LVGL focus groups.
    lv_obj_remove_flag(input, LV_OBJ_FLAG_CLICK_FOCUSABLE);

    fields_[field] = {row, label, input};
}

void ServerEditScreen::build_guest_field(lv_obj_t* form) {
    const auto colors = view::palette(view_model().is_dark_mode());

    auto* row = lv_obj_create(form);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, view::kScreenWidth, kRowHeight);
    lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);

    auto* box = lv_label_create(row);
    lv_obj_set_style_text_font(box, assets().load_icon_font(16), 0);
    lv_obj_align(box, LV_ALIGN_LEFT_MID, kInputX, 0);

    guest_text_ = lv_label_create(row);
    lv_label_set_text(guest_text_, "Guest access (no login)");
    lv_obj_set_style_text_font(guest_text_, assets().load_standard_font(13), 0);
    lv_obj_set_style_text_color(guest_text_, colors.text, 0);
    lv_obj_align(guest_text_, LV_ALIGN_LEFT_MID, kInputX + 22, 0);

    fields_[Guest] = {row, nullptr, box};
}

bool ServerEditScreen::field_enabled(std::size_t field) const {
    if (guest_ && (field == Username || field == Password || field == Domain)) {
        return false;
    }
    return true;
}

void ServerEditScreen::set_guest(bool guest) {
    guest_ = guest;
    const auto colors = view::palette(view_model().is_dark_mode());
    lv_label_set_text(fields_[Guest].input, guest ? view::ICON_CHECKBOX_ON : view::ICON_CHECKBOX_OFF);
    lv_obj_set_style_text_color(fields_[Guest].input, guest ? colors.primary : colors.text_disabled, 0);
    for (const auto field : {Username, Password, Domain}) {
        lv_obj_set_style_opa(fields_[field].row, guest ? LV_OPA_40 : LV_OPA_COVER, 0);
    }
}

void ServerEditScreen::focus(std::size_t field) {
    focused_ = field;
    const auto colors = view::palette(view_model().is_dark_mode());
    for (std::size_t i = 0; i < fields_.size(); ++i) {
        auto& widgets = fields_[i];
        const bool active = i == field;
        if (i == Guest) {
            lv_obj_set_style_text_color(guest_text_, active ? colors.primary : colors.text, 0);
            continue;
        }
        // The textarea shows its blinking cursor only in the focused state.
        if (active) {
            lv_obj_add_state(widgets.input, LV_STATE_FOCUSED);
            lv_textarea_set_cursor_pos(widgets.input, LV_TEXTAREA_CURSOR_LAST);
        } else {
            lv_obj_remove_state(widgets.input, LV_STATE_FOCUSED);
        }
        lv_obj_set_style_text_color(widgets.label, active ? colors.text : colors.text_disabled, 0);
    }
    lv_obj_scroll_to_view(fields_[field].row, LV_ANIM_ON);
}

void ServerEditScreen::move_focus(int direction) {
    std::size_t next = focused_;
    for (std::size_t step = 0; step < FieldCount; ++step) {
        next = (next + FieldCount + static_cast<std::size_t>(direction)) % FieldCount;
        if (field_enabled(next)) {
            focus(next);
            return;
        }
    }
}

bool ServerEditScreen::edit_text(lv_obj_t* textarea, uint32_t key) {
    switch (key) {
        case LV_KEY_BACKSPACE:
            lv_textarea_delete_char(textarea);
            return true;
        case LV_KEY_DEL:
            lv_textarea_delete_char_forward(textarea);
            return true;
        case LV_KEY_LEFT:
            lv_textarea_cursor_left(textarea);
            return true;
        case LV_KEY_RIGHT:
            lv_textarea_cursor_right(textarea);
            return true;
        case LV_KEY_HOME:
            lv_textarea_set_cursor_pos(textarea, 0);
            return true;
        case LV_KEY_END:
            lv_textarea_set_cursor_pos(textarea, LV_TEXTAREA_CURSOR_LAST);
            return true;
        default:
            if (platform::is_printable(key)) {
                lv_textarea_add_char(textarea, key);
                return true;
            }
            return false;
    }
}

bool ServerEditScreen::handle_key(uint32_t key, platform::KeyPhase phase) {
    if (phase == platform::KeyPhase::LongPress) {
        return false;
    }

    switch (key) {
        case LV_KEY_ESC:
            if (phase == platform::KeyPhase::Press) {
                view_model().show_servers();
            }
            return true;
        case LV_KEY_ENTER:
            if (phase == platform::KeyPhase::Press) {
                save();
            }
            return true;
        case platform::kKeyTab:
        case LV_KEY_DOWN:
            move_focus(1);
            return true;
        case platform::kKeyShiftTab:
        case LV_KEY_UP:
            move_focus(-1);
            return true;
        default:
            break;
    }

    if (focused_ == Guest) {
        if (key == ' ' && phase == platform::KeyPhase::Press) {
            set_guest(!guest_);
            return true;
        }
        return false;
    }
    return edit_text(fields_[focused_].input, key);
}

void ServerEditScreen::save() {
    model::ServerConfig server;
    server.name = text_of(fields_[Name].input);
    server.host = text_of(fields_[Host].input);
    server.share = text_of(fields_[Share].input);
    server.username = text_of(fields_[Username].input);
    server.password = text_of(fields_[Password].input);
    server.domain = text_of(fields_[Domain].input);
    server.guest = guest_;

    const std::string error = view_model().save_server(server);
    if (!error.empty()) {
        toast().show(error, view::widgets::ToastTone::Error, 3200);
        return;
    }
    toast().show("Server saved", view::widgets::ToastTone::Success);
}

view::widgets::HelpContent ServerEditScreen::help() const {
    return {"Server details",
            {
                {"Tab / Up / Down", "Next / previous field"},
                {"Type", "Edit the field"},
                {"Space", "Toggle guest access"},
                {"Enter", "Save"},
                {"Esc", "Cancel"},
                {"Host", "Add :port for a non-standard port"},
            }};
}

} // namespace screen
