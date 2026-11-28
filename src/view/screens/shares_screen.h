/*
 * SPDX-License-Identifier: MIT
 *
 * Connects to the active server and lists its shares.
 */

#pragma once

#include "base_screen.h"
#include "list_view.h"
#include "remote_fs.h"

#include <memory>
#include <string>
#include <vector>

namespace screen {

class SharesScreen : public BaseScreen {
public:
    explicit SharesScreen(ScreenContext context);
    ~SharesScreen() override;

    view::widgets::HelpContent help() const override;

protected:
    void build_content(lv_obj_t* content) override;
    bool handle_key(uint32_t key, platform::KeyPhase phase) override;

private:
    enum class State { Loading, Failed, Loaded };

    void load();
    void show_shares(std::vector<remote::ShareInfo> shares);
    void show_error(const std::string& message);
    void update_key_bar();
    void open_selected();

    std::unique_ptr<view::widgets::ListView> list_;
    State state_{State::Loading};
    std::vector<remote::ShareInfo> shares_;
};

} // namespace screen
