/*
 * SPDX-License-Identifier: MIT
 */

#include "base_model.h"

#include <utility>

namespace model {

void BaseModel::set_servers(std::vector<ServerConfig> servers) {
    servers_ = std::move(servers);
    clamp_selection();
}

void BaseModel::add_server(ServerConfig server) {
    servers_.push_back(std::move(server));
    selected_server_ = servers_.size() - 1;
}

void BaseModel::update_server(std::size_t index, ServerConfig server) {
    if (index < servers_.size()) {
        servers_[index] = std::move(server);
        selected_server_ = index;
    }
}

void BaseModel::remove_server(std::size_t index) {
    if (index < servers_.size()) {
        servers_.erase(servers_.begin() + static_cast<std::ptrdiff_t>(index));
        clamp_selection();
    }
}

void BaseModel::set_selected_server(std::size_t index) {
    selected_server_ = index;
    clamp_selection();
}

void BaseModel::clamp_selection() {
    if (servers_.empty()) {
        selected_server_ = 0;
    } else if (selected_server_ >= servers_.size()) {
        selected_server_ = servers_.size() - 1;
    }
}

} // namespace model
