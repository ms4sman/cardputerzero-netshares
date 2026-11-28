/*
 * SPDX-License-Identifier: MIT
 *
 * fn+H help overlay. Each screen supplies its own key list.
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

struct HelpRow {
    std::string key;
    std::string action;
};

struct HelpContent {
    std::string title;
    std::vector<HelpRow> rows;  // at most HelpPopup::kMaxRows are shown
};

class HelpPopup : public BaseWidgets {
public:
    static constexpr std::size_t kMaxRows = 7;

    HelpPopup(lv_obj_t* parent,
              viewmodel::BaseViewModel& view_model,
              app::AssetManager& assets);

    void build() override;
    void show(const HelpContent& content);
    void hide();
    bool visible() const;

private:
    struct RowWidgets {
        lv_obj_t* row{nullptr};
        lv_obj_t* key{nullptr};
        lv_obj_t* action{nullptr};
    };

    void apply_theme();

    viewmodel::BaseViewModel& view_model_;
    app::AssetManager& assets_;
    lv_obj_t* panel_{nullptr};
    lv_obj_t* title_{nullptr};
    lv_obj_t* footer_{nullptr};
    std::array<RowWidgets, kMaxRows> rows_{};
};

} // namespace view::widgets
