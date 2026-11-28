/*
 * SPDX-License-Identifier: MIT
 *
 * Home screen: the saved servers.
 */

#pragma once

#include "base_screen.h"
#include "list_view.h"

#include <memory>

namespace screen {

class ServersScreen : public BaseScreen {
public:
    explicit ServersScreen(ScreenContext context);
    ~ServersScreen() override;

    view::widgets::HelpContent help() const override;
    bool is_home() const override { return true; }

protected:
    void build_content(lv_obj_t* content) override;
    bool handle_key(uint32_t key, platform::KeyPhase phase) override;

private:
    void reload();
    void update_key_bar();
    void connect_selected();
    void confirm_delete_selected();
    static void servers_changed_cb(lv_observer_t* observer, lv_subject_t* subject);

    std::unique_ptr<view::widgets::ListView> list_;
    lv_observer_t* servers_observer_{nullptr};
};

} // namespace screen
