/*
 * SPDX-License-Identifier: MIT
 *
 * Desktop-only test helper: plays a scripted key sequence and saves
 * screenshots, so UI flows can be checked (and store screenshots made)
 * without clicking through by hand.
 *
 *   NETSHARES_TEST_KEYS="5 TEXT:tower TAB SHOT:form ENTER SHOT:list QUIT"
 *   NETSHARES_TEST_SHOTS=/tmp/shots        (default: current directory)
 *
 * Tokens, one per step (~120 ms apart):
 *   ENTER ESC TAB STAB UP DOWN LEFT RIGHT BS DEL SPACE HELP PGUP PGDN HOME END
 *   ESCDOWN / ESCUP   press / release Esc (hold between them with WAIT)
 *   HOLD:k / RELEASE:k  press / release key k (a name above or one character)
 *   WAIT              do nothing for one step
 *   TEXT:abc          type characters
 *   SHOT:name         save <dir>/name.png
 *   QUIT              exit the app
 *   x                 any other single character is typed
 */

#pragma once

#if USE_DESKTOP

#include "lvgl.h"

#include <cstddef>
#include <string>
#include <vector>

namespace viewmodel {
class BaseViewModel;
}

namespace app {

class DesktopSimulatorFrame;

class DesktopKeyScript {
public:
    DesktopKeyScript(DesktopSimulatorFrame& frame, viewmodel::BaseViewModel& view_model);
    ~DesktopKeyScript();

    DesktopKeyScript(const DesktopKeyScript&) = delete;
    DesktopKeyScript& operator=(const DesktopKeyScript&) = delete;

private:
    static void timer_cb(lv_timer_t* timer);
    void step();

    DesktopSimulatorFrame& frame_;
    viewmodel::BaseViewModel& view_model_;
    std::vector<std::string> tokens_;
    std::size_t next_{0};
    std::string shots_dir_;
    lv_timer_t* timer_{nullptr};
};

} // namespace app

#endif
