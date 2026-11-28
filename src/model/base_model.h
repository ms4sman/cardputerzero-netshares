/*
 * SPDX-License-Identifier: MIT
 *
 * Application state. No LVGL types: the view model publishes this to the UI.
 */

#pragma once

#include "server_config.h"
#include "settings.h"

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

namespace model {

enum class AppPage {
    Servers    = 0,
    ServerEdit = 1,
    Shares     = 2,
    Browser    = 3,
    Settings   = 4,
};

enum class SortOrder {
    Name = 0,
    Size = 1,
    Date = 2,
};

class BaseModel {
public:
    bool dark_mode() const { return dark_mode_; }
    void set_dark_mode(bool enabled) { dark_mode_ = enabled; }

    AppPage current_page() const { return current_page_; }
    void set_current_page(AppPage page) { current_page_ = page; }

    const std::vector<ServerConfig>& servers() const { return servers_; }
    void set_servers(std::vector<ServerConfig> servers);
    void add_server(ServerConfig server);
    void update_server(std::size_t index, ServerConfig server);
    void remove_server(std::size_t index);

    // Server list cursor, kept here so it survives screen changes.
    std::size_t selected_server() const { return selected_server_; }
    void set_selected_server(std::size_t index);

    // Index being edited, or -1 while adding a new server.
    int editing_index() const { return editing_index_; }
    void set_editing_index(int index) { editing_index_ = index; }

    // The server being browsed, with the password to use (which may have
    // been typed in for this session rather than saved).
    const ServerConfig& active_server() const { return active_server_; }
    void set_active_server(ServerConfig server) { active_server_ = std::move(server); }

    // The share open in the browser.
    const std::string& active_share() const { return active_share_; }
    void set_active_share(std::string share) { active_share_ = std::move(share); }

    // Saved settings (download folder).
    const Settings& settings() const { return settings_; }
    void set_settings(Settings settings) { settings_ = std::move(settings); }

    // Browser view options (for this session only).
    SortOrder sort_order() const { return sort_order_; }
    void set_sort_order(SortOrder order) { sort_order_ = order; }
    bool show_hidden() const { return show_hidden_; }
    void set_show_hidden(bool show) { show_hidden_ = show; }

private:
    void clamp_selection();

    bool dark_mode_ = true;
    AppPage current_page_ = AppPage::Servers;
    std::vector<ServerConfig> servers_;
    std::size_t selected_server_ = 0;
    int editing_index_ = -1;
    ServerConfig active_server_;
    std::string active_share_;
    SortOrder sort_order_ = SortOrder::Name;
    bool show_hidden_ = false;
    Settings settings_;
};

} // namespace model
