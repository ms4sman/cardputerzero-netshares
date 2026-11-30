/*
 * SPDX-License-Identifier: MIT
 */

#include "screen_manager.h"

#include "browser_screen.h"
#include "server_edit_screen.h"
#include "servers_screen.h"
#include "settings_screen.h"
#include "about_screen.h"
#include "shares_screen.h"

namespace app {
namespace {

void flush_requested_page_async(void* user_data) {
    auto* manager = static_cast<ScreenManager*>(user_data);
    if (manager) {
        manager->flush_requested_page();
    }
}

void current_page_observer(lv_observer_t* observer, lv_subject_t* subject) {
    auto* manager = static_cast<ScreenManager*>(lv_observer_get_target(observer));
    if (manager) {
        manager->request_page(static_cast<model::AppPage>(lv_subject_get_int(subject)));
    }
}

std::unique_ptr<screen::BaseScreen> make_screen(model::AppPage page, screen::ScreenContext context) {
    switch (page) {
        case model::AppPage::ServerEdit:
            return std::make_unique<screen::ServerEditScreen>(context);
        case model::AppPage::Shares:
            return std::make_unique<screen::SharesScreen>(context);
        case model::AppPage::Browser:
            return std::make_unique<screen::BrowserScreen>(context);
        case model::AppPage::Settings:
            return std::make_unique<screen::SettingsScreen>(context);
        case model::AppPage::About:
            return std::make_unique<screen::AboutScreen>(context);
        case model::AppPage::Servers:
        default:
            return std::make_unique<screen::ServersScreen>(context);
    }
}

} // namespace

ScreenManager::ScreenManager(screen::ScreenContext context) : context_(context) {}

ScreenManager::~ScreenManager() {
    lv_async_call_cancel(flush_requested_page_async, this);
    if (page_observer_) {
        lv_observer_remove(page_observer_);
        page_observer_ = nullptr;
    }
}

void ScreenManager::start() {
    if (page_observer_) {
        return;
    }
    // Fires immediately with the current page, which loads the first screen.
    page_observer_ = lv_subject_add_observer_with_target(
        context_.view_model.current_page_subject(), current_page_observer, this, nullptr);
}

void ScreenManager::request_page(model::AppPage page) {
    requested_page_ = page;
    if (page_switch_scheduled_) {
        return;
    }
    page_switch_scheduled_ = lv_async_call(flush_requested_page_async, this) == LV_RESULT_OK;
}

void ScreenManager::flush_requested_page() {
    page_switch_scheduled_ = false;
    if (has_loaded_page_ && requested_page_ == loaded_page_) {
        return;
    }
    auto next = make_screen(requested_page_, context_);
    next->init();
    load_screen(std::move(next));
    loaded_page_ = requested_page_;
    has_loaded_page_ = true;
}

screen::BaseScreen* ScreenManager::current_screen() const {
    return current_screen_.get();
}

void ScreenManager::load_screen(std::unique_ptr<screen::BaseScreen> next_screen) {
    if (!next_screen || !next_screen->root()) {
        return;
    }
    lv_screen_load(next_screen->root());
    current_screen_ = std::move(next_screen);
}

} // namespace app
