/*
 * SPDX-License-Identifier: MIT
 *
 * Creates the screen for the current page. Page changes are applied on the
 * next LVGL tick (deferred), so a screen can request navigation from inside
 * its own key handler without being destroyed mid-call.
 */

#pragma once

#include "base_screen.h"

#include "lvgl.h"

#include <memory>

namespace app {

class ScreenManager {
public:
    explicit ScreenManager(screen::ScreenContext context);
    ~ScreenManager();

    ScreenManager(const ScreenManager&) = delete;
    ScreenManager& operator=(const ScreenManager&) = delete;

    void start();
    void request_page(model::AppPage page);
    void flush_requested_page();
    screen::BaseScreen* current_screen() const;

private:
    void load_screen(std::unique_ptr<screen::BaseScreen> next_screen);

    screen::ScreenContext context_;
    std::unique_ptr<screen::BaseScreen> current_screen_;
    lv_observer_t* page_observer_ = nullptr;
    model::AppPage requested_page_ = model::AppPage::Servers;
    model::AppPage loaded_page_ = model::AppPage::Servers;
    bool has_loaded_page_ = false;
    bool page_switch_scheduled_ = false;
};

} // namespace app
