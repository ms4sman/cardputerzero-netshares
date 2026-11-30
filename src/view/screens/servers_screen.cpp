/*
 * SPDX-License-Identifier: MIT
 */

#include "servers_screen.h"

#include "keys.h"
#include "ssh_keys.h"
#include "theme.h"
#include "toast.h"
#include "ui_const.h"

#include <string>
#include <vector>

namespace screen {

ServersScreen::ServersScreen(ScreenContext context) : BaseScreen(context) {}

ServersScreen::~ServersScreen() {
    if (servers_observer_) {
        lv_observer_remove(servers_observer_);
        servers_observer_ = nullptr;
    }
    list_.reset();
}

void ServersScreen::build_content(lv_obj_t* content) {
    view_model().set_title("NetShares");

    list_ = std::make_unique<view::widgets::ListView>(
        content, view_model(), assets(), 0, 0, view::kScreenWidth, view::kContentHeight);
    list_->build();
    list_->set_empty_message("No servers yet", "Press 5 to add one");

    servers_observer_ = lv_subject_add_observer(view_model().servers_revision_subject(), servers_changed_cb, this);
    reload();  // the observer fires on add too, but be explicit
}

void ServersScreen::servers_changed_cb(lv_observer_t* observer, lv_subject_t*) {
    auto* self = static_cast<ServersScreen*>(lv_observer_get_user_data(observer));
    if (self && self->list_) {
        self->reload();
    }
}

void ServersScreen::reload() {
    std::vector<view::widgets::ListItem> items;
    for (const auto& server : view_model().servers()) {
        view::widgets::ListItem item;
        item.icon = view::ICON_SERVER;
        item.text = server.display_name();
        if (server.is_sftp()) {
            item.detail = "sftp";
        } else if (server.is_webdav()) {
            item.detail = server.tls ? "webdav" : "webdav (http)";
        } else if (!server.share.empty()) {
            item.detail = server.share;
        } else if (!server.name.empty()) {
            item.detail = server.host;
        }
        items.push_back(std::move(item));
    }
    list_->set_items(std::move(items), view_model().selected_server());
    update_key_bar();
}

void ServersScreen::update_key_bar() {
    const bool any = !list_->empty();
    key_bar().set_actions({
        {'4', view::ICON_CONNECT, any},
        {'5', view::ICON_PLUS, true},
        {'6', view::ICON_EDIT, any},
        {'8', view::ICON_TRASH, any},
    });
}

bool ServersScreen::handle_key(uint32_t key, platform::KeyPhase phase) {
    if (phase == platform::KeyPhase::LongPress) {
        return false;
    }
    if (list_->handle_key(key)) {
        view_model().select_server(list_->selected());
        return true;
    }
    if (phase != platform::KeyPhase::Press) {
        return false;
    }

    switch (key) {
        case LV_KEY_ENTER:
        case '4':
            connect_selected();
            return true;
        case '5':
            view_model().begin_add_server();
            return true;
        case '6':
            if (!list_->empty()) {
                view_model().begin_edit_server(list_->selected());
            }
            return true;
        case '8':
            confirm_delete_selected();
            return true;
        case platform::kKeyTab:
            view_model().show_settings();
            return true;
        default:
            return false;
    }
}

void ServersScreen::connect_selected() {
    if (list_->empty()) {
        return;
    }
    const std::size_t index = list_->selected();
    if (!view_model().needs_password(index)) {
        view_model().begin_connect(index);
        return;
    }
    const auto& server = view_model().servers()[index];
    const std::string prompt = server.uses_key()
                                   ? "Passphrase for the key " + model::key_file_name(server.key_file)
                                   : "Password for " + server.username + " on " + server.display_name();
    ask_text(prompt, true,
             [this, index](const std::string& password) { view_model().begin_connect(index, password); });
}

void ServersScreen::confirm_delete_selected() {
    if (list_->empty()) {
        return;
    }
    const std::size_t index = list_->selected();
    const std::string name = view_model().servers()[index].display_name();
    confirm("Delete this server?", name, "Delete", true, [this, index]() {
        view_model().delete_server(index);
        if (const auto error = view_model().take_storage_error(); !error.empty()) {
            toast().show("Deleted, but couldn't save: " + error, view::widgets::ToastTone::Warning, 4000);
        } else {
            toast().show("Server deleted");
        }
    });
}

view::widgets::HelpContent ServersScreen::help() const {
    return {"Servers",
            {
                {"F / X", "Move up / down"},
                {"Enter or 4", "Connect"},
                {"5", "Add a server"},
                {"6", "Edit server"},
                {"8", "Delete server"},
                {"Tab", "Settings and About"},
                {"Hold Esc", "Exit NetShares"},
            }};
}

} // namespace screen
