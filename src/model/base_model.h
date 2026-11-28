/*
 * SPDX-License-Identifier: MIT
 *
 * Application state. No LVGL types: the view model publishes this to the UI.
 */

#pragma once

#include "server_config.h"

#include <cstddef>
#include <vector>

namespace model {

enum class AppPage {
    Servers    = 0,
    ServerEdit = 1,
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

private:
    void clamp_selection();

    bool dark_mode_ = true;
    AppPage current_page_ = AppPage::Servers;
    std::vector<ServerConfig> servers_;
    std::size_t selected_server_ = 0;
    int editing_index_ = -1;
};

} // namespace model
