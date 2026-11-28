/*
 * SPDX-License-Identifier: MIT
 *
 * Tab action menu, like the Files app: a panel of actions over the screen.
 * Up/Down (or F/X) choose, Enter runs, Esc or Tab closes.
 */

#pragma once

#include "base_widget.h"
#include "list_view.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace app {
class AssetManager;
}
namespace viewmodel {
class BaseViewModel;
}

namespace view::widgets {

struct MenuItem {
    const char* icon = nullptr;
    std::string label;
    std::string state;  // right-aligned, e.g. "on" or "current"
    std::function<void()> action;
};

class ActionMenu : public BaseWidgets {
public:
    ActionMenu(lv_obj_t* parent, viewmodel::BaseViewModel& view_model, app::AssetManager& assets);

    void build() override;
    void show(const std::string& title, std::vector<MenuItem> items);
    void hide();
    bool visible() const;
    bool handle_key(uint32_t key);

private:
    viewmodel::BaseViewModel& view_model_;
    app::AssetManager& assets_;
    lv_obj_t* panel_{nullptr};
    lv_obj_t* title_{nullptr};
    std::unique_ptr<ListView> list_;
    std::vector<MenuItem> items_;
};

} // namespace view::widgets
