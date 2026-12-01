/*
 * SPDX-License-Identifier: MIT
 *
 * Bottom key bar. Two modes, per the CardputerZero key specification:
 *  - icons above keys 4 to 8, each with a short line pointing at its key;
 *  - a row of text hints ("Tab Next  Enter Save  Esc Cancel") for screens
 *    that use other keys, such as forms.
 */

#pragma once

#include "base_widget.h"

#include <array>
#include <string>
#include <vector>

namespace app {
class AssetManager;
}
namespace viewmodel {
class BaseViewModel;
}

namespace view::widgets {

struct KeyAction {
    char key;          // '4' to '8'
    const char* icon;  // Phosphor icon
    bool enabled = true;
};

struct KeyHint {
    std::string key;    // e.g. "Tab"
    std::string label;  // e.g. "Next"
};

class KeyBar : public BaseWidgets {
public:
    KeyBar(lv_obj_t* parent, viewmodel::BaseViewModel& view_model, app::AssetManager& assets);

    void build() override;
    void set_actions(const std::vector<KeyAction>& actions);
    void set_hints(const std::vector<KeyHint>& hints);

    // Whether key '4' to '8' does something right now: an enabled icon, or a
    // hint for that key.
    bool offers(uint32_t key) const;

private:
    struct Slot {
        lv_obj_t* icon{nullptr};
        lv_obj_t* indicator{nullptr};
    };

    viewmodel::BaseViewModel& view_model_;
    app::AssetManager& assets_;
    std::array<Slot, 5> slots_{};
    lv_obj_t* hint_row_{nullptr};
    std::string live_keys_;  // the keys offers() answers yes for
};

} // namespace view::widgets
