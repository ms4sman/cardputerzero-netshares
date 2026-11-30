/*
 * SPDX-License-Identifier: MIT
 *
 * UI-facing state and actions. Screens read state through here and call the
 * actions; LVGL subjects notify bound widgets when something changes.
 */

#pragma once

#include "base_model.h"
#include "subjects.h"

#include "lvgl.h"

#include <cstddef>
#include <string>
#include <vector>

namespace viewmodel {

class BaseViewModel {
public:
    BaseViewModel();
    ~BaseViewModel();

    BaseViewModel(const BaseViewModel&) = delete;
    BaseViewModel& operator=(const BaseViewModel&) = delete;

    // Subjects
    lv_subject_t* title_subject();
    lv_subject_t* dark_mode_subject();
    lv_subject_t* current_page_subject();
    lv_subject_t* servers_revision_subject();  // bumps whenever the server list changes
    lv_subject_t* quit_requested_subject();

    // Title bar
    void set_title(const char* title);

    // Theme
    bool is_dark_mode() const;
    void set_dark_mode(bool enabled);

    // Navigation
    model::AppPage current_page() const;
    void show_servers();
    void show_settings();
    void request_quit();

    // Servers
    // Loads the saved list from `path`; later changes are saved there too.
    // Returns an empty string, or a message if the file couldn't be read.
    std::string load_servers(const std::string& path);
    // The last save error since this was called, or empty. Saving happens
    // after every change; a failure keeps the change for this session only.
    std::string take_storage_error();
    const std::vector<model::ServerConfig>& servers() const;
    std::size_t selected_server() const;
    void select_server(std::size_t index);
    void begin_add_server();
    void begin_edit_server(std::size_t index);
    bool is_adding_server() const;
    model::ServerConfig server_being_edited() const;
    // Validates and saves the server being edited. Returns an empty string on
    // success (and returns to the server list), or a message to show. A
    // WebDAV URL pasted into Host is split into host, HTTPS and path.
    std::string save_server(const model::ServerConfig& server);
    void delete_server(std::size_t index);

    // Connecting. `password` replaces the saved one (for servers that don't
    // remember theirs, and SFTP keys whose passphrase isn't saved); empty
    // keeps the saved one.
    bool needs_password(std::size_t index) const;
    void begin_connect(std::size_t index, const std::string& password = {});
    const model::ServerConfig& active_server() const;

    // Browsing
    void open_share(const std::string& share);
    void back_to_shares();

    // SFTP host keys and WebDAV certificates
    // Trust this key or certificate for the active server's next connection
    // (the backend then saves it: known_hosts, trusted_certs).
    void accept_host_key(const std::string& fingerprint);
    // Whether NetShares has a key (SFTP) or trusted certificate (WebDAV) for
    // this server.
    bool has_saved_host_key(const model::ServerConfig& server) const;
    // Removes this server's saved key or certificate. Returns an empty
    // string, or a message.
    std::string forget_host_key(const model::ServerConfig& server);
    const std::string& active_share() const;
    // The browser's sort order and hidden files, remembered between runs.
    model::SortOrder sort_order() const;
    void set_sort_order(model::SortOrder order);
    bool show_hidden() const;
    void set_show_hidden(bool show);

    // Settings
    // Loads saved settings from `path`; later changes are saved there too.
    // Returns an empty string, or a message if the file couldn't be read.
    std::string load_settings(const std::string& path);
    // Absolute path downloads are saved to.
    std::string download_dir() const;
    // Sets the folder from what the user typed ("~/Music"); empty means the
    // default. Returns an empty string on success, or a message to show
    // (nothing changes then).
    std::string set_download_dir(const std::string& input);
    // Back to ~/Downloads/NetShares. Returns an empty string, or a save error.
    std::string reset_download_dir();
    // Where the upload picker opens (absolute); the home folder by default.
    std::string upload_dir() const;
    // Like set_download_dir(): empty means the home folder.
    std::string set_upload_dir(const std::string& input);
    // What transfers do with files that already exist.
    model::ExistingFiles existing_files() const;
    std::string set_existing_files(model::ExistingFiles choice);
    // Servers with a saved password or passphrase, and forgetting them all
    // (those servers then ask on connect). Returns an empty string, or a
    // save error.
    std::size_t saved_password_count() const;
    std::string forget_saved_passwords();
    // SFTP server keys in NetShares' known_hosts and trusted WebDAV
    // certificates, and forgetting them all (the user's ~/.ssh/known_hosts
    // is untouched).
    std::size_t saved_host_key_count() const;
    std::string forget_all_host_keys();
    void show_about();

private:
    std::string save_settings(model::Settings settings);
    void remember_quietly(model::Settings settings);
    static model::ServerConfig with_pasted_url(model::ServerConfig server);
    void set_page(model::AppPage page);
    void servers_changed();

    model::BaseModel model_;
    std::string store_path_;
    std::string settings_path_;
    std::string storage_error_;
    static constexpr std::size_t kTitleCapacity = 256;  // bytes, including the terminator
    reactive::StringSubject<kTitleCapacity> title_subject_;
    reactive::BoolSubject dark_mode_subject_;
    reactive::IntSubject current_page_subject_;
    reactive::IntSubject servers_revision_subject_;
    reactive::BoolSubject quit_requested_subject_;
};

} // namespace viewmodel
