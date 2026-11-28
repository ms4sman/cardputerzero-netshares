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
    void request_quit();

    // Servers
    const std::vector<model::ServerConfig>& servers() const;
    std::size_t selected_server() const;
    void select_server(std::size_t index);
    void begin_add_server();
    void begin_edit_server(std::size_t index);
    bool is_adding_server() const;
    model::ServerConfig server_being_edited() const;
    // Validates and saves the server being edited. Returns an empty string on
    // success (and returns to the server list), or a message to show.
    std::string save_server(const model::ServerConfig& server);
    void delete_server(std::size_t index);

private:
    void set_page(model::AppPage page);
    void bump_servers_revision();

    model::BaseModel model_;
    reactive::StringSubject<64> title_subject_;
    reactive::BoolSubject dark_mode_subject_;
    reactive::IntSubject current_page_subject_;
    reactive::IntSubject servers_revision_subject_;
    reactive::BoolSubject quit_requested_subject_;
};

} // namespace viewmodel
