/*
 * SPDX-License-Identifier: MIT
 */

#include "desktop_key_script.h"

#if USE_DESKTOP

#include "base_viewmodel.h"
#include "desktop_simulator_frame.h"
#include "linux_input.h"
#include "logger.h"

#include <cstdlib>
#include <sstream>

namespace app {
namespace {

constexpr uint32_t kStepMs  = 120;
constexpr uint32_t kStartMs = 600;  // let the first screen load

uint32_t named_key(const std::string& token) {
    if (token == "ENTER") return LV_KEY_ENTER;
    if (token == "ESC") return LV_KEY_ESC;
    if (token == "TAB") return platform::kKeyTab;
    if (token == "STAB") return platform::kKeyShiftTab;
    if (token == "UP") return LV_KEY_UP;
    if (token == "DOWN") return LV_KEY_DOWN;
    if (token == "LEFT") return LV_KEY_LEFT;
    if (token == "RIGHT") return LV_KEY_RIGHT;
    if (token == "BS") return LV_KEY_BACKSPACE;
    if (token == "DEL") return LV_KEY_DEL;
    if (token == "SPACE") return ' ';
    if (token == "HELP") return platform::kKeyHelp;
    if (token == "PGUP") return platform::kKeyPageUp;
    if (token == "PGDN") return platform::kKeyPageDown;
    if (token == "HOME") return LV_KEY_HOME;
    if (token == "END") return LV_KEY_END;
    return 0;
}

void tap(uint32_t key) {
    platform::route_key(key, true);
    platform::route_key(key, false);
}

} // namespace

DesktopKeyScript::DesktopKeyScript(DesktopSimulatorFrame& frame, viewmodel::BaseViewModel& view_model)
    : frame_(frame), view_model_(view_model) {
    const char* script = std::getenv("NETSHARES_TEST_KEYS");
    if (!script || !*script) {
        return;
    }
    std::istringstream stream(script);
    for (std::string token; stream >> token;) {
        tokens_.push_back(token);
    }
    const char* dir = std::getenv("NETSHARES_TEST_SHOTS");
    shots_dir_ = dir && *dir ? dir : ".";

    LOG_INFO("key script: {} steps", tokens_.size());
    timer_ = lv_timer_create(timer_cb, kStepMs, this);
    lv_timer_set_period(timer_, kStartMs);
}

DesktopKeyScript::~DesktopKeyScript() {
    if (timer_) {
        lv_timer_delete(timer_);
    }
}

void DesktopKeyScript::timer_cb(lv_timer_t* timer) {
    auto* script = static_cast<DesktopKeyScript*>(lv_timer_get_user_data(timer));
    lv_timer_set_period(timer, kStepMs);
    script->step();
}

void DesktopKeyScript::step() {
    if (next_ >= tokens_.size()) {
        lv_timer_pause(timer_);
        return;
    }
    const std::string token = tokens_[next_++];

    if (token == "WAIT") {
        return;
    }
    if (token == "QUIT") {
        view_model_.request_quit();
        return;
    }
    if (token == "ESCDOWN") {
        platform::route_key(LV_KEY_ESC, true);
        return;
    }
    if (token == "ESCUP") {
        platform::route_key(LV_KEY_ESC, false);
        return;
    }
    if (token.rfind("HOLD:", 0) == 0 || token.rfind("RELEASE:", 0) == 0) {
        const bool hold = token[0] == 'H';
        const std::string name = token.substr(hold ? 5 : 8);
        uint32_t key = named_key(name);
        if (!key && name.size() == 1) {
            key = static_cast<uint8_t>(name[0]);
        }
        if (key) {
            platform::route_key(key, hold);
        }
        return;
    }
    if (token.rfind("TEXT:", 0) == 0) {
        for (const char c : token.substr(5)) {
            tap(static_cast<uint8_t>(c));
        }
        return;
    }
    if (token.rfind("SHOT:", 0) == 0) {
        lv_refr_now(nullptr);
        const std::string path = shots_dir_ + "/" + token.substr(5) + ".png";
        if (frame_.save_screen_png(path.c_str())) {
            LOG_INFO("key script: saved {}", path);
        } else {
            LOG_WARN("key script: failed to save {}", path);
        }
        return;
    }
    if (const uint32_t key = named_key(token)) {
        tap(key);
        return;
    }
    if (token.size() == 1) {
        tap(static_cast<uint8_t>(token[0]));
        return;
    }
    LOG_WARN("key script: unknown token {}", token);
}

} // namespace app

#endif
