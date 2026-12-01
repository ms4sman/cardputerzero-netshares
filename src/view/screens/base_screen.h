/*
 * SPDX-License-Identifier: MIT
 *
 * Common screen frame: title bar on top, content in the middle, key bar at
 * the bottom, and a confirm dialog on top of everything. Screens handle their
 * own keys through handle_key().
 */

#pragma once

#include "action_menu.h"
#include "base_viewmodel.h"
#include "confirm_dialog.h"
#include "help_popup.h"
#include "key_bar.h"
#include "keys.h"
#include "text_prompt.h"
#include "titlebar.h"
#include "worker.h"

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
    remote::Worker& worker;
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
    bool route_key(uint32_t key, platform::KeyPhase phase);

    viewmodel::BaseViewModel& view_model();
    app::AssetManager& assets();
    view::widgets::Toast& toast();
    view::widgets::KeyBar& key_bar();

    // Shows the confirm dialog (clearing any toast, which would sit on top).
    void confirm(const std::string& prompt,
                 const std::string& subject,
                 const std::string& confirm_label,
                 bool destructive,
                 std::function<void()> on_confirm,
                 const std::string& alternative_detail = {},      // e.g. "To ~/Downloads"
                 const std::string& alternative_hint = {},        // "Tab: change folder"
                 std::function<void()> on_alternative = nullptr);  // what Tab does

    // Like confirm(), showing `code` (e.g. a key fingerprint) in monospace.
    // `show_cancel` false: only the confirm button (Esc still closes it).
    void confirm_code(const std::string& prompt, const std::string& code, const std::string& confirm_label,
                      bool destructive, std::function<void()> on_confirm, bool show_cancel = true);

    // Information box with just OK.
    void inform(const std::string& line, const std::string& subject);

    // Asks for one line of text, e.g. a password.
    void ask_text(const std::string& prompt, bool password, std::function<void(const std::string&)> on_submit,
                  const std::string& initial = {});

    // Shows the Tab action menu.
    void show_menu(const std::string& title, std::vector<view::widgets::MenuItem> items);

    remote::Worker& worker();

    // Expires when this screen is destroyed. Worker completions capture it
    // and do nothing if it has expired:
    //   worker().post([..., alive = alive_token()](auto& fs) {
    //       ...; return [this, alive, ...] { if (alive.expired()) return; ... };
    //   });
    std::weak_ptr<void> alive_token() const { return alive_; }

private:
    ScreenContext context_;
    std::shared_ptr<void> alive_ = std::make_shared<int>(0);
    lv_obj_t* root_{nullptr};
    std::unique_ptr<view::widgets::TitleBar> title_bar_;
    std::unique_ptr<view::widgets::KeyBar> key_bar_;
    std::unique_ptr<view::widgets::ConfirmDialog> dialog_;
    std::unique_ptr<view::widgets::TextPrompt> prompt_;
    std::unique_ptr<view::widgets::ActionMenu> menu_;
};

} // namespace screen
