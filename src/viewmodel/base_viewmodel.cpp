/*
 * SPDX-License-Identifier: MIT
 */

#include "base_viewmodel.h"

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
    title_subject_.set(title);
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
    set_page(model::AppPage::Servers);
}

void BaseViewModel::request_quit() {
    quit_requested_subject_.set(true);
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

std::string BaseViewModel::save_server(const model::ServerConfig& server) {
    auto error = model::validate(server);
    if (!error.empty()) {
        return error;
    }

    model::ServerConfig cleaned = server;
    if (cleaned.guest) {
        // Don't keep credentials the user switched off.
        cleaned.username.clear();
        cleaned.password.clear();
        cleaned.domain.clear();
    }

    const int index = model_.editing_index();
    if (index >= 0) {
        model_.update_server(static_cast<std::size_t>(index), std::move(cleaned));
    } else {
        model_.add_server(std::move(cleaned));
    }
    bump_servers_revision();
    show_servers();
    return {};
}

void BaseViewModel::delete_server(std::size_t index) {
    model_.remove_server(index);
    bump_servers_revision();
}

void BaseViewModel::set_page(model::AppPage page) {
    model_.set_current_page(page);
    current_page_subject_.set(static_cast<int32_t>(page));
}

void BaseViewModel::bump_servers_revision() {
    servers_revision_subject_.set(servers_revision_subject_.value() + 1);
}

} // namespace viewmodel
