/*
 * SPDX-License-Identifier: MIT
 *
 * File browser inside a share. Navigates folders in place: Enter opens a
 * folder, Esc goes up a level, and at the top returns to the share list.
 */

#pragma once

#include "base_screen.h"
#include "list_view.h"
#include "remote_fs.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace screen {

class BrowserScreen : public BaseScreen {
public:
    explicit BrowserScreen(ScreenContext context);
    ~BrowserScreen() override;

    view::widgets::HelpContent help() const override;

protected:
    void build_content(lv_obj_t* content) override;
    bool handle_key(uint32_t key, platform::KeyPhase phase) override;

private:
    enum class State { Loading, Failed, Loaded };

    // Loads the current folder; selects `select_name` afterwards if found.
    void load(const std::string& select_name = {});
    void show_entries(std::vector<remote::Entry> entries, const std::string& select_name);
    void show_error(const std::string& message);
    void apply_view(const std::string& select_name);
    void update_title();
    void update_key_bar();
    void open_selected();
    void go_up();
    void show_actions();
    void show_info();
    const remote::Entry* selected_entry() const;

    std::unique_ptr<view::widgets::ListView> list_;
    State state_{State::Loading};
    std::vector<std::string> path_;           // folders below the share root
    std::vector<remote::Entry> all_entries_;  // as listed, before filtering
    std::vector<remote::Entry> entries_;      // as shown
    uint32_t generation_{0};                  // ignores results of superseded loads
};

} // namespace screen
