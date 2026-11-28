/*
 * SPDX-License-Identifier: MIT
 */

#include "shares_screen.h"

#include "server_config.h"
#include "theme.h"
#include "toast.h"
#include "ui_const.h"

#include <utility>

namespace screen {
namespace {

remote::ConnectParams connect_params(const model::ServerConfig& server) {
    remote::ConnectParams params;
    model::split_host_port(server.host, params.host, params.port);
    params.share = server.share;
    params.username = server.username;
    params.password = server.password;
    params.domain = server.domain;
    params.guest = server.guest;
    return params;
}

} // namespace

SharesScreen::SharesScreen(ScreenContext context) : BaseScreen(context) {}

SharesScreen::~SharesScreen() {
    list_.reset();
}

void SharesScreen::build_content(lv_obj_t* content) {
    view_model().set_title(view_model().active_server().display_name().c_str());

    list_ = std::make_unique<view::widgets::ListView>(
        content, view_model(), assets(), 0, 0, view::kScreenWidth, view::kContentHeight);
    list_->build();
    load();
}

void SharesScreen::load() {
    state_ = State::Loading;
    shares_.clear();
    const auto& server = view_model().active_server();
    const std::string message = "Connecting to " + server.display_name() + "...";
    list_->set_items({});
    list_->set_empty_message(message.c_str(), "");
    update_key_bar();

    // Runs on the worker thread; the completion runs on the UI thread, and
    // only if this screen still exists.
    worker().post([params = connect_params(server), alive = alive_token(), this](remote::RemoteFs& fs) {
        std::vector<remote::ShareInfo> shares;
        std::string error;
        const bool ok = fs.list_shares(params, shares, error);
        return [this, alive, ok, shares = std::move(shares), error]() mutable {
            if (alive.expired()) {
                return;
            }
            if (ok) {
                show_shares(std::move(shares));
            } else {
                show_error(error);
            }
        };
    });
}

void SharesScreen::show_shares(std::vector<remote::ShareInfo> shares) {
    state_ = State::Loaded;
    shares_ = std::move(shares);

    std::vector<view::widgets::ListItem> items;
    std::size_t selected = 0;
    const std::string& preferred = view_model().active_server().share;
    for (std::size_t i = 0; i < shares_.size(); ++i) {
        items.push_back({view::ICON_SHARE, shares_[i].name, shares_[i].comment});
        if (!preferred.empty() && shares_[i].name == preferred) {
            selected = i;
        }
    }
    list_->set_items(std::move(items), selected);
    list_->set_empty_message("No shares you can open", "The server has no shares for this login");
    update_key_bar();
}

void SharesScreen::show_error(const std::string& message) {
    state_ = State::Failed;
    list_->set_items({});
    list_->set_empty_message("Couldn't connect", message.c_str());
    update_key_bar();
}

void SharesScreen::update_key_bar() {
    switch (state_) {
        case State::Loading:
            key_bar().set_hints({{"Esc", "Cancel"}});
            break;
        case State::Failed:
            key_bar().set_hints({{"Enter", "Retry"}, {"Esc", "Back"}});
            break;
        case State::Loaded:
            key_bar().set_hints({{"Enter", "Open"}, {"R", "Refresh"}, {"Esc", "Back"}});
            break;
    }
}

bool SharesScreen::handle_key(uint32_t key, platform::KeyPhase phase) {
    if (phase == platform::KeyPhase::LongPress) {
        return false;
    }
    if (key == LV_KEY_ESC) {
        if (phase == platform::KeyPhase::Press) {
            // Leaving drops any pending result (the alive token expires).
            view_model().show_servers();
        }
        return true;
    }
    if (state_ == State::Loaded && list_->handle_key(key)) {
        return true;
    }
    if (phase != platform::KeyPhase::Press) {
        return false;
    }

    switch (key) {
        case LV_KEY_ENTER:
            if (state_ == State::Failed) {
                load();
            } else if (state_ == State::Loaded) {
                open_selected();
            }
            return true;
        case 'r':
        case 'R':
            if (state_ != State::Loading) {
                load();
            }
            return true;
        default:
            return false;
    }
}

void SharesScreen::open_selected() {
    if (list_->empty()) {
        return;
    }
    // Phase 4 opens the file browser here.
    toast().show("Browsing inside shares isn't built yet", view::widgets::ToastTone::Warning);
}

view::widgets::HelpContent SharesScreen::help() const {
    return {"Shares",
            {
                {"F / X", "Move up / down"},
                {"Enter", "Open share (or Retry)"},
                {"R", "Refresh"},
                {"Esc", "Back to servers"},
            }};
}

} // namespace screen
