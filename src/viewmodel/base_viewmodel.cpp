/*
 * SPDX-License-Identifier: MIT
 */

#include "base_viewmodel.h"

#include "server_store.h"
#include "known_hosts.h"
#include "settings.h"
#include "ssh_keys.h"
#include "dav_protocol.h"
#include "trusted_certs.h"

#include <utility>

namespace viewmodel {

BaseViewModel::BaseViewModel()
    : title_subject_("NetShares"),
      dark_mode_subject_(model_.dark_mode()),
      current_page_subject_(static_cast<int32_t>(model_.current_page())),
      servers_revision_subject_(0),
      quit_requested_subject_(false) {}

BaseViewModel::~BaseViewModel() = default;

lv_subject_t* BaseViewModel::title_subject() { return title_subject_.native(); }
lv_subject_t* BaseViewModel::dark_mode_subject() { return dark_mode_subject_.native(); }
lv_subject_t* BaseViewModel::current_page_subject() { return current_page_subject_.native(); }
lv_subject_t* BaseViewModel::servers_revision_subject() { return servers_revision_subject_.native(); }
lv_subject_t* BaseViewModel::quit_requested_subject() { return quit_requested_subject_.native(); }

void BaseViewModel::set_title(const char* title) {
    std::string text = title ? title : "";
    // Titles are mostly paths, where the end matters: if one is too long for
    // the buffer, keep the end (at a UTF-8 character boundary).
    if (text.size() >= kTitleCapacity) {
        std::size_t start = text.size() - (kTitleCapacity - 1);
        while (start < text.size() && (static_cast<unsigned char>(text[start]) & 0xC0) == 0x80) {
            ++start;
        }
        text.erase(0, start);
    }
    title_subject_.set(text.c_str());
}

bool BaseViewModel::is_dark_mode() const {
    return model_.dark_mode();
}

void BaseViewModel::set_dark_mode(bool enabled) {
    model_.set_dark_mode(enabled);
    dark_mode_subject_.set(enabled);
}

model::AppPage BaseViewModel::current_page() const {
    return model_.current_page();
}

void BaseViewModel::show_servers() {
    model_.set_active_server({});  // drop any password typed in for the session
    set_page(model::AppPage::Servers);
}

void BaseViewModel::show_settings() {
    set_page(model::AppPage::Settings);
}

void BaseViewModel::request_quit() {
    quit_requested_subject_.set(true);
}

std::string BaseViewModel::load_servers(const std::string& path) {
    store_path_ = path;
    std::vector<model::ServerConfig> servers;
    std::string error;
    if (!model::load_servers(path, servers, error)) {
        return error;
    }
    model_.set_servers(std::move(servers));
    servers_revision_subject_.set(servers_revision_subject_.value() + 1);
    return {};
}

std::string BaseViewModel::load_settings(const std::string& path) {
    settings_path_ = path;
    model::Settings settings;
    std::string error;
    if (!model::load_settings(path, settings, error)) {
        return error;
    }
    model_.set_settings(std::move(settings));
    return {};
}

std::string BaseViewModel::download_dir() const {
    return model::download_dir(model_.settings());
}

std::string BaseViewModel::set_download_dir(const std::string& input) {
    if (input.find_first_not_of(" \t") == std::string::npos) {
        return reset_download_dir();  // cleared: back to the default
    }
    std::string resolved;
    if (auto error = model::resolve_download_dir(input, model::home_dir(), resolved); !error.empty()) {
        return error;
    }
    model::Settings settings = model_.settings();
    // Typing the default folder is the same as not having a setting.
    settings.download_dir = resolved == model::default_download_dir() ? std::string() : resolved;
    return save_settings(std::move(settings));
}

std::string BaseViewModel::reset_download_dir() {
    model::Settings settings = model_.settings();
    settings.download_dir.clear();
    return save_settings(std::move(settings));
}

std::string BaseViewModel::save_settings(model::Settings settings) {
    std::string error;
    if (!settings_path_.empty() && !model::save_settings(settings_path_, settings, error)) {
        return "Couldn't save the setting: " + error;
    }
    model_.set_settings(std::move(settings));
    return {};
}

std::string BaseViewModel::take_storage_error() {
    return std::exchange(storage_error_, {});
}

const std::vector<model::ServerConfig>& BaseViewModel::servers() const {
    return model_.servers();
}

std::size_t BaseViewModel::selected_server() const {
    return model_.selected_server();
}

void BaseViewModel::select_server(std::size_t index) {
    model_.set_selected_server(index);
}

void BaseViewModel::begin_add_server() {
    model_.set_editing_index(-1);
    set_page(model::AppPage::ServerEdit);
}

void BaseViewModel::begin_edit_server(std::size_t index) {
    if (index >= model_.servers().size()) {
        return;
    }
    model_.set_editing_index(static_cast<int>(index));
    set_page(model::AppPage::ServerEdit);
}

bool BaseViewModel::is_adding_server() const {
    return model_.editing_index() < 0;
}

model::ServerConfig BaseViewModel::server_being_edited() const {
    const int index = model_.editing_index();
    if (index >= 0 && static_cast<std::size_t>(index) < model_.servers().size()) {
        return model_.servers()[static_cast<std::size_t>(index)];
    }
    return {};
}

// "https://cloud.example.com/remote.php/dav/files/me/" pasted into a WebDAV
// server's Host: split into host, HTTPS and path (the URL's path wins over
// the Path field unless it's just "/").
model::ServerConfig BaseViewModel::with_pasted_url(model::ServerConfig server) {
    bool tls = true;
    std::string host;
    std::string path;
    if (server.is_webdav() && remote::split_dav_url(server.host, tls, host, path)) {
        server.host = host;
        server.tls = tls;
        if (path != "/") {
            server.share = path.substr(1);
        }
    }
    return server;
}

std::string BaseViewModel::save_server(const model::ServerConfig& entered) {
    const model::ServerConfig server = with_pasted_url(entered);
    auto error = model::validate(server);
    if (!error.empty()) {
        return error;
    }

    // Don't keep credentials the user switched off.
    model::ServerConfig cleaned = server;
    if (cleaned.guest) {
        cleaned.username.clear();
        cleaned.password.clear();
        cleaned.domain.clear();
    }
    if (!cleaned.remember_password) {
        cleaned.password.clear();
    }
    if (!cleaned.has_share_list()) {  // SMB-only settings
        cleaned.guest = false;
        cleaned.domain.clear();
    }
    if (!cleaned.is_sftp()) {  // SFTP-only
        cleaned.key_file.clear();
    }
    if (!cleaned.is_webdav()) {  // WebDAV-only
        cleaned.tls = true;
    }
    cleaned.accepted_host_key.clear();

    const int index = model_.editing_index();
    if (index >= 0) {
        model_.update_server(static_cast<std::size_t>(index), std::move(cleaned));
    } else {
        model_.add_server(std::move(cleaned));
    }
    servers_changed();
    show_servers();
    return {};
}

void BaseViewModel::delete_server(std::size_t index) {
    model_.remove_server(index);
    servers_changed();
}

bool BaseViewModel::needs_password(std::size_t index) const {
    if (index >= model_.servers().size()) {
        return false;
    }
    const auto& server = model_.servers()[index];
    if (server.guest) {
        return false;
    }
    if (server.uses_key()) {
        // Only a key with a passphrase needs one, and only if none is saved.
        // (Reads a small file in ~/.ssh: fine on the UI thread.)
        return model::inspect_key_file(server.key_file) == model::KeyFileKind::Encrypted &&
               (!server.remember_password || server.password.empty());
    }
    return !server.remember_password;
}

void BaseViewModel::begin_connect(std::size_t index, const std::string& password) {
    if (index >= model_.servers().size()) {
        return;
    }
    model::ServerConfig server = model_.servers()[index];
    if (!password.empty()) {
        server.password = password;
    }
    // A server saved with a share opens straight into it; Esc from its top
    // folder still reaches the share list. SFTP and WebDAV servers always
    // open in the browser, at their folder (SFTP: or the home folder).
    const std::string share = server.share;
    const bool no_share_list = !server.has_share_list();
    model_.set_active_server(std::move(server));
    if (no_share_list || !share.empty()) {
        open_share(share);
    } else {
        set_page(model::AppPage::Shares);
    }
}

const model::ServerConfig& BaseViewModel::active_server() const {
    return model_.active_server();
}

void BaseViewModel::open_share(const std::string& share) {
    model_.set_active_share(share);
    set_page(model::AppPage::Browser);
}

void BaseViewModel::back_to_shares() {
    // SFTP and WebDAV servers have no share list: back to the servers.
    if (!model_.active_server().has_share_list()) {
        show_servers();
        return;
    }
    set_page(model::AppPage::Shares);
}

void BaseViewModel::accept_host_key(const std::string& fingerprint) {
    model::ServerConfig server = model_.active_server();
    server.accepted_host_key = fingerprint;
    model_.set_active_server(std::move(server));
}

bool BaseViewModel::has_saved_host_key(const model::ServerConfig& entered) const {
    const model::ServerConfig server = with_pasted_url(entered);
    std::string host;
    uint16_t port = 0;
    if (!model::split_host_port(server.host, host, port, model::default_port(server))) {
        return false;
    }
    if (server.is_sftp()) {
        return model::has_known_host(model::known_hosts_path(), host, port);
    }
    remote::TrustedCert ignored;
    return server.is_webdav() && server.tls &&
           remote::find_trusted_cert(model::trusted_certs_path(), host, port, ignored);
}

std::string BaseViewModel::forget_host_key(const model::ServerConfig& entered) {
    const model::ServerConfig server = with_pasted_url(entered);
    std::string host;
    uint16_t port = 0;
    if (!model::split_host_port(server.host, host, port, model::default_port(server))) {
        return "Port must be a number from 1 to 65535";
    }
    std::string error;
    if (server.is_webdav()) {
        if (!remote::forget_trusted_cert(model::trusted_certs_path(), host, port, error)) {
            return "Couldn't forget the certificate: " + error;
        }
        return {};
    }
    if (!model::forget_known_host(model::known_hosts_path(), host, port, error)) {
        return "Couldn't forget the key: " + error;
    }
    return {};
}

const std::string& BaseViewModel::active_share() const { return model_.active_share(); }
model::SortOrder BaseViewModel::sort_order() const { return model_.settings().sort_order; }
bool BaseViewModel::show_hidden() const { return model_.settings().show_hidden; }

// The browser's view choices are remembered. A failed save keeps the choice
// for this session (it's not worth an error message).
void BaseViewModel::set_sort_order(model::SortOrder order) {
    model::Settings settings = model_.settings();
    settings.sort_order = order;
    remember_quietly(std::move(settings));
}

void BaseViewModel::set_show_hidden(bool show) {
    model::Settings settings = model_.settings();
    settings.show_hidden = show;
    remember_quietly(std::move(settings));
}

void BaseViewModel::remember_quietly(model::Settings settings) {
    model_.set_settings(settings);
    std::string ignored;
    if (!settings_path_.empty()) {
        model::save_settings(settings_path_, settings, ignored);
    }
}

std::string BaseViewModel::upload_dir() const {
    return model::upload_dir(model_.settings());
}

std::string BaseViewModel::set_upload_dir(const std::string& input) {
    model::Settings settings = model_.settings();
    if (input.find_first_not_of(" \t") == std::string::npos) {
        settings.upload_dir.clear();  // cleared: back to the home folder
        return save_settings(std::move(settings));
    }
    std::string resolved;
    if (auto error = model::resolve_upload_dir(input, model::home_dir(), resolved); !error.empty()) {
        return error;
    }
    settings.upload_dir = resolved == model::home_dir() ? std::string() : resolved;
    return save_settings(std::move(settings));
}

model::ExistingFiles BaseViewModel::existing_files() const {
    return model_.settings().existing_files;
}

std::string BaseViewModel::set_existing_files(model::ExistingFiles choice) {
    model::Settings settings = model_.settings();
    settings.existing_files = choice;
    return save_settings(std::move(settings));
}

std::size_t BaseViewModel::saved_password_count() const {
    std::size_t count = 0;
    for (const auto& server : model_.servers()) {
        if (!server.password.empty()) {
            ++count;
        }
    }
    return count;
}

std::string BaseViewModel::forget_saved_passwords() {
    for (std::size_t i = 0; i < model_.servers().size(); ++i) {
        model::ServerConfig server = model_.servers()[i];
        if (server.password.empty()) {
            continue;
        }
        // Asked for on the next connect instead (for a key: only if it has a
        // passphrase).
        server.password.clear();
        server.remember_password = false;
        model_.update_server(i, std::move(server));
    }
    servers_changed();
    return take_storage_error();
}

std::size_t BaseViewModel::saved_host_key_count() const {
    return model::count_known_hosts(model::known_hosts_path()) +
           remote::count_trusted_certs(model::trusted_certs_path());
}

std::string BaseViewModel::forget_all_host_keys() {
    std::string error;
    if (!model::forget_all_known_hosts(model::known_hosts_path(), error) ||
        !remote::forget_all_trusted_certs(model::trusted_certs_path(), error)) {
        return "Couldn't forget the keys: " + error;
    }
    return {};
}

void BaseViewModel::show_about() {
    set_page(model::AppPage::About);
}

void BaseViewModel::set_page(model::AppPage page) {
    model_.set_current_page(page);
    current_page_subject_.set(static_cast<int32_t>(page));
}

void BaseViewModel::servers_changed() {
    if (!store_path_.empty()) {
        std::string error;
        if (!model::save_servers(store_path_, model_.servers(), error)) {
            storage_error_ = error;
        }
    }
    servers_revision_subject_.set(servers_revision_subject_.value() + 1);
}

} // namespace viewmodel
