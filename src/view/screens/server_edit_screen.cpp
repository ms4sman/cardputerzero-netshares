/*
 * SPDX-License-Identifier: MIT
 */

#include "server_edit_screen.h"

#include "asset_manager.h"
#include "settings.h"
#include "ssh_keys.h"
#include "system_sounds.h"
#include "theme.h"
#include "toast.h"
#include "ui_const.h"

#include <string>
#include <vector>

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

lv_obj_t* make_row(lv_obj_t* form) {
    auto* row = lv_obj_create(form);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, view::kScreenWidth, kRowHeight);
    lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);
    return row;
}

} // namespace

ServerEditScreen::ServerEditScreen(ScreenContext context) : BaseScreen(context) {}

void ServerEditScreen::build_content(lv_obj_t* content) {
    const bool adding = view_model().is_adding_server();
    view_model().set_title(adding ? "Add server" : "Edit server");
    const model::ServerConfig server = view_model().server_being_edited();

    auto* form = lv_obj_create(content);
    lv_obj_remove_style_all(form);
    lv_obj_set_size(form, view::kScreenWidth, view::kContentHeight);
    lv_obj_set_flex_flow(form, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_ver(form, 4, 0);
    lv_obj_set_style_pad_row(form, 3, 0);
    lv_obj_set_scroll_dir(form, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(form, LV_SCROLLBAR_MODE_OFF);

    build_type_row(form);
    build_text_field(form, Name, "Name", "optional", server.name, false);
    build_text_field(form, Host, "Host", "name or IP, e.g. tower", server.host, false);
    build_checkbox(form, Https, "HTTPS (encrypted)", server.tls);
    build_text_field(form, Share, "Share", "optional: list all shares", server.share, false);
    build_checkbox(form, Guest, "Guest access (no login)", server.guest);
    build_text_field(form, Username, "User", "", server.username, false);
    key_file_ = server.key_file;
    build_key_file_row(form);
    build_text_field(form, Password, "Password", "", server.password, true);
    build_checkbox(form, RememberPassword, "Remember password", server.remember_password);
    build_text_field(form, Domain, "Domain", "optional", server.domain, false);
    build_key_row(form);

    key_bar().set_hints({{"Tab", "Next"}, {"Enter", "Save"}, {"Esc", "Cancel"}});

    set_type(server.type);
    focus(adding ? Host : Name);
}

void ServerEditScreen::build_text_field(lv_obj_t* form,
                                        Field field,
                                        const char* label_text,
                                        const char* placeholder,
                                        const std::string& value,
                                        bool password) {
    const auto colors = view::palette(view_model().is_dark_mode());
    auto* row = make_row(form);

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
    // Keys are fed in by handle_key(), not through LVGL focus groups. Take it
    // out of the default group too (the desktop simulator has one): the
    // group would otherwise move its own focus, and scroll, as rows change.
    lv_obj_remove_flag(input, LV_OBJ_FLAG_CLICK_FOCUSABLE);
    lv_group_remove_obj(input);

    fields_[field] = {row, label, input, false, false};
}

void ServerEditScreen::build_checkbox(lv_obj_t* form, Field field, const char* text, bool checked) {
    auto* row = make_row(form);

    auto* box = lv_label_create(row);
    lv_obj_set_style_text_font(box, assets().load_icon_font(16), 0);
    lv_obj_align(box, LV_ALIGN_LEFT_MID, kInputX, 0);

    auto* label = lv_label_create(row);
    lv_label_set_text(label, text);
    lv_obj_set_style_text_font(label, assets().load_standard_font(13), 0);
    lv_obj_align(label, LV_ALIGN_LEFT_MID, kInputX + 22, 0);

    fields_[field] = {row, label, box, true, false};
    set_checked(field, checked);
}

// "Type   SMB   SFTP   WebDAV": the chosen one in the accent colour.
void ServerEditScreen::build_type_row(lv_obj_t* form) {
    const auto colors = view::palette(view_model().is_dark_mode());
    auto* row = make_row(form);

    auto* label = lv_label_create(row);
    lv_label_set_text(label, "Type");
    lv_obj_set_style_text_font(label, assets().load_standard_font(12), 0);
    lv_obj_set_style_text_color(label, colors.text_disabled, 0);
    lv_obj_align(label, LV_ALIGN_LEFT_MID, kLabelX, 0);

    const auto* font = assets().load_standard_font(13, app::StandardFontWeight::Bold);
    const char* names[] = {"SMB", "SFTP", "WebDAV"};
    const int32_t offsets[] = {6, 56, 110};
    for (std::size_t i = 0; i < type_labels_.size(); ++i) {
        type_labels_[i] = lv_label_create(row);
        lv_label_set_text(type_labels_[i], names[i]);
        lv_obj_set_style_text_font(type_labels_[i], font, 0);
        lv_obj_align(type_labels_[i], LV_ALIGN_LEFT_MID, kInputX + offsets[i], 0);
    }

    fields_[Type] = {row, label, type_labels_[0], true, false};
}

// "Key file   ~/.ssh/id_ed25519" (SFTP only). Space opens the picker.
void ServerEditScreen::build_key_file_row(lv_obj_t* form) {
    const auto colors = view::palette(view_model().is_dark_mode());
    auto* row = make_row(form);

    auto* label = lv_label_create(row);
    lv_label_set_text(label, "Key file");
    lv_obj_set_style_text_font(label, assets().load_standard_font(12), 0);
    lv_obj_set_style_text_color(label, colors.text_disabled, 0);
    lv_obj_align(label, LV_ALIGN_LEFT_MID, kLabelX, 0);

    auto* value = lv_label_create(row);
    lv_obj_set_style_text_font(value, assets().load_standard_font(13), 0);
    lv_obj_set_width(value, kInputWidth - 6);
    lv_label_set_long_mode(value, LV_LABEL_LONG_DOT);
    lv_obj_align(value, LV_ALIGN_LEFT_MID, kInputX + 6, 0);

    fields_[KeyFile] = {row, label, value, true, false};
}

// "Server key   Saved · Space: forget" (SFTP), "Certificate ..." (WebDAV).
void ServerEditScreen::build_key_row(lv_obj_t* form) {
    const auto colors = view::palette(view_model().is_dark_mode());
    auto* row = make_row(form);

    auto* label = lv_label_create(row);
    lv_label_set_text(label, "Server key");
    lv_obj_set_style_text_font(label, assets().load_standard_font(12), 0);
    lv_obj_set_style_text_color(label, colors.text_disabled, 0);
    lv_obj_align(label, LV_ALIGN_LEFT_MID, kLabelX, 0);

    auto* status = lv_label_create(row);
    lv_obj_set_style_text_font(status, assets().load_standard_font(13), 0);
    lv_obj_align(status, LV_ALIGN_LEFT_MID, kInputX + 6, 0);

    fields_[HostKey] = {row, label, status, true, false};
}

// Switches the form between SMB, SFTP and WebDAV: the Type row's highlight,
// the Share/Folder/Path label, which rows show, and the saved-key status.
void ServerEditScreen::set_type(model::ServerType type) {
    type_ = type;
    const auto colors = view::palette(view_model().is_dark_mode());
    for (std::size_t i = 0; i < type_labels_.size(); ++i) {
        const bool chosen = static_cast<std::size_t>(type) == i;
        lv_obj_set_style_text_color(type_labels_[i], chosen ? colors.primary : colors.text_disabled, 0);
    }
    lv_label_set_text(fields_[Share].label, sftp() ? "Folder" : webdav() ? "Path" : "Share");
    lv_textarea_set_placeholder_text(fields_[Share].input, sftp()     ? "optional: your home folder"
                                                           : webdav() ? "e.g. remote.php/dav/files/me"
                                                                      : "optional: list all shares");
    lv_textarea_set_placeholder_text(fields_[Host].input,
                                     webdav() ? "name, or paste the WebDAV URL" : "name or IP, e.g. tower");
    lv_label_set_text(fields_[HostKey].label, webdav() ? "Certificate" : "Server key");
    refresh_enabled();
}

// The server as the form describes it now (for saving, and for the Key row,
// which follows the host as it's typed).
model::ServerConfig ServerEditScreen::server_from_fields() const {
    model::ServerConfig server;
    server.type = type_;
    server.tls = fields_[Https].checked;
    server.name = text_of(fields_[Name].input);
    server.host = text_of(fields_[Host].input);
    server.share = text_of(fields_[Share].input);
    server.guest = fields_[Guest].checked;
    server.username = text_of(fields_[Username].input);
    server.password = text_of(fields_[Password].input);
    server.remember_password = fields_[RememberPassword].checked;
    server.domain = text_of(fields_[Domain].input);
    server.key_file = sftp() ? key_file_ : std::string{};
    return server;
}

// The picker: "No key", the private keys in ~/.ssh, and "Type a path...".
void ServerEditScreen::choose_key_file() {
    std::vector<view::widgets::MenuItem> items;
    items.push_back({view::ICON_CANCEL, "No key (password)", key_file_.empty() ? "current" : "",
                     [this]() { set_key_file({}); }});
    const auto keys = model::find_private_keys(model::user_ssh_dir());
    for (const auto& path : keys) {
        const bool passphrase = model::inspect_key_file(path) == model::KeyFileKind::Encrypted;
        items.push_back({view::ICON_LOCK, model::key_file_name(path),
                         path == key_file_ ? "current" : passphrase ? "passphrase" : "",
                         [this, path]() { set_key_file(path); }});
    }
    items.push_back({view::ICON_EDIT, "Type a path...", "", [this]() { type_key_path(); }});
    show_menu(keys.empty() ? "Login key (none in ~/.ssh)" : "Login key", std::move(items));
}

void ServerEditScreen::type_key_path() {
    const std::string home = model::home_dir();
    const std::string initial = key_file_.empty() ? "~/.ssh/" : model::display_path(key_file_, home);
    ask_text("Path to the private key", false, [this, home](const std::string& input) {
        const std::string path = model::expand_home(input, home);
        if (path.empty()) {
            set_key_file({});
            return;
        }
        if (path.front() != '/') {
            toast().show("Use a full path, like ~/.ssh/id_ed25519", view::widgets::ToastTone::Error, 3200);
            return;
        }
        switch (model::inspect_key_file(path)) {
            case model::KeyFileKind::Missing:
                toast().show("No readable file there", view::widgets::ToastTone::Error, 3200);
                return;
            case model::KeyFileKind::NotAKey:
                toast().show("That isn't a private key file", view::widgets::ToastTone::Error, 3200);
                return;
            default:
                set_key_file(path);
        }
    }, initial);
}

void ServerEditScreen::set_key_file(const std::string& path) {
    key_file_ = path;
    refresh_enabled();
}

void ServerEditScreen::confirm_forget_key() {
    const model::ServerConfig server = server_from_fields();
    const bool certificate = webdav();
    confirm(certificate ? "Forget the trusted certificate? The next connection asks again."
                        : "Forget the saved key? The next connection asks again.",
            server.host, "Forget", true, [this, server, certificate]() {
                if (const auto error = view_model().forget_host_key(server); !error.empty()) {
                    toast().show(error, view::widgets::ToastTone::Error, 3200);
                } else {
                    toast().show(certificate ? "Certificate forgotten" : "Saved key forgotten",
                                 view::widgets::ToastTone::Success);
                }
                refresh_enabled();
                move_focus(-1);  // the Key row is now disabled
            });
}

void ServerEditScreen::set_checked(Field field, bool checked) {
    auto& widgets = fields_[field];
    widgets.checked = checked;
    const auto colors = view::palette(view_model().is_dark_mode());
    lv_label_set_text(widgets.input, checked ? view::ICON_CHECKBOX_ON : view::ICON_CHECKBOX_OFF);
    lv_obj_set_style_text_color(widgets.input, checked ? colors.primary : colors.text_disabled, 0);
}

// Rows that belong to the other protocol are hidden, not just dimmed.
bool ServerEditScreen::field_visible(std::size_t field) const {
    switch (field) {
        case Guest:
        case Domain:
            return type_ == model::ServerType::Smb;
        case KeyFile:
            return sftp();
        case Https:
            return webdav();
        case HostKey:
            // WebDAV over plain HTTP has no certificate.
            return sftp() || (webdav() && fields_[Https].checked);
        default:
            return true;
    }
}

bool ServerEditScreen::field_enabled(std::size_t field) const {
    if (!field_visible(field)) {
        return false;
    }
    const bool guest = type_ == model::ServerType::Smb && fields_[Guest].checked;
    switch (field) {
        case Username:
        case RememberPassword:
        case Domain:
            return !guest;
        case Password:
            return !guest && fields_[RememberPassword].checked;
        case HostKey:
            return key_saved_;
        default:
            return true;
    }
}

void ServerEditScreen::refresh_enabled() {
    if (sftp() || webdav()) {
        key_saved_ = view_model().has_saved_host_key(server_from_fields());
        const char* none = webdav() ? "None (only kept for self-signed)" : "Not saved yet";
        lv_label_set_text(fields_[HostKey].input, key_saved_ ? "Saved  \xC2\xB7  Space: forget" : none);
    }
    if (sftp()) {
        const std::string key_text =
            key_file_.empty() ? "None  \xC2\xB7  Space: choose" : model::display_path(key_file_, model::home_dir());
        lv_label_set_text(fields_[KeyFile].input, key_text.c_str());
    }
    // With a key, the password field holds the key's passphrase.
    const bool key = sftp() && !key_file_.empty();
    lv_label_set_text(fields_[Password].label, key ? "Passphrase" : "Password");
    lv_textarea_set_placeholder_text(fields_[Password].input, key ? "if the key has one" : "");
    lv_label_set_text(fields_[RememberPassword].label, key ? "Remember passphrase" : "Remember password");
    for (std::size_t i = 0; i < fields_.size(); ++i) {
        if (field_visible(i)) {
            lv_obj_remove_flag(fields_[i].row, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(fields_[i].row, LV_OBJ_FLAG_HIDDEN);
        }
        lv_obj_set_style_opa(fields_[i].row, field_enabled(i) ? LV_OPA_COVER : LV_OPA_40, 0);
    }
}

void ServerEditScreen::focus(std::size_t field) {
    focused_ = field;
    const auto colors = view::palette(view_model().is_dark_mode());
    for (std::size_t i = 0; i < fields_.size(); ++i) {
        auto& widgets = fields_[i];
        const bool active = i == field;
        if (widgets.checkbox) {
            lv_obj_set_style_text_color(widgets.label, active ? colors.primary : colors.text, 0);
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
            if (next != focused_) {
                platform::play_sound(platform::Sound::Move);
            }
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

    auto& widgets = fields_[focused_];
    if (focused_ == Type) {
        // Space or Right: the next type; Left: the previous one (Z/C too:
        // this row isn't text entry).
        if (phase == platform::KeyPhase::Press &&
            (key == ' ' || platform::is_left(key, false) || platform::is_right(key, false))) {
            const int count = static_cast<int>(type_labels_.size());
            const int step = platform::is_left(key, false) ? count - 1 : 1;
            set_type(static_cast<model::ServerType>((static_cast<int>(type_) + step) % count));
            platform::play_sound(platform::Sound::Select);
            return true;
        }
        return false;
    }
    if (focused_ == KeyFile) {
        if (key == ' ' && phase == platform::KeyPhase::Press) {
            platform::play_sound(platform::Sound::Select);
            choose_key_file();
            return true;
        }
        return false;
    }
    if (focused_ == HostKey) {
        if (key == ' ' && phase == platform::KeyPhase::Press) {
            platform::play_sound(platform::Sound::Select);
            confirm_forget_key();
            return true;
        }
        return false;
    }
    if (widgets.checkbox) {
        if (key == ' ' && phase == platform::KeyPhase::Press) {
            platform::play_sound(platform::Sound::Select);
            set_checked(static_cast<Field>(focused_), !widgets.checked);
            refresh_enabled();
            if (focused_ == Https && !widgets.checked) {
                toast().show("Without HTTPS, the password is sent unencrypted",
                             view::widgets::ToastTone::Warning, 3500);
            }
            return true;
        }
        return false;
    }
    const bool edited = edit_text(widgets.input, key);
    if (edited && focused_ == Host && (sftp() || webdav())) {
        refresh_enabled();  // the Server key / Certificate row follows the host being typed
    }
    return edited;
}

void ServerEditScreen::save() {
    const model::ServerConfig server = server_from_fields();
    // Plain HTTP: the tick box, unless a pasted URL says otherwise.
    const bool plain_http = server.is_webdav() && (server.host.rfind("http://", 0) == 0 ||
                                                   (server.host.rfind("https://", 0) != 0 && !server.tls));
    const std::string error = view_model().save_server(server);
    if (!error.empty()) {
        toast().show(error, view::widgets::ToastTone::Error, 3200);
        return;
    }
    if (const auto storage_error = view_model().take_storage_error(); !storage_error.empty()) {
        toast().show("Saved for now, but couldn't write to disk: " + storage_error,
                     view::widgets::ToastTone::Warning, 4000);
        return;
    }
    if (plain_http) {
        toast().show("Saved. Without HTTPS the password is sent unencrypted", view::widgets::ToastTone::Warning,
                     4000);
        return;
    }
    toast().show("Server saved", view::widgets::ToastTone::Success);
}

view::widgets::HelpContent ServerEditScreen::help() const {
    return {"Server details",
            {
                {"Tab / Down", "Next field (Up: back)"},
                {"Type", "Edit the field"},
                {"Space", "Tick; next type; forget key"},
                {"Enter / Esc", "Save / cancel"},
                {"Host", "Add :port; WebDAV: or a URL"},
                {"Remember", "Off: asked on connect"},
                {"Key file", "Space: pick from ~/.ssh"},
            }};
}

} // namespace screen
