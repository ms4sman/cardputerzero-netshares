/*
 * SPDX-License-Identifier: MIT
 *
 * Common screen frame: title bar on top, content in the middle, key bar at
 * the bottom, and a confirm dialog on top of everything. Screens handle their
 * own keys through handle_key().
 */

#pragma once

#include "base_viewmodel.h"
#include "confirm_dialog.h"
#include "help_popup.h"
#include "key_bar.h"
#include "keys.h"
#include "titlebar.h"

#include "lvgl.h"

#include <functional>
#include <memory>
#include <string>

namespace app {
class AssetManager;
}
namespace view::widgets {
class Toast;
}

namespace screen {

struct ScreenContext {
    viewmodel::BaseViewModel& view_model;
    app::AssetManager& assets;
    view::widgets::Toast& toast;
};

class BaseScreen {
public:
    explicit BaseScreen(ScreenContext context);
    virtual ~BaseScreen();

    BaseScreen(const BaseScreen&) = delete;
    BaseScreen& operator=(const BaseScreen&) = delete;

    void init();
    lv_obj_t* root() const;

    // Routes a key to the open dialog, if any, then to handle_key().
    // Returns true if the screen used the key.
    bool dispatch_key(uint32_t key, platform::KeyPhase phase);

    virtual view::widgets::HelpContent help() const = 0;

    // The top-level screen: Esc there offers to exit instead of going back.
    virtual bool is_home() const { return false; }

protected:
    virtual void build_content(lv_obj_t* content) = 0;
    virtual bool handle_key(uint32_t key, platform::KeyPhase phase) = 0;

    viewmodel::BaseViewModel& view_model();
    app::AssetManager& assets();
    view::widgets::Toast& toast();
    view::widgets::KeyBar& key_bar();

    // Shows the confirm dialog (clearing any toast, which would sit on top).
    void confirm(const std::string& prompt,
                 const std::string& subject,
                 const std::string& confirm_label,
                 bool destructive,
                 std::function<void()> on_confirm);

private:
    ScreenContext context_;
    lv_obj_t* root_{nullptr};
    std::unique_ptr<view::widgets::TitleBar> title_bar_;
    std::unique_ptr<view::widgets::KeyBar> key_bar_;
    std::unique_ptr<view::widgets::ConfirmDialog> dialog_;
};

} // namespace screen
