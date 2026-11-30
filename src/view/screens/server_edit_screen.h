/*
 * SPDX-License-Identifier: MIT
 *
 * Add or edit a server: SMB, SFTP or WebDAV (the Type row). SFTP servers
 * have a Folder instead of a Share, no guest access or domain, a Key file
 * row (log in with a private key from ~/.ssh instead of a password) and a
 * Server key row that shows whether the host key is saved and can forget it.
 * WebDAV servers have a Path, an HTTPS tick box and a Certificate row (a
 * trusted self-signed certificate; Space forgets it). A WebDAV URL can be
 * pasted into Host.
 */

#pragma once

#include "base_screen.h"

#include <array>
#include <cstddef>
#include <string>

namespace screen {

class ServerEditScreen : public BaseScreen {
public:
    explicit ServerEditScreen(ScreenContext context);

    view::widgets::HelpContent help() const override;

protected:
    void build_content(lv_obj_t* content) override;
    bool handle_key(uint32_t key, platform::KeyPhase phase) override;

private:
    // Order on screen. Type comes first: it changes the rows below it. Guest
    // comes before the login fields it switches off.
    enum Field : std::size_t {
        Type,
        Name,
        Host,
        Https,
        Share,
        Guest,
        Username,
        KeyFile,
        Password,
        RememberPassword,
        Domain,
        HostKey,
        FieldCount,
    };

    struct FieldWidgets {
        lv_obj_t* row{nullptr};
        lv_obj_t* label{nullptr};  // field name, or the tickbox text
        lv_obj_t* input{nullptr};  // textarea, or the tickbox icon
        bool checkbox{false};  // not a text field: tickbox, Type or Key row
        bool checked{false};
    };

    void build_text_field(lv_obj_t* form, Field field, const char* label, const char* placeholder,
                          const std::string& value, bool password);
    void build_checkbox(lv_obj_t* form, Field field, const char* text, bool checked);
    void build_type_row(lv_obj_t* form);
    void build_key_row(lv_obj_t* form);
    void build_key_file_row(lv_obj_t* form);
    void choose_key_file();
    void set_key_file(const std::string& path);
    void type_key_path();
    void set_checked(Field field, bool checked);
    void set_type(model::ServerType type);
    bool field_visible(std::size_t field) const;
    void confirm_forget_key();
    model::ServerConfig server_from_fields() const;
    bool field_enabled(std::size_t field) const;
    void refresh_enabled();
    void move_focus(int direction);
    void focus(std::size_t field);
    void save();
    bool edit_text(lv_obj_t* textarea, uint32_t key);

    std::array<FieldWidgets, FieldCount> fields_{};
    std::size_t focused_{Host};
    model::ServerType type_{model::ServerType::Smb};
    bool sftp() const { return type_ == model::ServerType::Sftp; }
    bool webdav() const { return type_ == model::ServerType::WebDav; }
    bool key_saved_{false};       // a saved host key (SFTP) or certificate (WebDAV) for this host:port
    std::string key_file_;         // SFTP login key (absolute path), empty = password
    std::array<lv_obj_t*, 3> type_labels_{};  // the Type row's choices: SMB, SFTP, WebDAV
};

} // namespace screen
