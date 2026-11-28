/*
 * SPDX-License-Identifier: MIT
 *
 * Settings page (Tab on the server list). Each row shows a setting's name
 * with its current value on a second line; Enter changes the selected one,
 * Esc goes back to the server list.
 */

#pragma once

#include "base_screen.h"

#include <functional>
#include <string>
#include <vector>

namespace screen {

class SettingsScreen : public BaseScreen {
public:
    explicit SettingsScreen(ScreenContext context);

    view::widgets::HelpContent help() const override;

protected:
    void build_content(lv_obj_t* content) override;
    bool handle_key(uint32_t key, platform::KeyPhase phase) override;

private:
    struct Row {
        std::string name;
        std::function<std::string()> value;  // read fresh each time the page is drawn
        std::function<void()> change;
        lv_obj_t* box{nullptr};
        lv_obj_t* name_label{nullptr};
        lv_obj_t* value_label{nullptr};
    };

    void add_row(lv_obj_t* content, std::string name, std::function<std::string()> value, std::function<void()> change);
    void refresh();
    void select(std::size_t index);
    void change_download_dir();

    std::vector<Row> rows_;
    std::size_t selected_{0};
};

} // namespace screen
